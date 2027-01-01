/**
 * @file tests/unit/input/steam_controller_test.cpp
 * @brief Verifies the Triton raw-button mapping and addressable HID output reports.
 */
// test header include
#include "src/input/steam_controller.h"

// standard includes
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

// lib includes
#include <lizardbyte/common/testing.h>

/** @brief Grip and stick contacts have their own flags, independent of both trigger and trackpad clicks. */
TEST(SteamControllerTest, MapsExtendedRawButtonsIndependently) {
  EXPECT_EQ(input::steam_extended_button_flag(15), 0);
  EXPECT_EQ(input::steam_extended_button_flag(16), STEAM_RIGHT_TOUCHPAD_FLAG);
  EXPECT_EQ(input::steam_extended_button_flag(17), 0);  // Left trackpad is the ordinary SDL touchpad button.
  EXPECT_EQ(input::steam_extended_button_flag(18), STEAM_RIGHT_STICK_TOUCH_FLAG);
  EXPECT_EQ(input::steam_extended_button_flag(19), STEAM_LEFT_STICK_TOUCH_FLAG);
  EXPECT_EQ(input::steam_extended_button_flag(20), STEAM_RIGHT_GRIP_TOUCH_FLAG);
  EXPECT_EQ(input::steam_extended_button_flag(21), STEAM_LEFT_GRIP_TOUCH_FLAG);
  EXPECT_EQ(input::steam_extended_button_flag(22), STEAM_LEFT_TRIGGER_CLICK_FLAG);
  EXPECT_EQ(input::steam_extended_button_flag(23), STEAM_RIGHT_TRIGGER_CLICK_FLAG);
  EXPECT_EQ(input::steam_extended_button_flag(24), 0);
}

/** @brief Play and stop simple commands on the requested actuator with signed gain intact. */
TEST(SteamControllerTest, EncodesTargetedHapticCommands) {
  constexpr std::array<std::uint8_t, 5> commands {LI_HAPTIC_EFFECT_OFF, LI_HAPTIC_EFFECT_TICK, LI_HAPTIC_EFFECT_CLICK, LI_HAPTIC_EFFECT_RUMBLE, LI_HAPTIC_EFFECT_NOISE};
  for (const auto command : commands) {
    const auto report = input::steam_haptic_report({.target = LI_HAPTIC_TARGET_RIGHT, .kind = command, .gainDb = -12});
    EXPECT_EQ(report.size, 4);
    EXPECT_EQ(report.bytes, (std::array<std::uint8_t, 10> {0x82, LI_HAPTIC_TARGET_RIGHT, command, 0xf4}));
  }
  const auto script = input::steam_haptic_report({.target = LI_HAPTIC_TARGET_BOTH, .kind = LI_HAPTIC_EFFECT_SCRIPT, .gainDb = -1, .scriptId = 9});
  EXPECT_EQ(script.size, 4);
  EXPECT_EQ(script.bytes, (std::array<std::uint8_t, 10> {0x85, LI_HAPTIC_TARGET_BOTH, 9, 0xff}));
}

/** @brief Preserve pulse periods in microseconds and saturate values that exceed the hardware field. */
TEST(SteamControllerTest, EncodesAndBoundsPulseTimings) {
  LI_CONTROLLER_HAPTIC_EFFECT effect {.target = LI_HAPTIC_TARGET_LEFT, .kind = LI_HAPTIC_EFFECT_PULSE, .durationUs = 0x1234, .intervalUs = 0x4567, .repeatCount = 0x89ab};
  const auto report = input::steam_haptic_report(effect);
  EXPECT_EQ(report.size, 8);
  EXPECT_EQ(report.bytes, (std::array<std::uint8_t, 10> {0x81, LI_HAPTIC_TARGET_LEFT, 0x34, 0x12, 0x67, 0x45, 0xab, 0x89}));
  effect.durationUs = -1;
  effect.intervalUs = std::numeric_limits<std::uint32_t>::max();
  EXPECT_EQ(input::steam_haptic_report(effect).bytes, (std::array<std::uint8_t, 10> {0x81, LI_HAPTIC_TARGET_LEFT, 0, 0, 0xff, 0xff, 0xab, 0x89}));
}

