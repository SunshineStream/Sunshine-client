/**
 * @file src/platform/xbox_controllers.cpp
 * @brief Connects XBDK's wireless controller services to SDL and the settings UI.
 */
#include "src/platform/xbox_controllers.h"

// standard includes
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <utility>

// lib includes
#include <btgamepad.h>
#include <curl/curl.h>
#include <driver-firmware.h>
#include <nxdk/ca-certificates-update.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_xbox.h>
extern "C" {
#include <xbox-wireless.h>
}

// local includes
#include "src/input/shell_controller.h"
#include "src/logging/logger.h"
#include "src/network/runtime_network.h"
#include "src/platform/firmware_terms.h"

namespace {
  /**
   * @brief Protect native USB access from SDL's Bluetooth worker.
   */
  struct UsbLock {
    UsbLock() {
      SDL_LockXboxUSBInput();
    }  ///< Acquire the shared XBDK USB lock.

    ~UsbLock() {
      SDL_UnlockXboxUSBInput();
    }  ///< Release USB before calling SDL joystick APIs.
  };

  /**
   * @brief SDL representation of a slot on the Xbox Wireless adapter.
   */
  struct WirelessSlot {
    SDL_JoystickID id = 0;  ///< Owned SDL virtual device.
    SDL_Joystick *handle = nullptr;  ///< Reference used to publish reports.
    unsigned connectionId = 0;  ///< XBDK association currently represented by this SDL device.
    unsigned reports = 0;  ///< Most recently published SDK report counter.
    std::array<Uint8, 4> motors {};  ///< Last requested body and trigger intensities.
    bool hasShare = false;  ///< True when the SDL mapping exposes Share.
  };

  /**
   * @brief Own the adapter slots and SDL attachment status for the title lifetime.
   */
  struct WirelessGamepads {
    std::array<WirelessSlot, XBOX_WIRELESS_SLOTS> slots;  ///< Stable storage for SDL callbacks.
    bool sdlUnavailable = false;  ///< An association could not be exposed as an SDL gamepad.
  };

  /**
   * @brief Access the original Xbox title's wireless gamepad bridge.
   * @return Adapter slots and their attachment status.
   */
  WirelessGamepads &wireless_gamepads() {
    static WirelessGamepads gamepads;
    return gamepads;
  }

  constexpr std::array wirelessButtons {
    XBOX_WIRELESS_A,
    XBOX_WIRELESS_B,
    XBOX_WIRELESS_X,
    XBOX_WIRELESS_Y,
    XBOX_WIRELESS_VIEW,
    static_cast<XboxWirelessButtons>(0),
    XBOX_WIRELESS_MENU,
    XBOX_WIRELESS_LS,
    XBOX_WIRELESS_RS,
    XBOX_WIRELESS_LB,
    XBOX_WIRELESS_RB,
    XBOX_WIRELESS_UP,
    XBOX_WIRELESS_DOWN,
    XBOX_WIRELESS_LEFT,
    XBOX_WIRELESS_RIGHT
  };  ///< XBDK button bits in SDL's positional button order, ending just before Share.
  static_assert(wirelessButtons.size() == SDL_GAMEPAD_BUTTON_MISC1);

  /**
   * @brief Convert one SDL motor intensity to an XBDK percentage.
   * @param value SDL intensity from zero to 65535.
   * @return Rounded motor intensity from zero to 100.
   */
  Uint8 motor_percent(Uint16 value) {
    return (static_cast<unsigned>(value) * 100 + 32767) / 65535;
  }

  /**
   * @brief Forward rumble to the current authenticated association while preserving its other motors.
   * @param userdata Address of the adapter slot.
   * @param left Left motor intensity.
   * @param right Right motor intensity.
   * @tparam Trigger Whether SDL requested trigger rather than body rumble.
   * @return True when XBDK accepted the output report.
   */
  template<bool Trigger>
  bool SDLCALL rumble(void *userdata, Uint16 left, Uint16 right) {
    auto &slot = *static_cast<WirelessSlot *>(userdata);
    const auto index = &slot - wireless_gamepads().slots.data();
    // SDL invokes these callbacks under its joystick lock, before the USB lock
    // in the same order used by the Xbox SDL backend.
    const UsbLock lock;
    XboxWirelessGamepad current {};
    if (slot.connectionId == 0 || !xbox_wireless_read(index, &current) || !current.authenticated || current.connection_id != slot.connectionId) {
      return false;
    }
    auto &intensities = slot.motors;
    intensities[Trigger ? 2 : 0] = motor_percent(left);
    intensities[Trigger ? 3 : 1] = motor_percent(right);
    return xbox_wireless_rumble(index, intensities[0], intensities[1], intensities[2], intensities[3]);
  }

  /**
   * @brief Close and detach a virtual gamepad when its adapter slot disappears.
   * @param slot Owned SDL handles.
   */
  void retire(WirelessSlot &slot) {
    if (slot.id != 0) {
      SDL_DetachVirtualJoystick(slot.id);
      if (slot.handle != nullptr) {
        SDL_CloseJoystick(slot.handle);
      }
    }
    slot = {};
  }

