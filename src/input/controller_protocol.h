/**
 * @file src/input/controller_protocol.h
 * @brief Controller family and model reporting for Sunshine streams.
 */
#pragma once

// standard includes
#include <cstddef>
#include <cstdint>

// lib includes
#include <SDL3/SDL.h>

namespace input {
  inline constexpr std::uint32_t HOST_FEATURE_CONTROLLER_MODEL = 0x04;  ///< Sunshine RTSP feature flag for an arrival model nibble.

  /**
   * @brief Legacy controller family values used by moonlight-common-c.
   */
  enum class ControllerFamily : std::uint8_t {
    unknown = 0,  ///< No legacy family.
    xbox = 1,  ///< Xbox and compatible gamepads.
    playstation = 2,  ///< PlayStation and compatible gamepads.
    nintendo = 3,  ///< Nintendo Switch gamepads.
    steam = 4,  ///< Steam Controller family.
  };

  /**
   * @brief Optional controller models understood by Sunshine's profile selector.
   */
  enum class ControllerModel : std::uint8_t {
    unspecified = 0,  ///< Use the legacy family or capabilities.
    xbox_360 = 1,  ///< Xbox 360-compatible gamepad.
    xbox_one = 2,  ///< Xbox One-compatible gamepad.
    xbox_series = 3,  ///< Xbox Series-compatible gamepad.
    dualshock4 = 4,  ///< DualShock 4-compatible gamepad.
    dualsense = 5,  ///< DualSense-compatible gamepad.
    switch_pro = 6,  ///< Nintendo Switch Pro-compatible gamepad.
  };

  /**
   * @brief Convert an SDL gamepad type to the original streaming protocol family.
   * @param type SDL-detected gamepad type.
   * @return Family retained alongside the model for older or limited hosts.
   */
  constexpr ControllerFamily controller_family(SDL_GamepadType type) {
    switch (type) {
      case SDL_GAMEPAD_TYPE_XBOX360:
      case SDL_GAMEPAD_TYPE_XBOXONE:
        return ControllerFamily::xbox;
      case SDL_GAMEPAD_TYPE_PS3:
      case SDL_GAMEPAD_TYPE_PS4:
      case SDL_GAMEPAD_TYPE_PS5:
        return ControllerFamily::playstation;
      case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
      case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
      case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
      case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return ControllerFamily::nintendo;
      case SDL_GAMEPAD_TYPE_STEAM:
        return ControllerFamily::steam;
      default:
        return ControllerFamily::unknown;
    }
  }

  /**
   * @brief Classify a controller into a supported model without distinguishing transports.
   * @param type Known hardware or SDL-mapped gamepad type.
   * @param vendor USB or Bluetooth vendor ID reported by SDL.
   * @param product USB or Bluetooth product ID reported by SDL.
   * @param switch2Pro Whether the device is the newer Nintendo Pro model.
   * @return A supported model, or unspecified when the family is the best match.
   */
  constexpr ControllerModel controller_model(SDL_GamepadType type, std::uint16_t vendor, std::uint16_t product, bool switch2Pro) {
    switch (type) {
      case SDL_GAMEPAD_TYPE_XBOX360:
        return ControllerModel::xbox_360;
      case SDL_GAMEPAD_TYPE_XBOXONE:
        // SDL groups Xbox One and Series together. Only use Series when the
        // hardware ID distinguishes it, so Xbox One-compatible pads still match.
        return vendor == 0x045E && (product == 0x0B12 || product == 0x0B13) ? ControllerModel::xbox_series : ControllerModel::xbox_one;
      case SDL_GAMEPAD_TYPE_PS4:
        return ControllerModel::dualshock4;
      case SDL_GAMEPAD_TYPE_PS5:
        return ControllerModel::dualsense;
      case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        return switch2Pro ? ControllerModel::unspecified : ControllerModel::switch_pro;
      default:
        return ControllerModel::unspecified;
    }
  }

  /**
   * @brief Encode the legacy family and optional negotiated model in an arrival type byte.
   * @param hostFeatures Feature flags advertised by the streaming host.
   * @param realType Physical gamepad type reported by SDL.
   * @param mappedType Gamepad type supplied by the SDL mapping when available.
   * @param vendor USB or Bluetooth vendor ID reported by SDL.
   * @param product USB or Bluetooth product ID reported by SDL.
   * @param switch2Pro Whether the Nintendo device lacks a matching first-generation profile.
   * @return Legacy family in the low nibble and the model in the high nibble on supporting hosts.
   */
  constexpr std::uint8_t controller_arrival_type(
    std::uint32_t hostFeatures,
    SDL_GamepadType realType,
    SDL_GamepadType mappedType,
    std::uint16_t vendor,
    std::uint16_t product,
    bool switch2Pro
  ) {
    const auto realFamily = controller_family(realType);
    if ((hostFeatures & HOST_FEATURE_CONTROLLER_MODEL) == 0) {
      return static_cast<std::uint8_t>(realFamily);
    }

    const auto type = realFamily == ControllerFamily::unknown ? mappedType : realType;
    const auto family = static_cast<std::byte>(controller_family(type));
    const auto model = static_cast<std::byte>(controller_model(type, vendor, product, switch2Pro));
    return std::to_integer<std::uint8_t>(family | (model << 4));
  }
}  // namespace input
