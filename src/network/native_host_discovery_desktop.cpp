/**
 * @file src/network/native_host_discovery_desktop.cpp
 * @brief Browses for Sunshine via one-shot multicast DNS on Windows and Linux.
 */
// class header include
#include "src/network/host_address.h"
#include "src/network/native_host_discovery.h"

#if defined(SUNSHINE_NATIVE_CLIENT) && (defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)))
// standard includes
  #include <algorithm>
  #include <array>
  #include <chrono>
  #include <cstddef>
  #include <functional>
  #include <map>
  #include <set>
  #include <string_view>

// lib includes
  #include <mdns.h>

  #ifdef _WIN32
    #include <iphlpapi.h>
  #else
    #include <arpa/inet.h>
    #include <ifaddrs.h>
    #include <net/if.h>
    #include <poll.h>
  #endif

namespace {

  constexpr std::string_view SERVICE_TYPE = "_nvstream._tcp.local.";
  constexpr std::size_t DNS_NAME_CAPACITY = 256;
  constexpr std::size_t MAX_DISCOVERY_RECORDS = 256;

  /**
   * @brief A discovered instance with the target and HTTP port from its SRV record.
   */
  struct ServiceInstance {
    std::string name;  ///< Display name with the service type removed.
    std::string target;  ///< Case-insensitive DNS name of the target host.
    uint16_t port = 0;  ///< HTTP port advertised by the target instance.
  };

  /**
   * @brief Resource records gathered from one interface during a discovery sweep.
   */
  struct DiscoveryRecords {
    std::set<std::string, std::less<>> instances;  ///< Names received in service PTR records.
    std::map<std::string, ServiceInstance, std::less<>> services;  ///< SRV records by instance name.
    std::map<std::string, std::set<std::string, std::less<>>, std::less<>> addresses;  ///< IP endpoints by target name.
    uint32_t interfaceIndex = 0;  ///< Scope assigned to link-local IPv6 results.
    mdns_record_type_t addressType = MDNS_RECORDTYPE_A;  ///< Address type to resolve on this socket.
  };

  /** @brief Datagram and byte range for a single DNS resource record. */
  struct RecordData {
    const std::byte *packet;  ///< Complete DNS datagram for compressed-name lookups.
    std::size_t size;  ///< Size of the datagram.
    std::size_t offset;  ///< Position of the resource data within the datagram.
    std::size_t length;  ///< Declared length of the resource data.
  };

  /**
   * @brief Fold a DNS name to its case-insensitive key without changing UTF-8 bytes.
   * @param name DNS name from a record.
   * @return Name with ASCII letters lowercased.
   */
  std::string dns_key(std::string_view name) {
    std::string key(name);
    for (char &character : key) {
      if (character >= 'A' && character <= 'Z') {
        character += 'a' - 'A';
      }
    }
    return key;
  }

  /**
   * @brief Read the source port from a socket address returned by recvfrom.
   * @param from Source address from the DNS transport.
   * @param length Length of the source address.
   * @return Source port in network byte order, or zero for unsupported addresses.
   */
  uint16_t source_port(const sockaddr *from, std::size_t length) {
    if (from == nullptr || length < sizeof(sockaddr)) {
      return 0;
    }
    const void *address = from;
    if (from->sa_family == AF_INET6 && length >= sizeof(sockaddr_in6)) {
      return static_cast<const sockaddr_in6 *>(address)->sin6_port;
    }
    if (from->sa_family == AF_INET && length >= sizeof(sockaddr_in)) {
      return static_cast<const sockaddr_in *>(address)->sin_port;
    }
    return 0;
  }

  /**
   * @brief Parse a DNS address record for the receiving socket's IP family.
   * @param record Contents of an A or AAAA record.
   * @param records Receiving interface and requested address type.
   * @return Canonical host address, or an empty string for an unusable record.
   */
  std::string parse_address_record(const RecordData &record, const DiscoveryRecords &records) {
    if (records.addressType == MDNS_RECORDTYPE_A && record.length == 4) {
      sockaddr_in address {};
      mdns_record_parse_a(record.packet, record.size, record.offset, record.length, &address);
      std::array<char, INET_ADDRSTRLEN> text {};
      if (address.sin_addr.s_addr != 0 && inet_ntop(AF_INET, &address.sin_addr, text.data(), text.size()) != nullptr) {
        return text.data();
      }
    } else if (records.addressType == MDNS_RECORDTYPE_AAAA && record.length == 16) {
      sockaddr_in6 address {};
      mdns_record_parse_aaaa(record.packet, record.size, record.offset, record.length, &address);
      if (!IN6_IS_ADDR_UNSPECIFIED(&address.sin6_addr) && !IN6_IS_ADDR_MULTICAST(&address.sin6_addr)) {
        return network::format_ipv6_address(address.sin6_addr, records.interfaceIndex);
      }
    }
    return {};
  }