  /**
   * @brief Create a mapped SDL gamepad with the physical controller's identity and available controls.
   * @param slot Stable adapter slot.
   * @param pad First complete report used to determine capabilities.
   */
  void attach(WirelessSlot &slot, const XboxWirelessGamepad &pad) {
    SDL_VirtualJoystickDesc desc {};
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = pad.vendor;
    desc.product_id = pad.product;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = wirelessButtons.size() + (pad.has_share ? 1 : 0);
    // The bridge publishes raw indices in SDL's contiguous gamepad button and axis order.
    desc.button_mask = (1U << desc.nbuttons) - 1;
    desc.axis_mask = (1U << desc.naxes) - 1;
    slot.hasShare = pad.has_share;
    // Distinct names give each Share layout its own CRC in SDL's virtual GUID.
    desc.name = pad.has_share ? input::XBOX_WIRELESS_ADAPTER_SHARE_GAMEPAD_NAME : input::XBOX_WIRELESS_ADAPTER_GAMEPAD_NAME;
    desc.userdata = &slot;
    desc.Rumble = rumble<false>;
    desc.RumbleTriggers = rumble<true>;
    slot.id = SDL_AttachVirtualJoystick(&desc);
    if (slot.id != 0) {
      // SDL's automatic mappings can ignore the name CRC and reuse the wrong
      // layout for the same VID/PID. Set a mapping for this exact GUID instead.
      std::string mapping = "*,*,type:xboxone,";
      for (unsigned index = 0; index < desc.nbuttons; ++index) {
        mapping += SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(index));
        mapping += ":b" + std::to_string(index) + ",";
      }
      for (unsigned index = 0; index < desc.naxes; ++index) {
        mapping += SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(index));
        mapping += ":a" + std::to_string(index) + ",";
      }
      if (SDL_SetGamepadMapping(slot.id, mapping.c_str())) {
        slot.handle = SDL_OpenJoystick(slot.id);
      }
    }
    if (slot.handle == nullptr) {
      logging::warn("input", std::string("Could not expose Xbox Wireless through SDL: ") + SDL_GetError());
      retire(slot);
      wireless_gamepads().sdlUnavailable = true;
    }
    // An unavailable SDL backend is retried only for the next association.
    slot.connectionId = pad.connection_id;
  }

  /**
   * @brief Publish an XBDK input report using SDL's axis directions and trigger range.
   * @param slot Virtual joystick owned for this controller.
   * @param pad Controller report copied under the shared USB lock.
   */
  void publish(WirelessSlot &slot, const XboxWirelessGamepad &pad) {
    const auto invert = [](Sint16 axis) {
      return static_cast<Sint16>(std::min(-static_cast<int>(axis), 32767));
    };
    const auto trigger = [](Uint16 axis) {
      return static_cast<Sint16>(static_cast<int>(std::min<unsigned>(axis, 1023) * 65535U / 1023U) - 32768);
    };
    const std::array axes {pad.left_x, invert(pad.left_y), pad.right_x, invert(pad.right_y), trigger(pad.trigger_left), trigger(pad.trigger_right)};
    for (unsigned index = 0; index < axes.size(); ++index) {
      SDL_SetJoystickVirtualAxis(slot.handle, index, axes[index]);
    }
    for (unsigned index = 0; index < wirelessButtons.size(); ++index) {
      const bool down = index == SDL_GAMEPAD_BUTTON_GUIDE ? pad.guide : (pad.buttons & wirelessButtons[index]) != 0;
      SDL_SetJoystickVirtualButton(slot.handle, index, down);
    }
    if (slot.hasShare) {
      SDL_SetJoystickVirtualButton(slot.handle, SDL_GAMEPAD_BUTTON_MISC1, pad.share);
    }
    slot.reports = pad.reports;
  }

  /**
   * @brief One cancellable XBDK firmware task.
   */
  struct FirmwareJob {
    SDL_Thread *thread = nullptr;  ///< Worker joined before shutdown and before starting another job.
    DriverFirmwareTarget target = XBDK_FIRMWARE_RTL8761BU;  ///< Pinned package requested by the user.
    std::atomic<bool> checking {true};  ///< XBDK is checking cached files before starting the approved download.
    std::atomic<bool> cancel {false};  ///< Cancellation observed from XBDK callbacks.
    std::atomic<DriverFirmwareStage> stage {XBDK_FIRMWARE_CONNECTING};  ///< Latest SDK progress stage.
    std::atomic<unsigned> percent {0};  ///< Download progress across all files.
    std::atomic<int> result {-1};  ///< SDK result, or minus one while running.
  };

  FirmwareJob firmware;  ///< Only one installer may write the shared XBDK driver cache at a time.

  /** @brief Own one terms dialog and the asynchronous HTTPS request supplying its pages. */
  struct FirmwareTerms {
    std::optional<DriverFirmwareTarget> target;  ///< Package whose terms are currently open.
    SDL_Thread *thread = nullptr;  ///< Loader joined before reusing any request fields.
    DriverFirmwareTarget downloadTarget = XBDK_FIRMWARE_RTL8761BU;  ///< Package selected when the loader started.
    std::atomic<bool> cancel {false};  ///< Stops the document fetch when the user leaves the dialog.
    std::atomic<bool> finished {false};  ///< The loader can now be joined without blocking.
    std::vector<std::string> downloaded;  ///< Worker output read only after joining.
    std::shared_ptr<const std::vector<std::string>> document;  ///< Complete document for the current dialog.
    bool attempted = false;  ///< The current dialog has requested its document.
    bool allowInstall = false;  ///< The pinned firmware is missing or outdated.
    bool agreed = false;  ///< This dialog's terms are explicitly accepted.
    bool httpsReady = false;  ///< Title-thread state tracking trust and libcurl initialization.
  };

  FirmwareTerms firmwareTerms;  ///< One firmware terms viewer can be active at a time.

  /**
   * @brief Publish XBDK installer progress and allow it to stop at the next checkpoint.
   * @param job Current firmware job.
   * @param stage Current installer stage.
   * @param received Bytes received across all files.
   * @param total Expected total, or zero if unavailable.
   * @return True while the job should continue.
   */
  bool report_progress(FirmwareJob &job, DriverFirmwareStage stage, size_t received, size_t total) {
    job.percent.store(total == 0 ? 0 : std::min<std::uint64_t>(100, static_cast<std::uint64_t>(received) * 100 / total));
    job.stage.store(stage);
    return !job.cancel.load();
  }

  /**
   * @brief Run the blocking firmware API away from the shell and USB input thread.
   * @param context Current firmware job.
   * @return SDL thread exit code.
   */
  int SDLCALL install_firmware(void *context) {
    auto &job = *static_cast<FirmwareJob *>(context);
    // Adapt the SDK's userdata only where the typed firmware job crosses the callback boundary.
    const DriverFirmwareCallbacks callbacks {
      [](const DriverFirmwareRelease *, bool, auto *userdata) {
        auto &task = *static_cast<FirmwareJob *>(userdata);
        // The dialog verifies consent before starting this worker.
        task.checking.store(false);
        return !task.cancel.load();
      },
      [](DriverFirmwareStage stage, size_t received, size_t total, auto *userdata) {
        return report_progress(*static_cast<FirmwareJob *>(userdata), stage, received, total);
      },
      &job,
    };
    job.result.store(driver_firmware_prepare(job.target, &callbacks));
    return 0;
  }

  /**
   * @brief Name the adapter in approval, progress, and result messages.
   * @param target Requested XBDK firmware package.
   * @return Adapter name.
   */
  const char *adapter_name(DriverFirmwareTarget target) {
    return target == XBDK_FIRMWARE_RTL8761BU ? "Realtek Bluetooth adapter" : "Xbox Wireless Adapter";
  }

  /**
   * @brief Start an installer after mounting shared storage on the title thread.
   * @param state Receives startup errors and progress.
   * @param target Firmware package to prepare.
   */
  void start_firmware(app::ClientState &state, DriverFirmwareTarget target) {
    if (firmware.thread != nullptr) {
      return;
    }
    if (!driver_firmware_is_current(target) && !network::runtime_network_ready()) {
      app::show_notification(state, app::NotificationKind::error, "Driver download unavailable", "Connect the Xbox to the network and restart Sunshine to initialize networking.");
      return;
    }
    firmware.target = target;
    firmware.cancel.store(false);
    firmware.checking.store(true);
    firmware.stage.store(XBDK_FIRMWARE_CONNECTING);
    firmware.percent.store(0);
    firmware.result.store(-1);
    firmware.thread = SDL_CreateThread(install_firmware, "driver-firmware", &firmware);
    if (firmware.thread == nullptr) {
      app::show_notification(state, app::NotificationKind::error, "Driver installation failed", "Could not start the XBDK installer.");
    }
  }

  /**
   * @brief Show the known XBDK driver releases and the state of their files on E:.
   * @param state Receives the Drivers menu.
   * @return True when the visible content changed.
   */
  bool show_drivers(app::ClientState &state) {
    app::ControllerDialog dialog {"Drivers", {"XBDK firmware packages stored on E:."}, {}, "xbox-close"};
    for (const auto target : {XBDK_FIRMWARE_RTL8761BU, XBDK_FIRMWARE_XBOX_WIRELESS}) {
      const auto *release = driver_firmware_release(target);
      const bool installed = driver_firmware_is_current(target);
      dialog.actions.push_back({target == XBDK_FIRMWARE_RTL8761BU ? "driver-realtek" : "driver-microsoft", std::string(adapter_name(target)) + " (" + release->version + ")", {}, true, "icons\\usb.svg", installed ? "icons\\circle-check.svg" : "icons\\circle-x.svg"});
    }
    return app::show_controller_dialog(state, std::move(dialog));
  }

  /**
   * @brief Show the pinned release, filesystem verification and current adapter state.
   * @param state Receives the selected driver's details.
   * @param target XBDK firmware target.
   */
  void show_driver(app::ClientState &state, DriverFirmwareTarget target) {
    const bool installed = driver_firmware_is_current(target);
    const auto *release = driver_firmware_release(target);
    app::ControllerDialog dialog {std::string(adapter_name(target)) + " driver", {std::string("Pinned version: ") + release->version, release->filename, installed ? "The pinned driver is installed on E:." : "The pinned driver is missing or needs an update."}, {}, "xbox-drivers"};
    {
      const UsbLock lock;
      if (target == XBDK_FIRMWARE_RTL8761BU) {
        if (xbox_bt_gamepads_uses_rtl8761bu()) {
          dialog.lines.emplace_back(xbox_bt_gamepads_rtl8761bu_firmware_active() ? "Realtek firmware is active." : "Reconnect the adapter after installation to load the firmware.");
        } else {
          dialog.lines.emplace_back("No supported Realtek adapter detected.");
        }
      } else {
        dialog.lines.emplace_back(xbox_wireless_message());
      }
    }
    dialog.actions.push_back({target == XBDK_FIRMWARE_RTL8761BU ? "firmware-realtek" : "firmware-microsoft", "Review firmware terms", {}, true});
    app::show_controller_dialog(state, std::move(dialog));
  }

  /**
   * @brief Fetch the selected package's publisher terms without blocking the shell.
   * @param context Firmware terms request and result.
   * @return SDL thread exit code.
   */
  int SDLCALL download_firmware_terms(void *context) {
    auto &terms = *static_cast<FirmwareTerms *>(context);
    const auto *release = driver_firmware_release(terms.downloadTarget);
    std::string error;
    const auto body = input::fetch_firmware_terms(release->terms_url, terms.cancel, error);
    terms.downloaded = input::firmware_terms_paragraphs(body, terms.downloadTarget == XBDK_FIRMWARE_XBOX_WIRELESS);
    if (terms.downloaded.empty() && !terms.cancel.load()) {
      logging::warn("drivers", error.empty() ? "The publisher's firmware terms could not be read." : error);
    }
    terms.finished.store(true);
    return 0;
  }

  /** @brief Clear the dialog's consent and cancel an outstanding fetch if present. */
  void leave_firmware_terms() {
    firmwareTerms.cancel.store(true);
    firmwareTerms.target.reset();
    firmwareTerms.attempted = false;
    firmwareTerms.agreed = false;
    firmwareTerms.document.reset();
  }

  /**
   * @brief Display the publisher's terms with the current installation consent.
   * @param state Receives the firmware terms dialog.
   * @return True when visible content changed.
   */
  bool show_firmware_terms(app::ClientState &state) {
    const auto &terms = firmwareTerms;
    app::ControllerDialog dialog {*terms.target == XBDK_FIRMWARE_RTL8761BU ? "Realtek firmware terms" : "Microsoft firmware terms", {}, {}, "firmware-terms-back"};
    if (!terms.httpsReady) {
      dialog.lines.emplace_back("Could not initialize verified HTTPS. Check available space on E: and restart Sunshine.");
    } else if (!terms.attempted || terms.thread != nullptr) {
      dialog.lines.emplace_back("Loading the publisher's firmware terms...");
    } else if (!terms.document) {
      dialog.lines.emplace_back("Could not load the firmware terms. Check the network connection and Xbox clock.");
      dialog.actions.push_back({"firmware-terms-retry", "Retry", {}, true});
    } else {
      dialog.document = terms.document;
      if (terms.allowInstall) {
        dialog.actions.push_back({"firmware-terms-agree", "I agree to these terms", {}, true, {}, {}, terms.agreed});
        dialog.actions.push_back({"firmware-install", "Download and install driver", {}, terms.agreed});
      }
    }
    return app::show_controller_dialog(state, std::move(dialog));
  }

  /**
   * @brief Start or finish loading terms for the open dialog, ignoring requests canceled on Back.
   * @param state Controller dialog to update.
   * @return True when visible content changed.
   */
  bool refresh_firmware_terms(app::ClientState &state) {
    auto &terms = firmwareTerms;
    if (terms.target && (state.modal.id != app::ModalId::controller || state.controllerDialog.backAction != "firmware-terms-back")) {
      leave_firmware_terms();
    }
    if (terms.thread != nullptr && terms.finished.load()) {
      SDL_WaitThread(std::exchange(terms.thread, nullptr), nullptr);
      if (!terms.cancel.load() && !terms.downloaded.empty()) {
        terms.document = std::make_shared<const std::vector<std::string>>(std::move(terms.downloaded));
      }
      terms.downloaded.clear();
    }
    if (!terms.target) {
      return false;
    }
    if (!terms.attempted && terms.thread == nullptr) {
      terms.attempted = true;
      if (terms.httpsReady && network::runtime_network_ready()) {
        terms.downloadTarget = *terms.target;
        terms.cancel.store(false);
        terms.finished.store(false);
        terms.thread = SDL_CreateThread(download_firmware_terms, "firmware-terms", &terms);
      }
    }
    return show_firmware_terms(state);
  }

  /**
   * @brief Handle retry, consent and installation from the active terms dialog.
   * @param state Controller dialog being operated.
   * @param action Selected document action.
   * @return True when the action belongs to the terms dialog.
   */
  bool activate_firmware_terms(app::ClientState &state, std::string_view action) {
    auto &terms = firmwareTerms;
    if (!terms.target || state.modal.id != app::ModalId::controller || state.controllerDialog.backAction != "firmware-terms-back") {
      return false;
    }
    const auto target = *terms.target;
    if (action == "firmware-terms-back") {
      leave_firmware_terms();
      show_driver(state, target);
    } else if (action == "firmware-terms-retry" && terms.thread == nullptr && !terms.document) {
      terms.attempted = false;
      refresh_firmware_terms(state);
    } else if (action == "firmware-terms-agree" && terms.allowInstall && terms.document) {
      terms.agreed = !terms.agreed;
      show_firmware_terms(state);
    } else if (action == "firmware-install" && terms.allowInstall && terms.agreed && terms.document) {
      start_firmware(state, target);
      if (firmware.thread != nullptr) {
        leave_firmware_terms();
      }
    } else {
      return false;
    }
    return true;
  }

  /**
   * @brief Describe a failed installer result without exposing implementation error codes.
   * @param result Result reported by XBDK.
   * @return User-facing explanation.
   */
  const char *firmware_error(int result) {
    switch (result) {
      case XBDK_FIRMWARE_NETWORK_ERROR:
        return "Could not download the driver. Check the Xbox network connection.";
      case XBDK_FIRMWARE_TLS_ERROR:
        return "Could not verify the download server. Check the Xbox clock and network.";
      case XBDK_FIRMWARE_VERIFY_ERROR:
        return "The download did not match the pinned driver.";
      case XBDK_FIRMWARE_EXTRACT_ERROR:
        return "Could not extract firmware from the driver package.";
      case XBDK_FIRMWARE_STORAGE_ERROR:
        return "Could not save driver files. Check free space on E:.";
      case XBDK_FIRMWARE_NO_MEMORY:
        return "The Xbox ran out of memory during installation.";
      case XBDK_FIRMWARE_BUSY:
        return "Another driver installation is in progress.";
      default:
        return "XBDK could not prepare this driver.";
    }
  }

  /**
   * @brief Render installer progress and publish one notification on completion.
   * @param state Receives the controller dialog and notifications.
   * @return True when visible content changed.
   */
  bool refresh_firmware(app::ClientState &state) {
    if (firmware.thread == nullptr) {
      return false;
    }
    if (const int result = firmware.result.load(); result >= 0) {
      SDL_WaitThread(std::exchange(firmware.thread, nullptr), nullptr);
      const auto target = firmware.target;
      if (result == XBDK_FIRMWARE_OK) {
        bool retrying = false;
        if (target == XBDK_FIRMWARE_XBOX_WIRELESS) {
          const UsbLock lock;
          retrying = xbox_wireless_retry_firmware();
        }
        app::show_notification(state, app::NotificationKind::success, "Controller driver ready", retrying ? "The Xbox Wireless Adapter is restarting." : std::string("Unplug and reconnect the ") + adapter_name(target) + ".", 8000);
      } else if (result == XBDK_FIRMWARE_DECLINED || result == XBDK_FIRMWARE_CANCELLED) {
        app::show_notification(state, app::NotificationKind::information, "Driver installation canceled", adapter_name(target), 4000);
      } else {
        app::show_notification(state, app::NotificationKind::error, "Driver installation failed", firmware_error(result));
      }
      return show_drivers(state);
    }
    const std::string title = std::string(adapter_name(firmware.target)) + " driver";
    if (firmware.cancel.load()) {
      return app::show_controller_dialog(state, {title, {"Canceling installation..."}, {}, "firmware-cancel", {}, 0, "Cancel"});
    }
    constexpr std::array stageLabels {"Connecting to the download server", "Downloading driver", "Verifying download", "Extracting firmware", "Writing driver files"};
    const auto stage = firmware.stage.load();
    std::string progress = firmware.checking.load() ? "Checking cached driver files" : stageLabels[stage];
    if (stage == XBDK_FIRMWARE_DOWNLOADING) {
      progress += " (" + std::to_string(firmware.percent.load()) + "%)";
    }
    return app::show_controller_dialog(state, {title, {std::move(progress)}, {}, "firmware-cancel", {}, 0, "Cancel"});
  }

  /**
   * @brief Handle driver browsing, installation and cancellation.
   * @param state Receives the driver dialog and installer feedback.
   * @param action Selected driver workflow action.
   * @return True when this action belongs to the Drivers menu.
   */
  bool activate_driver_action(app::ClientState &state, std::string_view action) {
    if (activate_firmware_terms(state, action)) {
      refresh_firmware(state);
      return true;
    }
    if (action == "xbox-drivers") {
      show_drivers(state);
    } else if (action == "driver-realtek" || action == "driver-microsoft") {
      show_driver(state, action == "driver-realtek" ? XBDK_FIRMWARE_RTL8761BU : XBDK_FIRMWARE_XBOX_WIRELESS);
    } else if (action == "firmware-realtek" || action == "firmware-microsoft") {
      const auto target = action == "firmware-realtek" ? XBDK_FIRMWARE_RTL8761BU : XBDK_FIRMWARE_XBOX_WIRELESS;
      leave_firmware_terms();
      firmwareTerms.target = target;
      firmwareTerms.allowInstall = !driver_firmware_is_current(target);
      show_firmware_terms(state);
      refresh_firmware_terms(state);
    } else if (action == "firmware-cancel") {
      firmware.cancel.store(true);
    } else {
      return false;
    }
    return true;
  }

  /**
   * @brief Retain an explicitly requested Bluetooth connection until it resolves.
   */
  struct BluetoothConnection {
    XboxBluetoothDevice device;  ///< Requested controller and stable radio address.
    Uint64 deadline;  ///< Upper bound for waiting on the SDK result.
    bool pairing;  ///< Whether success should be reported as a new pairing.
  };

  /**
   * @brief Keep title-thread state for controller management and adapter notifications.
   */
  struct ControllerManagement {
    std::optional<BluetoothConnection> pendingBluetooth;  ///< One user-requested connection at a time.
    std::string selectedBluetooth;  ///< Address-specific ID of the Bluetooth controller being inspected.
    std::string forgetAction;  ///< Address-specific action awaiting confirmation.
    XboxBluetoothStatus previousBluetooth = XBOX_BT_NO_ADAPTER;  ///< Last Bluetooth radio state.
    XboxWirelessStatus previousWireless = XBOX_WIRELESS_DISCONNECTED;  ///< Last slim adapter state.
    bool notifiedRealtek = false;  ///< Driver prompt deduplicated for the attached radio.
    bool notifiedSdl = false;  ///< An SDL gamepad attachment failure has been surfaced.
  };

  /**
   * @brief Access the controller settings state on the title thread.
   * @return Current controller operations and notification history.
   */
  ControllerManagement &controller_management() {
    static ControllerManagement management;
    return management;
  }

  /**
   * @brief Announce new adapter errors and firmware requirements without repeating earlier messages.
   * @param state Receives adapter notifications.
   * @param bluetooth Latest Bluetooth radio state.
   * @param wireless Latest Xbox Wireless adapter state.
   * @param needsRealtekDriver Whether the Bluetooth radio needs Realtek firmware.
   */
  void notify_adapter_status(app::ClientState &state, XboxBluetoothStatus bluetooth, XboxWirelessStatus wireless, bool needsRealtekDriver) {
    auto &management = controller_management();
    if (needsRealtekDriver && !management.notifiedRealtek) {
      app::show_notification(state, app::NotificationKind::information, "Bluetooth driver available", "Install the Realtek driver in Settings > Input > Drivers, then reconnect the adapter.", 8000);
      management.notifiedRealtek = true;
    } else if (bluetooth == XBOX_BT_NO_ADAPTER) {
      management.notifiedRealtek = false;
    }
    if (management.previousBluetooth != bluetooth && bluetooth == XBOX_BT_FAILED && !needsRealtekDriver) {
      app::show_notification(state, app::NotificationKind::error, "Bluetooth adapter error", xbox_bt_gamepads_error());
    }
    if (management.previousWireless != wireless && wireless == XBOX_WIRELESS_FIRMWARE_REQUIRED) {
      app::show_notification(state, app::NotificationKind::information, "Xbox Wireless driver required", "Install the Microsoft driver in Settings > Input > Drivers.", 8000);
    }
    if (management.previousWireless != wireless && wireless == XBOX_WIRELESS_FAILED) {
      app::show_notification(state, app::NotificationKind::error, "Xbox Wireless Adapter error", xbox_wireless_message());
    }
    management.previousBluetooth = bluetooth;
    management.previousWireless = wireless;
    if (wireless_gamepads().sdlUnavailable && !management.notifiedSdl) {
      app::show_notification(state, app::NotificationKind::error, "Xbox Wireless controller unavailable", "This XBDK SDL build could not create a gamepad for the adapter.");
      management.notifiedSdl = true;
    }
  }

  /**
   * @brief Create a stable menu key independent of discovery ordering or controller name.
   * @param operation Action on the peer.
   * @param device Bluetooth peer.
   * @return Action identity containing the peer address.
   */
  std::string device_action(std::string_view operation, const XboxBluetoothDevice &device) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string id(operation);
    for (auto byte : device.address) {
      id += hex[byte >> 4];
      id += hex[byte & 15];
    }
    return id;
  }

  /**
   * @brief Name a Bluetooth peer, retaining a short suffix for unnamed devices.
   * @param device Bluetooth peer obtained from XBDK.
   * @return Display name.
   */
  std::string device_name(const XboxBluetoothDevice &device) {
    return device.name[0] != '\0' ? device.name : "Bluetooth device " + device_action({}, device).substr(8);
  }

  /**
   * @brief Distinguish Bluetooth controllers that advertise the same name.
   * @param device Bluetooth peer obtained from XBDK.
   * @return Display name with the final two address bytes.
   */
  std::string device_label(const XboxBluetoothDevice &device) {
    return device.name[0] != '\0' ? device_name(device) + " (" + device_action({}, device).substr(8) + ")" : device_name(device);
  }

  /**
   * @brief List connected controllers outside the XBDK Bluetooth radio.
   * @return Device action rows. Call outside the USB lock to respect SDL's joystick lock order.
   */
  std::vector<ui::MenuItem> connected_device_rows() {
    int count = 0;
    const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), &SDL_free);
    std::vector<ui::MenuItem> rows;
    for (int index = 0; ids && index < count; ++index) {
      const auto id = ids.get()[index];
      const auto *path = SDL_GetGamepadPathForID(id);
      // Saved and connected Bluetooth devices are grouped by address through XBDK below.
      if (path != nullptr && std::string_view(path).substr(0, 8) == "xbox-bt:") {
        continue;
      }
      const auto *name = SDL_GetGamepadNameForID(id);
      const bool wireless = name != nullptr && input::is_xbox_wireless_adapter_gamepad(name);
      rows.push_back({"gamepad:" + std::to_string(id), name != nullptr ? name : "Gamepad", {}, true, wireless ? "icons\\radio.svg" : "icons\\usb.svg", "icons\\circle-check.svg"});
    }
    return rows;
  }

  /**
   * @brief Find the SDL instance for a single Bluetooth connection after releasing the USB lock.
   * @param connection XBDK connection ID from an active radio link.
   * @return SDL instance ID, or zero before SDL has mapped the link.
   */
  SDL_JoystickID bluetooth_gamepad_id(unsigned connection) {
    int count = 0;
    const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), &SDL_free);
    const auto expectedPath = "xbox-bt:" + std::to_string(connection);
    for (int index = 0; ids && index < count; ++index) {
      const auto id = ids.get()[index];
      if (const auto *path = SDL_GetGamepadPathForID(id); path != nullptr && expectedPath == path) {
        return id;
      }
    }
    return 0;
  }

  /**
   * @brief An XBDK Bluetooth device and whether its key is saved.
   */
  struct BluetoothEntry {
    XboxBluetoothDevice device;  ///< Identity used for actions and reconnects.
    bool bonded;  ///< The radio can reconnect to this address.
  };

  /**
   * @brief Combine saved keys and active links by address while holding the USB lock.
   * @return One entry per Bluetooth controller.
   */
  std::vector<BluetoothEntry> bluetooth_devices() {
    std::vector<BluetoothEntry> devices;
    for (unsigned index = 0; index < xbox_bt_gamepads_bonds(); ++index) {
      if (XboxBluetoothDevice device {}; xbox_bt_gamepads_bond(index, &device)) {
        devices.push_back({device, true});
      }
    }
    for (unsigned index = 0; index < XBOX_BT_GAMEPAD_SLOTS; ++index) {
      if (XboxBluetoothGamepad pad {}; xbox_bt_gamepads_read(index, &pad)) {
        const auto sameAddress = [&pad](const auto &entry) {
          return std::equal(std::begin(entry.device.address), std::end(entry.device.address), std::begin(pad.address));
        };
        if (std::none_of(devices.begin(), devices.end(), sameAddress)) {
          XboxBluetoothDevice device {};
          std::copy(std::begin(pad.address), std::end(pad.address), std::begin(device.address));
          std::copy(std::begin(pad.name), std::end(pad.name), std::begin(device.name));
          devices.push_back({device, false});
        }
      }
    }
    return devices;
  }

  /**
   * @brief Show attached and saved controls in the Xbox Devices menu under the USB lock.
   * @param state Receives the list with stable device IDs.
   * @param rows Connected controllers managed by SDL outside the Bluetooth radio.
   * @return True when the dialog changed.
   */
  bool show_devices(app::ClientState &state, std::vector<ui::MenuItem> rows) {
    for (const auto &entry : bluetooth_devices()) {
      const auto &device = entry.device;
      const auto connection = xbox_bt_gamepads_connection_state(device.address);
      const char *pendingIcon = connection == XBOX_BT_CONNECTION_OFFLINE ? "icons\\circle-x.svg" : "icons\\loader-circle.svg";
      const char *statusIcon = connection == XBOX_BT_CONNECTION_CONNECTED ? "icons\\circle-check.svg" : pendingIcon;
      rows.push_back({device_action("bluetooth-device:", device), device_label(device), {}, true, "icons\\bluetooth.svg", statusIcon});
    }
    app::ControllerDialog dialog {"Devices", {}, {}, "xbox-close-devices"};
    if (rows.empty()) {
      dialog.lines.emplace_back("No controllers connected or saved.");
    }
    if (xbox_bt_gamepads_status() != XBOX_BT_NO_ADAPTER) {
      rows.push_back({"bluetooth-discovery", "Pair a Bluetooth controller", {}, true, "icons\\bluetooth.svg"});
      rows.push_back({"bluetooth-adapter", "Bluetooth adapter", {}, true, "icons\\bluetooth.svg"});
    } else {
      dialog.lines.emplace_back("Connect a Bluetooth adapter to pair a controller.");
    }
    if (xbox_wireless_status() != XBOX_WIRELESS_DISCONNECTED) {
      rows.push_back({"wireless-status", "Xbox Wireless Adapter", {}, true, "icons\\radio.svg"});
    }
    dialog.actions = std::move(rows);
    return app::show_controller_dialog(state, std::move(dialog));
  }

  /**
   * @brief Display one Bluetooth controller's live connection state and management actions.
   * @param state Receives details while holding the USB lock.
   * @param entry The selected saved or connected device.
   * @return True when the dialog changed.
   */
  bool show_bluetooth_device(app::ClientState &state, const BluetoothEntry &entry) {
    const auto &device = entry.device;
    const auto connection = xbox_bt_gamepads_connection_state(device.address);
    const char *pendingStatus = connection == XBOX_BT_CONNECTION_OFFLINE ? "Bluetooth disconnected" : "Connecting over Bluetooth...";
    const char *status = connection == XBOX_BT_CONNECTION_CONNECTED ? "Bluetooth connected" : pendingStatus;
    app::ControllerDialog dialog {device_label(device), {status}, {}, "bluetooth-device-back", {}, 3};
    if (connection == XBOX_BT_CONNECTION_CONNECTED) {
      dialog.actions.push_back({device_action("bluetooth-controls:", device), "View button layout", {}, true, "icons\\gamepad-2.svg"});
    }
    if (entry.bonded) {
      dialog.lines.emplace_back(xbox_bt_gamepads_bonds_persistent() ? "Pairing saved on E:." : "XBDK could not save this pairing to E:.");
      const bool busy = controller_management().pendingBluetooth.has_value();
      if (connection == XBOX_BT_CONNECTION_OFFLINE && xbox_bt_gamepads_status() == XBOX_BT_READY && !busy) {
        dialog.actions.push_back({device_action("bluetooth-reconnect:", device), "Reconnect", {}, true});
      }
      if (!busy) {
        dialog.actions.push_back({device_action("bluetooth-forget:", device), "Forget device", {}, true});
      }
    }
    return app::show_controller_dialog(state, std::move(dialog));
  }

  /**
   * @brief Render nearby candidates, scan state and the escape route from Bluetooth discovery.
   * @param state Receives the pairing dialog while holding the USB lock.
   * @return True when the dialog changed.
   */
  bool show_pairing(app::ClientState &state) {
    const auto bluetooth = xbox_bt_gamepads_status();
    const auto &pending = controller_management().pendingBluetooth;
    app::ControllerDialog dialog {"Pair a Bluetooth controller", {}, {}, "bluetooth-discovery-back"};
    if (pending && pending->pairing) {
      dialog.lines.push_back("Pairing " + device_name(pending->device) + "...");
    } else if (bluetooth == XBOX_BT_DISCOVERING) {
      for (unsigned index = 0; index < xbox_bt_gamepads_candidates(); ++index) {
        if (XboxBluetoothDevice device {}; xbox_bt_gamepads_candidate(index, &device)) {
          dialog.actions.push_back({device_action("bluetooth-pair:", device), device_label(device), {}, true, "icons\\bluetooth.svg"});
        }
      }
      dialog.lines.emplace_back(dialog.actions.empty() ? "Searching for controllers in pairing mode." : "Choose a nearby controller to pair.");
    } else if (bluetooth == XBOX_BT_READY && !pending) {
      dialog.lines.emplace_back("Put the controller in pairing mode, then start discovery.");
      dialog.actions.push_back({"bluetooth-scan", "Start discovery", {}, true, "icons\\bluetooth.svg"});
    } else {
      const char *waiting = bluetooth == XBOX_BT_NO_ADAPTER ? "Connect a compatible Bluetooth adapter." : "Waiting for the Bluetooth adapter...";
      dialog.lines.emplace_back(bluetooth == XBOX_BT_FAILED ? xbox_bt_gamepads_error() : waiting);
    }
    return app::show_controller_dialog(state, std::move(dialog));
  }

  /**
   * @brief Open a Bluetooth device by its stable address action.
   * @param state Receives the selected device details.
   * @param action Address-specific identifier to find under the USB lock.
   * @return Whether the dialog changed, or empty when XBDK no longer knows the device.
   */
  std::optional<bool> open_bluetooth_device(app::ClientState &state, std::string_view action) {
    for (const auto &entry : bluetooth_devices()) {
      if (action == device_action("bluetooth-device:", entry.device)) {
        controller_management().selectedBluetooth = action;
        return show_bluetooth_device(state, entry);
      }
    }
    return std::nullopt;
  }

  /**
   * @brief Resolve a button-layout action through the adapter's current Bluetooth links.
   * @param action Identifies the controller by its address.
   * @return XBDK connection ID, or zero if the device disconnected before dispatch.
   */
  unsigned bluetooth_connection_for_controls(std::string_view action) {
    const UsbLock lock;
    for (unsigned index = 0; index < XBOX_BT_GAMEPAD_SLOTS; ++index) {
      if (XboxBluetoothGamepad pad {}; xbox_bt_gamepads_read(index, &pad)) {
        XboxBluetoothDevice device {};
        std::copy(std::begin(pad.address), std::end(pad.address), std::begin(device.address));
        if (action == device_action("bluetooth-controls:", device)) {
          return pad.connection_id;
        }
      }
    }
    return 0;
  }

  /**
   * @brief Show Bluetooth adapter state and optional reconnect diagnostics under the USB lock.
   * @param state Receives adapter details.
   */
  void show_bluetooth_adapter(app::ClientState &state) {
    const auto status = xbox_bt_gamepads_status();
    const bool tracing = xbox_bt_gamepads_trace_enabled();
    const char *connection = status == XBOX_BT_NO_ADAPTER ? "No adapter connected." : "Adapter connected.";
    app::show_controller_dialog(state, {"Bluetooth adapter", {status == XBOX_BT_FAILED ? xbox_bt_gamepads_error() : connection, "Reconnect logs are saved to E:\\xbdk\\bluetooth\\reconnect.log."}, {{"bluetooth-trace", tracing ? "Stop reconnect logging" : "Start reconnect logging", {}, true}}, "xbox-devices"});
  }

  /**
   * @brief Start a Bluetooth connection and track its completion under the USB lock.
   * @param state Receives connection feedback.
   * @param device Controller found in the current radio list.
   * @param pairing True when the request is for a new pairing.
   */
  void start_bluetooth_connection(app::ClientState &state, const XboxBluetoothDevice &device, bool pairing) {
    auto &pending = controller_management().pendingBluetooth;
    if (pending || !(pairing ? xbox_bt_gamepads_pair(device.address) : xbox_bt_gamepads_reconnect(device.address))) {
      app::show_notification(state, app::NotificationKind::error, "Bluetooth connection unavailable", "Check that the controller is in range and try again.");
      return;
    }
    pending = BluetoothConnection {device, SDL_GetTicks() + 45000, pairing};
    if (!pairing) {
      app::show_notification(state, app::NotificationKind::information, "Reconnecting Bluetooth controller", device_name(device), 3500);
    }
  }

  /**
   * @brief Dispatch an address-specific action after checking the radio's current device list.
   * @param state Receives confirmation and result feedback.
   * @param action Stable action ID from the reducer.
   * @return True when the action matched a current device.
   */
  bool activate_bluetooth_device(app::ClientState &state, std::string_view action) {
    auto &management = controller_management();
    const bool pairing = action.substr(0, 15) == "bluetooth-pair:";
    const auto count = pairing ? xbox_bt_gamepads_candidates() : xbox_bt_gamepads_bonds();
    for (unsigned index = 0; index < count; ++index) {
      XboxBluetoothDevice device {};
      if (!(pairing ? xbox_bt_gamepads_candidate(index, &device) : xbox_bt_gamepads_bond(index, &device))) {
        continue;
      }
      if (action == device_action("bluetooth-forget:", device)) {
        management.forgetAction = action;
        app::show_controller_dialog(state, {"Forget " + device_name(device) + "?", {"Pair the controller again before using it over Bluetooth."}, {{"bluetooth-keep", "Cancel", {}, true}, {"bluetooth-confirm-forget", "Forget controller", {}, true}}, "bluetooth-keep"});
        return true;
      }
      if (action == "bluetooth-confirm-forget" && management.forgetAction == device_action("bluetooth-forget:", device)) {
        const bool forgotten = xbox_bt_gamepads_unpair(device.address);
        app::show_notification(state, forgotten ? app::NotificationKind::success : app::NotificationKind::error, forgotten ? "Controller forgotten" : "Could not forget controller", device_name(device), forgotten ? 5000 : 0);
        return true;
      }
      if (action == device_action(pairing ? "bluetooth-pair:" : "bluetooth-reconnect:", device)) {
        start_bluetooth_connection(state, device, pairing);
        return true;
      }
    }
    return false;
  }

  /**
   * @brief Finish a pending pairing or reconnect under the USB lock when the radio reports a result.
   * @param state Receives connection notifications and modal changes.
   * @param viewingPairing Whether the pairing dialog is open.
   * @return True if successful pairing closed the dialog.
   */
  bool refresh_bluetooth_connection(app::ClientState &state, bool viewingPairing) {
    auto &pendingBluetooth = controller_management().pendingBluetooth;
    if (!pendingBluetooth) {
      return false;
    }
    const auto &pending = *pendingBluetooth;
    const auto connection = xbox_bt_gamepads_connection_state(pending.device.address);
    if (connection == XBOX_BT_CONNECTION_CONNECTED) {
      const bool saved = !pending.pairing || xbox_bt_gamepads_bonds_persistent();
      const bool closePairing = pending.pairing && saved && viewingPairing;
      if (closePairing) {
        // The shell shows notifications after the modal releases focus.
        app::close_controller_dialog(state);
      }
      const char *connectedTitle = pending.pairing ? "Bluetooth controller paired" : "Bluetooth controller connected";
      app::show_notification(state, saved ? app::NotificationKind::success : app::NotificationKind::error, saved ? connectedTitle : "Bluetooth pairing could not be saved", saved ? device_name(pending.device) : "Controller connected. XBDK could not save the bond to E:.", saved ? 5000 : 0);
      pendingBluetooth.reset();
      return closePairing;
    }
    if (connection == XBOX_BT_CONNECTION_OFFLINE || SDL_GetTicks() >= pending.deadline) {
      const char *error = xbox_bt_gamepads_error();
      app::show_notification(state, app::NotificationKind::error, "Bluetooth connection failed", error[0] != '\0' ? error : "Put the controller in pairing mode or wake it and try again.");
      pendingBluetooth.reset();
    }
    return false;
  }

  /**
   * @brief Route adapter actions while holding the XBDK USB lock.
   * @param state Receives dialogs and notifications.
   * @param action Selected adapter or Bluetooth device action.
   */
  void activate_adapter_action(app::ClientState &state, std::string_view action) {
    const UsbLock lock;
    if (action == "wireless-status") {
      app::show_controller_dialog(state, {"Xbox Wireless Adapter", {xbox_wireless_message(), "Press the pairing button on the adapter, then the pairing button on the controller."}, {}, "xbox-devices"});
      return;
    }
    if (action == "bluetooth-adapter") {
      show_bluetooth_adapter(state);
      return;
    }
    if (action == "bluetooth-trace") {
      const bool enable = !xbox_bt_gamepads_trace_enabled();
      if (xbox_bt_gamepads_set_trace(enable)) {
        app::show_notification(state, app::NotificationKind::information, enable ? "Bluetooth logging enabled" : "Bluetooth logging stopped", "Connection diagnostics are saved to E:\\xbdk\\bluetooth\\reconnect.log.", 5000);
      } else {
        app::show_notification(state, app::NotificationKind::error, "Could not change Bluetooth logging", "Check that the Xbox can write to E:.");
      }
      show_bluetooth_adapter(state);
      return;
    }
    if (action == "bluetooth-scan" || action == "bluetooth-discovery") {
      if (xbox_bt_gamepads_status() == XBOX_BT_READY && !controller_management().pendingBluetooth && !xbox_bt_gamepads_scan()) {
        app::show_notification(state, app::NotificationKind::error, "Bluetooth discovery unavailable", "Check the Bluetooth adapter and try again.");
      }
      show_pairing(state);
      return;
    }
    if (action == "bluetooth-keep") {
      controller_management().forgetAction.clear();
      if (!open_bluetooth_device(state, controller_management().selectedBluetooth).has_value()) {
        app::close_controller_dialog(state);
      }
      return;
    }
    if (action.substr(0, 17) == "bluetooth-device:" ? !open_bluetooth_device(state, action).has_value() : !activate_bluetooth_device(state, action)) {
      app::show_notification(state, app::NotificationKind::error, "Bluetooth controller unavailable", "Refresh the controller list and try again.");
    }
  }
}  // namespace

