/**
 * @file src/input/steam_controller.cpp
 * @brief Implements the Steam Controller (2nd generation) protocol translation.
 */
// class header include
#include "src/input/steam_controller.h"

// standard includes
#include <algorithm>
#include <cstddef>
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

  void SteamHapticQueue::bind(unsigned int slot, std::uint32_t device) {
    if (slot < devices_.size()) {
      const std::lock_guard lock(mutex_);
      devices_[slot] = device;
    }
  }

  void SteamHapticQueue::enqueue(unsigned int slot, const LI_CONTROLLER_HAPTIC_EFFECT &effect) {
    const auto report = steam_haptic_report(effect);
    if (slot >= devices_.size() || report.size == 0) {
      return;
    }
    const std::lock_guard lock(mutex_);
    if (const auto device = devices_[slot]; device != 0) {
      // Keep recent feedback when the input thread falls behind.
      constexpr std::size_t maxPendingEffects = 32;
      if (pending_.size() == maxPendingEffects) {
        pending_.erase(pending_.begin());
      }
      pending_.push_back({slot, device, report});
    }
  }

  std::vector<PendingSteamHaptic> SteamHapticQueue::take() {
    const std::lock_guard lock(mutex_);
    return std::exchange(pending_, {});
  }

  void SteamHapticQueue::clear() {
    const std::lock_guard lock(mutex_);
    devices_.fill(0);
    pending_.clear();
  }
}  // namespace input
