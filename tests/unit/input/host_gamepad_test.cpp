/**
 * @file tests/unit/input/host_gamepad_test.cpp
 * @brief Exercises the same-machine gamepad forwarding policy without SDL or hardware.
 */
// test header include
#include "src/input/host_gamepad.h"

// lib includes
#include <lizardbyte/common/testing.h>

namespace {

  /** @brief A Sunshine gamepad is filtered only when the connected host is local. */
  TEST(HostGamepadTest, RejectsHostOutputOnlyForLocalStreams) {
    constexpr auto name = "Sunshine (libvirtualhid) X-Box One Controller";
    EXPECT_TRUE(input::is_host_gamepad(true, name, {}));
    EXPECT_FALSE(input::is_host_gamepad(false, name, {}));
  }

  /** @brief Physical pads and other applications' virtual pads remain eligible. */
  TEST(HostGamepadTest, AcceptsPhysicalAndUnrelatedVirtualPads) {
    EXPECT_FALSE(input::is_host_gamepad(true, "Xbox One Controller", {}));
    EXPECT_FALSE(input::is_host_gamepad(true, "(libvirtualhid) X-Box One Controller", {}));
    EXPECT_FALSE(input::is_host_gamepad(true, "Steam Virtual Gamepad", {}));
    EXPECT_FALSE(input::is_host_gamepad(true, {}, {}));
  }

  /** @brief Require the Sunshine product prefix and a controller description. */
  TEST(HostGamepadTest, RequiresACompleteSunshineProductName) {
    EXPECT_TRUE(input::is_host_gamepad(true, "Sunshine (libvirtualhid) PS5 Controller", {}));
    EXPECT_FALSE(input::is_host_gamepad(true, "Test Sunshine (libvirtualhid) PS5 Controller", {}));
    EXPECT_FALSE(input::is_host_gamepad(true, "Sunshine (libvirtualhid) ", {}));
  }

}  // namespace