namespace input::xbox_controllers {
  void register_wireless() {
    if (!xbox_wireless_register(nullptr)) {
      logging::warn("input", "Could not register the XBDK Xbox Wireless driver");
    }
  }

  void poll_wireless() {
    const UsbLock lock;
    xbox_wireless_poll();
  }

  void update_gamepads() {
    std::array<XboxWirelessGamepad, XBOX_WIRELESS_SLOTS> reports {};
    {
      const UsbLock lock;
      for (unsigned index = 0; index < reports.size(); ++index) {
        if (!xbox_wireless_read(index, &reports[index])) {
          reports[index] = {};
        }
      }
    }
    for (unsigned index = 0; index < reports.size(); ++index) {
      const auto &pad = reports[index];
      auto &slot = wireless_gamepads().slots[index];
      if (!pad.authenticated || pad.reports == 0 || pad.connection_id == 0) {
        retire(slot);
        continue;
      }
      if (slot.connectionId != pad.connection_id || (slot.handle != nullptr && pad.has_share != slot.hasShare)) {
        retire(slot);
        attach(slot, pad);
      }
      if (slot.handle != nullptr && slot.reports != pad.reports) {
        publish(slot, pad);
      }
    }
  }

  void initialize_firmware_https() {
    const auto trust = nxInitCaCertificates();
    if (trust == NX_CA_CERTIFICATES_UNAVAILABLE) {
      logging::warn("drivers", "Could not initialize the shared XBDK CA store on E:.");
      return;
    }
    if (trust == NX_CA_CERTIFICATES_BOOTSTRAPPED || trust == NX_CA_CERTIFICATES_UPDATED) {
      logging::info("drivers", "Saved the shared XBDK CA store on E:.");
    }
    if (const auto result = curl_global_init(CURL_GLOBAL_DEFAULT); result != CURLE_OK) {
      logging::warn("drivers", std::string("Could not initialize libcurl: ") + curl_easy_strerror(result));
      return;
    }
    firmwareTerms.httpsReady = true;
  }

