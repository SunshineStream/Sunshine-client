/**
 * @file src/network/native_host_discovery_apple.cpp
 * @brief Uses Bonjour for host discovery on macOS, iOS and tvOS.
 */
// class header include
#include "src/network/host_address.h"
#include "src/network/native_host_discovery.h"

#if defined(SUNSHINE_NATIVE_CLIENT) && defined(__APPLE__)
// standard includes
  #include <algorithm>
  #include <chrono>
  #include <map>
  #include <set>

// lib includes
  #include <arpa/inet.h>
  #include <dns_sd.h>
  #include <poll.h>

namespace {

  /**
   * @brief State of a single Bonjour instance on a particular interface.
   */
  struct BonjourService {
    DNSServiceRef connection = nullptr;  ///< Parent shared Bonjour connection.
    uint16_t port = 0;  ///< Resolved HTTP port.
    bool present = true;  ///< Whether the browse result is still advertised.
    std::set<std::string> addresses;  ///< Resolved IPv4 and scoped IPv6 addresses for this instance.
  };

  /**
   * @brief Owns the Bonjour connection and the stable callback data for a sweep.
   */
  struct BonjourBrowse {
    DNSServiceRef connection = nullptr;  ///< Parent connection that owns the child operations.
    std::map<std::pair<uint32_t, std::string>, BonjourService> services;  ///< Services by interface index and instance name.
    DNSServiceErrorType error = kDNSServiceErr_NoError;  ///< Last browse error.

    /** @brief Stop the browse and all resolutions before releasing their callback contexts. */
    ~BonjourBrowse() {
      if (connection != nullptr) {
        DNSServiceRefDeallocate(connection);
      }
    }
  };

  /**
   * @brief Add or remove a resolved numeric address from an instance.
   * @param flags Bonjour event flags.
   * @param interfaceIndex Bonjour interface index used for link-local addresses.
   * @param error Result of the address lookup.
   * @param address Resolved network address.
   * @param context Instance that owns the lookup.
   */
  void DNSSD_API resolved_address(DNSServiceRef, DNSServiceFlags flags, uint32_t interfaceIndex, DNSServiceErrorType error, const char *, const sockaddr *address, uint32_t, void *context) {
    if (error != kDNSServiceErr_NoError || address == nullptr) {
      return;
    }
    auto &service = *static_cast<BonjourService *>(context);
    std::string text;
    if (address->sa_family == AF_INET6) {
      const auto &ipv6 = reinterpret_cast<const sockaddr_in6 &>(*address);
      text = network::format_ipv6_address(ipv6.sin6_addr, interfaceIndex);
    } else if (address->sa_family == AF_INET) {
      char buffer[INET_ADDRSTRLEN] {};
      if (inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in &>(*address).sin_addr, buffer, sizeof(buffer)) != nullptr) {
        text = buffer;
      }
    }
    if (text.empty()) {
      return;
    }
    if ((flags & kDNSServiceFlagsAdd) != 0) {
      service.addresses.emplace(text);
    } else {
      service.addresses.erase(text);
    }
  }

  /**
   * @brief Resolve the SRV target to IPv4 and IPv6 on the same interface that reported the service.
   * @param interfaceIndex Bonjour interface index.
   * @param error Result of the service resolution.
   * @param hostTarget DNS target name.
   * @param networkPort HTTP port in network byte order.
   * @param context Instance that owns the lookup.
   */
  void DNSSD_API resolved_service(DNSServiceRef, DNSServiceFlags, uint32_t interfaceIndex, DNSServiceErrorType error, const char *, const char *hostTarget, uint16_t networkPort, uint16_t, const unsigned char *, void *context) {
    if (error != kDNSServiceErr_NoError || networkPort == 0) {
      return;
    }
    auto &service = *static_cast<BonjourService *>(context);
    if (service.port == 0) {
      DNSServiceRef lookup = service.connection;
      if (DNSServiceGetAddrInfo(&lookup, kDNSServiceFlagsShareConnection, interfaceIndex, kDNSServiceProtocol_IPv4 | kDNSServiceProtocol_IPv6, hostTarget, resolved_address, &service) == kDNSServiceErr_NoError) {
        service.port = ntohs(networkPort);
      }
    }
  }

  /**
   * @brief Track an advertised Bonjour instance and start resolving new services.
   * @param flags Bonjour event flags.
   * @param interfaceIndex Bonjour interface index.
   * @param error Result of the browse.
   * @param name Service instance name.
   * @param type Service registration type.
   * @param domain Browse domain.
   * @param context Current browse sweep.
   */
  void DNSSD_API browsed_service(DNSServiceRef, DNSServiceFlags flags, uint32_t interfaceIndex, DNSServiceErrorType error, const char *name, const char *type, const char *domain, void *context) {
    auto &browse = *static_cast<BonjourBrowse *>(context);
    if (error != kDNSServiceErr_NoError) {
      browse.error = error;
      return;
    }
    const auto key = std::make_pair(interfaceIndex, std::string(name));
    const bool present = (flags & kDNSServiceFlagsAdd) != 0;
    if (auto found = browse.services.find(key); found != browse.services.end()) {
      found->second.present = present;
    } else if (present && browse.services.size() < 256) {
      auto &service = browse.services[key];
      service.connection = browse.connection;
      DNSServiceRef resolver = browse.connection;
      if (DNSServiceResolve(&resolver, kDNSServiceFlagsShareConnection, interfaceIndex, name, type, domain, resolved_service, &service) != kDNSServiceErr_NoError) {
        browse.services.erase(key);
      }
    }
  }

}  // namespace

namespace network {

  DiscoverHostsResult discover_native_hosts(uint32_t timeoutMilliseconds) {
    BonjourBrowse browse;
    DNSServiceErrorType error = DNSServiceCreateConnection(&browse.connection);
    if (error == kDNSServiceErr_NoError) {
      DNSServiceRef browser = browse.connection;
      error = DNSServiceBrowse(&browser, kDNSServiceFlagsShareConnection, 0, "_nvstream._tcp", "local.", browsed_service, &browse);
    }
    if (error != kDNSServiceErr_NoError) {
      return {{}, "Could not start Bonjour host discovery (" + std::to_string(error) + ")"};
    }

    pollfd descriptor {DNSServiceRefSockFD(browse.connection), POLLIN, 0};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
    while (browse.error == kDNSServiceErr_NoError && std::chrono::steady_clock::now() < deadline) {
      const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
      if (poll(&descriptor, 1, static_cast<int>(std::clamp<int64_t>(remaining.count(), 0, INT32_MAX))) <= 0 || (descriptor.revents & POLLIN) == 0) {
        break;
      }
      if (const auto status = DNSServiceProcessResult(browse.connection); status != kDNSServiceErr_NoError) {
        browse.error = status;
      }
    }

    DiscoverHostsResult result {};
    if (browse.error != kDNSServiceErr_NoError) {
      result.errorMessage = "Bonjour host discovery failed (" + std::to_string(browse.error) + ")";
      return result;
    }
    for (const auto &[key, service] : browse.services) {
      if (service.present) {
        for (const std::string &address : service.addresses) {
          result.hosts.push_back({key.second, address, service.port});
        }
      }
    }
    return result;
  }

}  // namespace network
#endif