  /**
   * @brief Store a service pointer, service target, or host address from a verified DNS response.
   * @param records Results for the receiving interface.
   * @param type Resource record type.
   * @param name Owner name as displayed in the datagram.
   * @param record Resource data to parse.
   */
  void remember_record(DiscoveryRecords &records, uint16_t type, std::string_view name, const RecordData &record) {
    const std::string key = dns_key(name);
    std::array<char, DNS_NAME_CAPACITY> targetBuffer {};
    if (type == MDNS_RECORDTYPE_PTR && key == SERVICE_TYPE && records.instances.size() < MAX_DISCOVERY_RECORDS) {
      const auto target = mdns_record_parse_ptr(record.packet, record.size, record.offset, record.length, targetBuffer.data(), targetBuffer.size());
      if (target.length != 0) {
        records.instances.insert(dns_key({target.str, target.length}));
      }
    } else if (type == MDNS_RECORDTYPE_SRV && key.size() > SERVICE_TYPE.size() + 1 && key.compare(key.size() - SERVICE_TYPE.size() - 1, SERVICE_TYPE.size() + 1, "._nvstream._tcp.local.") == 0 && records.services.size() < MAX_DISCOVERY_RECORDS) {
      const auto service = mdns_record_parse_srv(record.packet, record.size, record.offset, record.length, targetBuffer.data(), targetBuffer.size());
      if (service.port != 0 && service.name.length != 0) {
        records.services.insert_or_assign(key, ServiceInstance {
                                                 std::string(name.substr(0, name.size() - SERVICE_TYPE.size() - 1)),
                                                 dns_key({service.name.str, service.name.length}),
                                                 service.port,
                                               });
      }
    } else if (records.addresses.size() < MAX_DISCOVERY_RECORDS && type == records.addressType) {
      if (auto address = parse_address_record(record, records); !address.empty() && records.addresses[key].size() < MAX_DISCOVERY_RECORDS) {
        records.addresses[key].insert(std::move(address));
      }
    }
  }

  /**
   * @brief Adapt the C mDNS callback to the C++ record collector.
   * @param from Datagram sender.
   * @param fromLength Size of the sender address.
   * @param section DNS message section.
   * @param type DNS record type.
   * @param recordClass DNS record class and cache flags.
   * @param ttl Remaining record lifetime.
   * @param data DNS datagram.
   * @param size Datagram size in bytes.
   * @param nameOffset Offset of the record name.
   * @param recordOffset Offset of the record data.
   * @param recordLength Length of the record data.
   * @param context Records for the receiving interface.
   * @return Zero to continue processing the response.
   */
  extern "C" int collect_record(int, const sockaddr *from, std::size_t fromLength, mdns_entry_type_t section, uint16_t, uint16_t type, uint16_t recordClass, uint32_t ttl, const void *data, std::size_t size, std::size_t nameOffset, std::size_t, std::size_t recordOffset, std::size_t recordLength, void *context) {
    const auto *packet = static_cast<const std::byte *>(data);
    if (source_port(from, fromLength) != htons(MDNS_PORT) || section == MDNS_ENTRYTYPE_AUTHORITY || (recordClass & ~MDNS_CACHE_FLUSH) != MDNS_CLASS_IN || ttl == 0 || size < 12 || (packet[2] & std::byte {0x80}) == std::byte {}) {
      return 0;
    }

    std::array<char, DNS_NAME_CAPACITY> nameBuffer {};
    const mdns_string_t owner = mdns_string_extract(data, size, &nameOffset, nameBuffer.data(), nameBuffer.size());
    if (owner.length != 0) {
      auto &records = *static_cast<DiscoveryRecords *>(context);
      remember_record(records, type, {owner.str, owner.length}, {packet, size, recordOffset, recordLength});
    }
    return 0;
  }

  /** @brief Addresses and scope available on a multicast-capable adapter. */
  struct DiscoveryInterface {
    sockaddr_in ipv4 {};  ///< IPv4 source for one-shot queries.
    sockaddr_in6 ipv6 {};  ///< Preferred link-local IPv6 source.
    uint32_t index = 0;  ///< Interface index for IPv6 multicast and link-local addresses.
  };

