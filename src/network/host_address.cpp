/**
 * @file src/network/host_address.cpp
 * @brief Parse, format and compare numeric host addresses.
 */
// class header include
#include "src/network/host_address.h"

// standard includes
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstring>
#include <iterator>
#include <vector>

#if defined(NXDK)
  #include <lwip/inet.h>
#elif defined(_WIN32)
  #include <iphlpapi.h>
  #include <netioapi.h>
#else
  #include <arpa/inet.h>
  #if !defined(__ANDROID__)
    #include <ifaddrs.h>
  #endif
  #include <net/if.h>
#endif

namespace {

  /**
   * @brief Store comparable address bytes and the scope of link-local IPv6 addresses.
   */
  struct LocalAddress {
    in_addr ipv4 {};  ///< IPv4 address when isIpv4 is true.
    in6_addr ipv6 {};  ///< Native IPv6 address when isIpv4 is false.
    uint32_t scope = 0;  ///< Link-local IPv6 interface index.
    bool isIpv4 = false;  ///< Also true for IPv4-mapped IPv6 addresses.
  };

  /**
   * @brief Normalize an IPv6 socket address, extracting IPv4-mapped addresses.
   * @param address Address returned by the OS or parsed from a host literal.
   * @return Address in the form used for local comparisons.
   */
  LocalAddress local_address(const sockaddr_in6 &address) {
    if (IN6_IS_ADDR_V4MAPPED(&address.sin6_addr)) {
      LocalAddress mapped {};
      mapped.isIpv4 = true;
      std::memcpy(&mapped.ipv4, &address.sin6_addr.s6_addr[12], sizeof(mapped.ipv4));
      return mapped;
    }
    return {{}, address.sin6_addr, IN6_IS_ADDR_LINKLOCAL(&address.sin6_addr) ? address.sin6_scope_id : 0, false};
  }

  /**
   * @brief Compare address bytes and IPv6 scope with the normalized stream endpoint.
   * @param endpoint Address used for the stream.
   * @param address Address assigned to a local interface.
   * @return True when both addresses refer to the same interface endpoint.
   */
  [[maybe_unused]] bool matches_local_address(const LocalAddress &endpoint, const sockaddr &address) {
    const void *native = &address;
    if (address.sa_family == AF_INET) {
      return endpoint.isIpv4 && endpoint.ipv4.s_addr == static_cast<const sockaddr_in *>(native)->sin_addr.s_addr;
    }
    if (address.sa_family == AF_INET6) {
      const auto candidate = local_address(*static_cast<const sockaddr_in6 *>(native));
      if (endpoint.isIpv4 && candidate.isIpv4) {
        return endpoint.ipv4.s_addr == candidate.ipv4.s_addr;
      }
      return !endpoint.isIpv4 && !candidate.isIpv4 && endpoint.scope == candidate.scope &&
             std::equal(std::begin(endpoint.ipv6.s6_addr), std::end(endpoint.ipv6.s6_addr), std::begin(candidate.ipv6.s6_addr));
    }
    return false;
  }

}  // namespace

namespace network {

  bool parse_ipv6_address(std::string_view text, sockaddr_in6 &address) {
    address = {};
    if (text.size() >= 2 && text.front() == '[' && text.back() == ']') {
      text.remove_prefix(1);
      text.remove_suffix(1);
    }
    if (text.empty() || text.find('\0') != std::string_view::npos) {
      return false;
    }

    if (const auto percent = text.find('%'); percent != std::string_view::npos) {
      const std::string_view scope = text.substr(percent + 1);
      if (const auto parsed = std::from_chars(scope.data(), scope.data() + scope.size(), address.sin6_scope_id); parsed.ec != std::errc {} || parsed.ptr != scope.data() + scope.size()) {
#ifndef NXDK
        address.sin6_scope_id = if_nametoindex(std::string(scope).c_str());
#else
        return false;
#endif
      }
      if (address.sin6_scope_id == 0) {
        return false;
      }
      text = text.substr(0, percent);
    }
    address.sin6_family = AF_INET6;
#if defined(__APPLE__) || defined(NXDK)
    address.sin6_len = sizeof(address);
#endif
    return inet_pton(AF_INET6, std::string(text).c_str(), &address.sin6_addr) == 1 &&
           (address.sin6_scope_id == 0 || IN6_IS_ADDR_LINKLOCAL(&address.sin6_addr));
  }

