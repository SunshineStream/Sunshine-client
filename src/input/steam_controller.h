/**
 * @file src/input/steam_controller.h
 * @brief Steam Controller (2nd generation) input and haptic report translation.
 */
#pragma once

// standard includes
#include <array>
#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

// lib includes
#include <Limelight.h>

// local includes
#include "src/input/stream_input.h"

namespace input {
  inline constexpr int STEAM_LEFT_TRIGGER_BUTTON = 22;  ///< Raw left click in the SDL 3.4 Triton backports.
  inline constexpr int STEAM_RIGHT_TRIGGER_BUTTON = 23;  ///< Raw right click in the SDL 3.4 Triton backports.
  inline constexpr int STEAM_CAPACITIVE_BUTTONS = STEAM_LEFT_STICK_TOUCH_FLAG | STEAM_RIGHT_STICK_TOUCH_FLAG |
                                                  STEAM_LEFT_GRIP_TOUCH_FLAG | STEAM_RIGHT_GRIP_TOUCH_FLAG;  ///< Contacts that can stay active while the player holds the pad.

  // The desktop/mobile and XBDK SDL backports expose the same raw indices. XBDK's
  // MISC3/MISC4 bindings still point to the capacitive sticks.
  inline constexpr std::array STEAM_EXTENDED_BUTTONS {
    std::pair {16, STEAM_RIGHT_TOUCHPAD_FLAG},
    std::pair {18, STEAM_RIGHT_STICK_TOUCH_FLAG},
    std::pair {19, STEAM_LEFT_STICK_TOUCH_FLAG},
    std::pair {20, STEAM_RIGHT_GRIP_TOUCH_FLAG},
    std::pair {21, STEAM_LEFT_GRIP_TOUCH_FLAG},
    std::pair {STEAM_LEFT_TRIGGER_BUTTON, STEAM_LEFT_TRIGGER_CLICK_FLAG},
    std::pair {STEAM_RIGHT_TRIGGER_BUTTON, STEAM_RIGHT_TRIGGER_CLICK_FLAG},
  };  ///< Raw Triton button indices and their Moonlight flags.

  /**
   * @brief Translate an extended Triton joystick button to its streaming bit.
   * @param button Raw SDL button index from the SDL 3.4 Triton HIDAPI driver.
   * @return The Moonlight button flag, or zero for an ordinary joystick button.
   */
  int steam_extended_button_flag(int button);

  /**
   * @brief One Triton HID output report ready for SDL.
   */
  struct SteamHapticReport {
    std::array<std::uint8_t, 10> bytes {};  ///< Serialized report including its HID report ID.
    int size = 0;  ///< Report length in bytes, or zero for an unsupported effect.
  };

  /**
   * @brief Encode an addressable controller effect as a Triton HID output report.
   * @param effect Effect and actuator target received from Sunshine.
   * @return Encoded report, with a zero size for an unknown target or effect kind.
   */
  SteamHapticReport steam_haptic_report(const LI_CONTROLLER_HAPTIC_EFFECT &effect);

  /** @brief A haptic report for the controller that owned a slot when feedback arrived. */
  struct PendingSteamHaptic {
    unsigned int slot;  ///< Host controller number.
    std::uint32_t device;  ///< SDL instance that owned the slot.
    SteamHapticReport report;  ///< Encoded controller output report.
  };

  /** @brief Transfers ordered haptic effects from the transport thread to the input thread. */
  class SteamHapticQueue {
  public:
    /**
     * @brief Publish which haptic-capable device is assigned to one stream slot.
     * @param slot Host controller number.
     * @param device Current SDL instance ID, or zero when unassigned or unsupported.
     */
    void bind(unsigned int slot, std::uint32_t device);

    /**
     * @brief Queue one supported haptic effect for the device currently bound to a slot.
     * @param slot Host controller number.
     * @param effect Effect received from the host.
     */
    void enqueue(unsigned int slot, const LI_CONTROLLER_HAPTIC_EFFECT &effect);

    /**
     * @brief Move the queued effects to the input thread in arrival order.
     * @return Reports with the slot and device observed at enqueue time.
     */
    std::vector<PendingSteamHaptic> take();

    /** @brief Drop pending feedback and clear all slot assignments at session teardown. */
    void clear();

  private:
    std::mutex mutex_;  ///< Protects the queue and its slot bindings.
    std::array<std::uint32_t, MAX_STREAM_CONTROLLERS> devices_ {};  ///< Capable device per slot, or zero.
    std::vector<PendingSteamHaptic> pending_;  ///< Bounded effects awaiting the input thread.
  };
}  // namespace input
