/**
 * @file src/input/steam_controller.cpp
 * @brief Implements the Steam Controller (2nd generation) protocol translation.
 */
// class header include
#include "src/input/steam_controller.h"

// standard includes
#include <algorithm>
#include <limits>

namespace {
  /**
   * @brief Write a nonnegative value into a little-endian, unsigned HID field.
   * @param destination First byte of the two-byte report field.
   * @param value Effect parameter before saturation to the HID field width.
   */
  void write_haptic_u16(std::uint8_t *destination, std::uint32_t value) {
    value = std::min<std::uint32_t>(value, std::numeric_limits<std::uint16_t>::max());
    destination[0] = static_cast<std::uint8_t>(value);
    destination[1] = static_cast<std::uint8_t>(value >> 8);
  }
}  // namespace

namespace input {
  int steam_extended_button_flag(int button) {
    const auto it = std::find_if(STEAM_EXTENDED_BUTTONS.begin(), STEAM_EXTENDED_BUTTONS.end(), [button](const auto &entry) {
      return entry.first == button;
    });
    return it == STEAM_EXTENDED_BUTTONS.end() ? 0 : it->second;
  }

  SteamHapticReport steam_haptic_report(const LI_CONTROLLER_HAPTIC_EFFECT &effect) {
    if (effect.target > LI_HAPTIC_TARGET_BOTH) {
      return {};
    }
    const auto gain = static_cast<std::uint8_t>(effect.gainDb);
    const auto durationUs = static_cast<std::uint32_t>(std::max<std::int32_t>(effect.durationUs, 0));
    switch (effect.kind) {
      case LI_HAPTIC_EFFECT_OFF:
      case LI_HAPTIC_EFFECT_TICK:
      case LI_HAPTIC_EFFECT_CLICK:
      case LI_HAPTIC_EFFECT_RUMBLE:
      case LI_HAPTIC_EFFECT_NOISE:
        return {{0x82, effect.target, effect.kind, gain}, 4};
      case LI_HAPTIC_EFFECT_SCRIPT:
        return {{0x85, effect.target, effect.scriptId, gain}, 4};
      case LI_HAPTIC_EFFECT_PULSE:
        {
          SteamHapticReport report {{0x81, effect.target}, 8};
          write_haptic_u16(&report.bytes[2], durationUs);
          write_haptic_u16(&report.bytes[4], effect.intervalUs);
          write_haptic_u16(&report.bytes[6], effect.repeatCount);
          return report;
        }
      case LI_HAPTIC_EFFECT_TONE:
        {
          SteamHapticReport report {{0x83, effect.target, gain}, 10};
          write_haptic_u16(&report.bytes[3], effect.frequencyHz);
          write_haptic_u16(&report.bytes[5], durationUs / 1000);
          write_haptic_u16(&report.bytes[7], effect.lfoFrequencyHz);
          report.bytes[9] = effect.lfoDepthPercent;
          return report;
        }
      case LI_HAPTIC_EFFECT_LOGARITHMIC_SWEEP:
        {
          SteamHapticReport report {{0x84, effect.target, gain}, 9};
          write_haptic_u16(&report.bytes[3], durationUs / 1000);
          write_haptic_u16(&report.bytes[5], effect.startFrequencyHz);
          write_haptic_u16(&report.bytes[7], effect.endFrequencyHz);
          return report;
        }
      default:
        return {};
    }
  }
}  // namespace input