  bool refresh(app::ClientState &state, std::vector<ui::MenuItem> *options) {
    const bool firmwareChanged = refresh_firmware(state);
    const bool termsChanged = refresh_firmware_terms(state);
    const auto count = state.shell.notifications.size();
    const auto backAction = state.modal.id == app::ModalId::controller ? state.controllerDialog.backAction : std::string {};
    const bool viewingDevices = backAction == "xbox-close-devices";
    const bool viewingPairing = backAction == "bluetooth-discovery-back";
    auto rows = viewingDevices ? connected_device_rows() : std::vector<ui::MenuItem> {};
    const UsbLock lock;
    const auto bluetooth = xbox_bt_gamepads_status();
    const auto wireless = xbox_wireless_status();
    const bool realtek = (bluetooth == XBOX_BT_READY || bluetooth == XBOX_BT_FAILED || bluetooth == XBOX_BT_DISCOVERING) &&
                         xbox_bt_gamepads_uses_rtl8761bu() && !xbox_bt_gamepads_rtl8761bu_firmware_active();
    notify_adapter_status(state, bluetooth, wireless, realtek);
    const bool pairingClosed = refresh_bluetooth_connection(state, viewingPairing);
    if (options != nullptr) {
      options->push_back({"xbox-devices", "Devices", "View connected controllers, pair new devices and manage saved Bluetooth pairings.", true});
      options->push_back({"xbox-drivers", "Drivers", "View and install XBDK firmware for supported adapters.", true});
    }
    if ((!viewingPairing || pairingClosed) && bluetooth == XBOX_BT_DISCOVERING) {
      xbox_bt_gamepads_cancel_scan();
    }
    bool deviceChanged = false;
    if (viewingDevices) {
      deviceChanged = show_devices(state, std::move(rows));
    } else if (viewingPairing && !pairingClosed) {
      deviceChanged = show_pairing(state);
    } else if (backAction == "bluetooth-device-back") {
      if (const auto updated = open_bluetooth_device(state, controller_management().selectedBluetooth); updated.has_value()) {
        deviceChanged = *updated;
      } else {
        deviceChanged = app::show_controller_dialog(state, {state.controllerDialog.title, {"Bluetooth disconnected", "The adapter or connection is unavailable."}, {}, "xbox-devices", {}, 3});
      }
    }
    return deviceChanged || pairingClosed || firmwareChanged || termsChanged || count != state.shell.notifications.size();
  }