  /**
   * @brief Collect one source address per IP family on a local adapter.
   * @param adapter Adapter being populated.
   * @param address Local socket address.
   */
  void add_interface_address(DiscoveryInterface &adapter, const sockaddr &address) {
    const void *nativeAddress = &address;
    if (address.sa_family == AF_INET && adapter.ipv4.sin_family == 0) {
      adapter.ipv4 = *static_cast<const sockaddr_in *>(nativeAddress);
    } else if (address.sa_family == AF_INET6) {
      const auto &ipv6 = *static_cast<const sockaddr_in6 *>(nativeAddress);
      if (adapter.ipv6.sin6_family == 0 || IN6_IS_ADDR_LINKLOCAL(&ipv6.sin6_addr)) {
        adapter.ipv6 = ipv6;
      }
    }
  }

  /**
   * @brief Get local adapters so discovery can browse every multicast-capable link.
   * @return IPv4 and IPv6 source addresses grouped by adapter.
   */
  std::vector<DiscoveryInterface> local_interfaces() {
    std::vector<DiscoveryInterface> interfaces;
  #ifdef _WIN32
    ULONG size = 15000;
    const auto storage_count = [](ULONG bytes) {
      return (bytes + sizeof(IP_ADAPTER_ADDRESSES) - 1) / sizeof(IP_ADAPTER_ADDRESSES);
    };
    std::vector<IP_ADAPTER_ADDRESSES> buffer(storage_count(size));
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG status = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, buffer.data(), &size);
    if (status == ERROR_BUFFER_OVERFLOW) {
      buffer.resize(storage_count(size));
      status = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, buffer.data(), &size);
    }
    if (status != NO_ERROR) {
      return interfaces;
    }
    for (const auto *adapter = buffer.data(); adapter != nullptr; adapter = adapter->Next) {
      if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK || (adapter->Flags & IP_ADAPTER_NO_MULTICAST) != 0) {
        continue;
      }
      auto &local = interfaces.emplace_back();
      local.index = adapter->Ipv6IfIndex;
      for (const auto *address = adapter->FirstUnicastAddress; address != nullptr; address = address->Next) {
        if (address->Address.lpSockaddr != nullptr) {
          add_interface_address(local, *address->Address.lpSockaddr);
        }
      }
    }
  #else
    std::map<uint32_t, DiscoveryInterface> adapters;
    if (ifaddrs *addresses = nullptr; getifaddrs(&addresses) == 0) {
      for (const auto *address = addresses; address != nullptr; address = address->ifa_next) {
        if (address->ifa_addr == nullptr || (address->ifa_flags & (IFF_UP | IFF_MULTICAST | IFF_LOOPBACK)) != (IFF_UP | IFF_MULTICAST)) {
          continue;
        }
        if (const auto index = if_nametoindex(address->ifa_name); index != 0) {
          auto &adapter = adapters[index];
          adapter.index = index;
          add_interface_address(adapter, *address->ifa_addr);
        }
      }
      freeifaddrs(addresses);
    }
    for (const auto &[index, adapter] : adapters) {
      interfaces.push_back(adapter);
    }
  #endif
    return interfaces;
  }

  /**
   * @brief Open an ephemeral IPv6 socket on a specific multicast interface.
   *
   * One-shot queries receive unicast replies. Setting the outgoing interface
   * explicitly avoids relying on the system default for the link-local group.
   *
   * @param adapter Source address and interface.
   * @return Socket handle, or a negative value on failure.
   */
  int open_ipv6_discovery_socket(const DiscoveryInterface &adapter) {
    if (adapter.index == 0 || adapter.ipv6.sin6_family != AF_INET6) {
      return -1;
    }
    const auto handle = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
  #ifdef _WIN32
    if (handle == INVALID_SOCKET) {
      return -1;
    }
    const int mdnsSocket = static_cast<int>(handle);
    const auto *multicastIndex = static_cast<const char *>(static_cast<const void *>(&adapter.index));
  #else
    if (handle < 0) {
      return -1;
    }
    const int mdnsSocket = handle;
    const auto *multicastIndex = &adapter.index;
  #endif
    sockaddr_in6 source = adapter.ipv6;
    source.sin6_port = 0;
    source.sin6_scope_id = IN6_IS_ADDR_LINKLOCAL(&source.sin6_addr) ? adapter.index : 0;
    const auto *endpoint = static_cast<const sockaddr *>(static_cast<const void *>(&source));
    if (setsockopt(handle, IPPROTO_IPV6, IPV6_MULTICAST_IF, multicastIndex, sizeof(adapter.index)) != 0 || bind(handle, endpoint, sizeof(source)) != 0) {
      mdns_socket_close(mdnsSocket);
      return -1;
    }
    return mdnsSocket;
  }

  /**
   * @brief Send queries for answers that were omitted from the discovery response.
   * @param socket Socket receiving responses on one interface.
   * @param records Answers received so far.
   * @param requested Names and query types already sent on the socket.
   */
  void resolve_missing_records(int socket, const DiscoveryRecords &records, std::set<std::pair<std::string, mdns_record_type_t>> &requested) {
    alignas(uint32_t) std::array<std::byte, 512> query {};
    for (const std::string &instance : records.instances) {
      const auto service = records.services.find(instance);
      if (service == records.services.end()) {
        if (requested.emplace(instance, MDNS_RECORDTYPE_SRV).second) {
          mdns_query_send(socket, MDNS_RECORDTYPE_SRV, instance.data(), instance.size(), query.data(), query.size(), 0);
        }
      } else {
        const std::string &target = service->second.target;
        if (records.addresses.count(target) == 0 && requested.emplace(target, records.addressType).second) {
          mdns_query_send(socket, records.addressType, target.data(), target.size(), query.data(), query.size(), 0);
        }
      }
    }
  }

  /**
   * @brief Emit the endpoints for instances with both a service target and an address.
   * @param records Records collected on one socket.
   * @param result Discovery result to append to.
   */
  void append_discovered_instances(const DiscoveryRecords &records, network::DiscoverHostsResult &result) {
    for (const auto &instance : records.instances) {
      const auto service = records.services.find(instance);
      if (service == records.services.end()) {
        continue;
      }
      if (const auto addresses = records.addresses.find(service->second.target); addresses != records.addresses.end()) {
        for (const auto &address : addresses->second) {
          result.hosts.push_back({service->second.name, address, service->second.port});
        }
      }
    }
  }

}  // namespace

