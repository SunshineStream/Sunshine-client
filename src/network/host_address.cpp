/**
 * @file src/network/host_address.cpp
 * @brief Parse and format IPv6 literals without resolving DNS names.
 */
// class header include
#include "src/network/host_address.h"

// standard includes
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>

#if defined(NXDK)
  #include <lwip/inet.h>
#elif defined(_WIN32)
  #include <netioapi.h>
#else
  #include <arpa/inet.h>
  #include <net/if.h>
#endif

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

}  // namespace network