/** @brief Encode tone and sweep frequencies with the hardware's millisecond duration fields. */
TEST(SteamControllerTest, EncodesToneAndSweepTimings) {
  const auto tone = input::steam_haptic_report({.target = LI_HAPTIC_TARGET_RIGHT, .kind = LI_HAPTIC_EFFECT_TONE, .gainDb = -3, .frequencyHz = 345, .durationUs = 400900, .lfoFrequencyHz = 22, .lfoDepthPercent = 50});
  EXPECT_EQ(tone.size, 10);
  EXPECT_EQ(tone.bytes, (std::array<std::uint8_t, 10> {0x83, LI_HAPTIC_TARGET_RIGHT, 0xfd, 0x59, 0x01, 0x90, 0x01, 22, 0, 50}));
  const auto sweep = input::steam_haptic_report({.target = LI_HAPTIC_TARGET_BOTH, .kind = LI_HAPTIC_EFFECT_LOGARITHMIC_SWEEP, .gainDb = -6, .durationUs = std::numeric_limits<std::int32_t>::max(), .startFrequencyHz = 200, .endFrequencyHz = 600});
  EXPECT_EQ(sweep.size, 9);
  EXPECT_EQ(sweep.bytes, (std::array<std::uint8_t, 10> {0x84, LI_HAPTIC_TARGET_BOTH, 0xfa, 0xff, 0xff, 0xc8, 0, 0x58, 0x02}));
}

/** @brief Unsupported targets and effect kinds produce no HID write. */
TEST(SteamControllerTest, RejectsUnsupportedEffects) {
  EXPECT_EQ(input::steam_haptic_report({.target = 4, .kind = LI_HAPTIC_EFFECT_CLICK}).size, 0);
  EXPECT_EQ(input::steam_haptic_report({.target = LI_HAPTIC_TARGET_LEFT, .kind = 0xff}).size, 0);
}

/** @brief Keep effects ordered and attached to the original SDL instance when a slot is reused. */
TEST(SteamHapticQueueTest, PreservesDeviceIdentityAndEffectOrder) {
  input::SteamHapticQueue queue;
  constexpr unsigned int slot = input::MAX_STREAM_CONTROLLERS - 1;
  queue.bind(slot, 10);
  queue.enqueue(slot, {.target = LI_HAPTIC_TARGET_LEFT, .kind = LI_HAPTIC_EFFECT_CLICK});
  queue.bind(slot, 20);
  queue.enqueue(slot, {.target = LI_HAPTIC_TARGET_RIGHT, .kind = LI_HAPTIC_EFFECT_OFF});

  const auto effects = queue.take();
  ASSERT_EQ(effects.size(), 2U);
  EXPECT_EQ(effects[0].slot, slot);
  EXPECT_EQ(effects[0].device, 10U);
  EXPECT_EQ(effects[0].report.bytes[1], LI_HAPTIC_TARGET_LEFT);
  EXPECT_EQ(effects[1].slot, slot);
  EXPECT_EQ(effects[1].device, 20U);
  EXPECT_EQ(effects[1].report.bytes[1], LI_HAPTIC_TARGET_RIGHT);
  EXPECT_EQ(effects[1].report.bytes[2], LI_HAPTIC_EFFECT_OFF);
  EXPECT_TRUE(queue.take().empty());
}

/** @brief Ignore feedback for unsupported or unbound slots and reset the queue at teardown. */
TEST(SteamHapticQueueTest, IgnoresUnboundAndInvalidRequests) {
  input::SteamHapticQueue queue;
  constexpr LI_CONTROLLER_HAPTIC_EFFECT click {.target = LI_HAPTIC_TARGET_LEFT, .kind = LI_HAPTIC_EFFECT_CLICK};
  queue.bind(input::MAX_STREAM_CONTROLLERS, 10);
  queue.enqueue(input::MAX_STREAM_CONTROLLERS, click);
  queue.enqueue(0, click);
  queue.bind(0, 10);
  queue.enqueue(0, {.target = LI_HAPTIC_TARGET_LEFT, .kind = 0xff});
  EXPECT_TRUE(queue.take().empty());

  queue.enqueue(0, click);
  queue.clear();
  queue.enqueue(0, click);
  EXPECT_TRUE(queue.take().empty());
}

/** @brief Bound pending feedback while preserving the order of the most recent reports. */
TEST(SteamHapticQueueTest, DropsOldestReportsWhenFull) {
  input::SteamHapticQueue queue;
  queue.bind(0, 10);
  for (std::uint8_t i = 0; i < 40; ++i) {
    queue.enqueue(0, {.target = LI_HAPTIC_TARGET_BOTH, .kind = LI_HAPTIC_EFFECT_SCRIPT, .scriptId = i});
  }
  const auto effects = queue.take();
  ASSERT_EQ(effects.size(), 32U);
  for (std::size_t i = 0; i < effects.size(); ++i) {
    EXPECT_EQ(effects[i].report.bytes[2], i + 8);
  }
}
