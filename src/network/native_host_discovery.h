/**
 * @file src/network/native_host_discovery.h
 * @brief Declares the desktop and mobile DNS-SD platform adapter.
 */
#pragma once

// local includes
#include "src/network/host_discovery.h"

namespace network {

  /**
   * @brief Browse the local network for Sunshine services using the native client platform.
   * @param timeoutMilliseconds Maximum time to browse and resolve services.
   * @return Resolved numeric endpoints before endpoint normalization and deduplication.
   */
  DiscoverHostsResult discover_native_hosts(uint32_t timeoutMilliseconds);

}  // namespace network
