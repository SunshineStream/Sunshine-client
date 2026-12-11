/**
 * @file src/network/host_address.h
 * @brief Portable parsing and formatting of numeric host endpoints.
 */
#pragma once

// standard includes
#include <cstdint>
#include <string>
#include <string_view>

#if defined(NXDK)
  #include <lwip/sockets.h>
#elif defined(_WIN32)
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <netinet/in.h>
#endif

namespace network {

  /**
   * @brief Parse an IPv6 literal with an optional interface scope.
   * @param text Numeric address, optionally bracketed and scoped with a percent suffix.
   * @param address Parsed socket address.
   * @return True when the literal and its scope are valid.
   */
  bool parse_ipv6_address(std::string_view text, sockaddr_in6 &address);

  /**
   * @brief Format an IPv6 address and preserve the interface of a link-local address.
   * @param address IPv6 address bytes.
   * @param interfaceIndex Scope index supplied by the socket or discovery adapter.
   * @return Canonical lowercase literal, or an empty string on failure.
   */
  std::string format_ipv6_address(const in6_addr &address, uint32_t interfaceIndex);

  /**
   * @brief Format a numeric address and port for an HTTP authority or endpoint label.
   * @param address Numeric address without brackets.
   * @param port TCP port.
   * @return Formatted endpoint, with brackets around IPv6.
   */
  std::string format_host_endpoint(std::string_view address, uint16_t port);

  /**
   * @brief Check whether a numeric host address belongs to this machine.
   * @param address Numeric IPv4 or IPv6 endpoint, without its port.
   * @return True for loopback and addresses assigned to a local interface.
   */
  bool is_local_host_address(std::string_view address);

}  // namespace network
