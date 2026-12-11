/**
 * @file tests/unit/network/host_address_test.cpp
 * @brief Checks numeric address classification for same-machine streaming.
 */
// test header include
#include "src/network/host_address.h"

// lib includes
#include <lizardbyte/common/testing.h>

namespace {

  /** @brief Treat IPv4, IPv6 and IPv4-mapped loopback as local. */
  TEST(HostAddressTest, RecognizesLoopbackEndpoints) {
    EXPECT_TRUE(network::is_local_host_address("127.0.0.1"));
    EXPECT_TRUE(network::is_local_host_address("127.47.2.3"));
    EXPECT_TRUE(network::is_local_host_address("::1"));
    EXPECT_TRUE(network::is_local_host_address("[0:0:0:0:0:0:0:1]"));
    EXPECT_TRUE(network::is_local_host_address("::ffff:127.0.0.1"));
  }

  /** @brief Unspecified, multicast and invalid inputs do not identify a local host. */
  TEST(HostAddressTest, RejectsUnusableEndpoints) {
    EXPECT_FALSE(network::is_local_host_address(""));
    EXPECT_FALSE(network::is_local_host_address("0.0.0.0"));
    EXPECT_FALSE(network::is_local_host_address("::"));
    EXPECT_FALSE(network::is_local_host_address("224.0.0.1"));
    EXPECT_FALSE(network::is_local_host_address("ff02::1"));
    EXPECT_FALSE(network::is_local_host_address("127.0.0.1:47989"));
    EXPECT_FALSE(network::is_local_host_address("localhost"));
  }

}  // namespace