  std::string format_ipv6_address(const in6_addr &address, uint32_t interfaceIndex) {
    std::array<char, INET6_ADDRSTRLEN> text {};
    if (inet_ntop(AF_INET6, &address, text.data(), text.size()) == nullptr) {
      return {};
    }
    std::string result(text.data());
    // lwIP prints uppercase hex. Saved and discovered endpoints must compare identically across platforms.
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char digit) {
      return static_cast<char>(std::tolower(digit));
    });
    if (interfaceIndex != 0 && IN6_IS_ADDR_LINKLOCAL(&address)) {
      result += '%' + std::to_string(interfaceIndex);
    }
    return result;
  }

  std::string format_host_endpoint(std::string_view address, uint16_t port) {
    const std::string portText = std::to_string(port);
    if (address.find(':') != std::string_view::npos) {
      return '[' + std::string(address) + "]:" + portText;
    }
    return std::string(address) + ':' + portText;
  }

  bool is_local_host_address(std::string_view address) {
    if (address.empty() || address.find('\0') != std::string_view::npos) {
      return false;
    }

    LocalAddress endpoint {};
    if (sockaddr_in6 ipv6 {}; parse_ipv6_address(address, ipv6)) {
      endpoint = local_address(ipv6);
    } else if (inet_pton(AF_INET, std::string(address).c_str(), &endpoint.ipv4) == 1) {
      endpoint.isIpv4 = true;
    } else {
      return false;
    }

    if (endpoint.isIpv4) {
      const auto ipv4 = ntohl(endpoint.ipv4.s_addr);
      if (ipv4 >> 24U == 127) {
        return true;
      }
      if (ipv4 == 0 || ipv4 >= 0xE0000000U) {
        return false;
      }
    } else {
      if (IN6_IS_ADDR_LOOPBACK(&endpoint.ipv6)) {
        return true;
      }
      if (IN6_IS_ADDR_UNSPECIFIED(&endpoint.ipv6) || IN6_IS_ADDR_MULTICAST(&endpoint.ipv6)) {
        return false;
      }
    }

#if defined(_WIN32) && !defined(NXDK)
    ULONG bytes = 15000;
    const auto entries_for = [](ULONG size) {
      return (size + sizeof(IP_ADAPTER_ADDRESSES) - 1) / sizeof(IP_ADAPTER_ADDRESSES);
    };
    std::vector<IP_ADAPTER_ADDRESSES> adapters(entries_for(bytes));
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG status = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters.data(), &bytes);
    if (status == ERROR_BUFFER_OVERFLOW) {
      adapters.resize(entries_for(bytes));
      status = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters.data(), &bytes);
    }
    if (status == NO_ERROR) {
      for (const auto *adapter = adapters.data(); adapter != nullptr; adapter = adapter->Next) {
        for (const auto *entry = adapter->FirstUnicastAddress; entry != nullptr; entry = entry->Next) {
          if (entry->Address.lpSockaddr != nullptr && matches_local_address(endpoint, *entry->Address.lpSockaddr)) {
            return true;
          }
        }
      }
    }
#elif !defined(NXDK) && !defined(__ANDROID__)
    if (ifaddrs *interfaces = nullptr; getifaddrs(&interfaces) == 0) {
      bool found = false;
      for (const auto *entry = interfaces; entry != nullptr && !found; entry = entry->ifa_next) {
        found = entry->ifa_addr != nullptr && matches_local_address(endpoint, *entry->ifa_addr);
      }
      freeifaddrs(interfaces);
      return found;
    }
#endif
    return false;
  }

}  // namespace network