  void activate(app::ClientState &state, std::string_view action) {
    if (action == "xbox-close" || action == "xbox-close-devices") {
      app::close_controller_dialog(state);
      return;
    }
    if (activate_driver_action(state, action)) {
      return;
    }
    if (action == "bluetooth-controls-back") {
      const UsbLock lock;
      if (!open_bluetooth_device(state, controller_management().selectedBluetooth).has_value()) {
        app::close_controller_dialog(state);
      }
      return;
    }
    if (action.substr(0, 19) == "bluetooth-controls:") {
      const auto connection = bluetooth_connection_for_controls(action);
      const auto id = connection != 0 ? bluetooth_gamepad_id(connection) : 0;
      if (id != 0) {
        input::show_gamepad_details(state, id, true);
      } else {
        app::show_notification(state, app::NotificationKind::information, "Button layout unavailable", "This controller has not been mapped by SDL.", 4000);
      }
      return;
    }
    if (action == "xbox-devices" || action == "bluetooth-device-back" || action == "bluetooth-discovery-back" || action == "bluetooth-confirm-forget") {
      auto rows = connected_device_rows();
      const UsbLock lock;
      if (xbox_bt_gamepads_status() == XBOX_BT_DISCOVERING) {
        xbox_bt_gamepads_cancel_scan();
      }
      if (action == "bluetooth-confirm-forget") {
        if (!activate_bluetooth_device(state, action)) {
          app::show_notification(state, app::NotificationKind::error, "Bluetooth controller unavailable", "The saved pairing could not be found.");
        }
        controller_management().forgetAction.clear();
      }
      show_devices(state, std::move(rows));
      return;
    }
    activate_adapter_action(state, action);
  }

  void shutdown_services() {
    if (firmwareTerms.thread != nullptr) {
      firmwareTerms.cancel.store(true);
      SDL_WaitThread(std::exchange(firmwareTerms.thread, nullptr), nullptr);
    }
    if (firmware.thread != nullptr) {
      firmware.cancel.store(true);
      SDL_WaitThread(std::exchange(firmware.thread, nullptr), nullptr);
    }
    if (firmwareTerms.httpsReady) {
      curl_global_cleanup();
      firmwareTerms.httpsReady = false;
    }
    for (auto &slot : wireless_gamepads().slots) {
      retire(slot);
    }
    SDL_PrepareXboxBluetoothForTitleLaunch();
    const UsbLock lock;
    xbox_wireless_stop();
  }
}  // namespace input::xbox_controllers