namespace network {

  DiscoverHostsResult discover_native_hosts(uint32_t timeoutMilliseconds) {
  #ifdef _WIN32
    WSADATA socketData {};
    if (WSAStartup(MAKEWORD(2, 2), &socketData) != 0) {
      return {{}, "Could not initialize Winsock for host discovery"};
    }
    std::vector<WSAPOLLFD> sockets;
  #else
    std::vector<pollfd> sockets;
  #endif
    alignas(uint32_t) std::array<std::byte, 512> query {};
    std::vector<DiscoveryRecords> records;
    const auto add_socket = [&](int socket, uint32_t index, mdns_record_type_t addressType) {
      if (socket < 0) {
        return;
      }
      if (mdns_query_send(socket, MDNS_RECORDTYPE_PTR, SERVICE_TYPE.data(), SERVICE_TYPE.size(), query.data(), query.size(), 0) < 0) {
        mdns_socket_close(socket);
        return;
      }
  #ifdef _WIN32
      sockets.push_back({static_cast<SOCKET>(socket), POLLIN, 0});
  #else
      sockets.push_back({socket, POLLIN, 0});
  #endif
      auto &entry = records.emplace_back();
      entry.interfaceIndex = index;
      entry.addressType = addressType;
    };
    for (const DiscoveryInterface &local : local_interfaces()) {
      if (local.ipv4.sin_family == AF_INET) {
        add_socket(mdns_socket_open_ipv4(&local.ipv4), local.index, MDNS_RECORDTYPE_A);
      }
      add_socket(open_ipv6_discovery_socket(local), local.index, MDNS_RECORDTYPE_AAAA);
    }

    DiscoverHostsResult result {};
    std::vector<std::set<std::pair<std::string, mdns_record_type_t>>> requested(sockets.size());
    alignas(uint32_t) std::array<std::byte, 9000> response {};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
    while (!sockets.empty() && std::chrono::steady_clock::now() < deadline) {
      const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
      const auto wait = static_cast<int>(std::clamp<int64_t>(remaining.count(), 0, INT32_MAX));
  #ifdef _WIN32
      const int ready = WSAPoll(sockets.data(), static_cast<ULONG>(sockets.size()), wait);
  #else
      const int ready = poll(sockets.data(), sockets.size(), wait);
  #endif
      if (ready <= 0) {
        break;
      }
      for (std::size_t index = 0; index < sockets.size(); ++index) {
        const auto &socket = sockets[index];
        if ((socket.revents & POLLIN) != 0) {
          const int handle = socket.fd;
          mdns_query_recv(handle, response.data(), response.size(), collect_record, &records[index], 0);
          resolve_missing_records(handle, records[index], requested[index]);
        }
      }
    }

    for (std::size_t index = 0; index < sockets.size(); ++index) {
      mdns_socket_close(sockets[index].fd);
      append_discovered_instances(records[index], result);
    }
  #ifdef _WIN32
    WSACleanup();
  #endif
    return result;
  }

}  // namespace network
#endif
