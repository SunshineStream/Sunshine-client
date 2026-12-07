/**
 * @file src/platform/xbox_controllers.cpp
 * @brief Connects XBDK's wireless controller services to SDL and the settings UI.
 */
#include "src/platform/xbox_controllers.h"

// standard includes
#include <algorithm>
#include <array>
#include <atomic>
#include <optional>
#include <utility>

// lib includes
#include <btgamepad.h>
#include <driver-firmware.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_xbox.h>
extern "C" {
#include <xbox-wireless.h>
}

// local includes
#include "src/input/shell_controller.h"
#include "src/logging/logger.h"
#include "src/network/runtime_network.h"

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
   * @brief Firmware approval exchanged between the title thread and the XBDK callback.
   */
  enum class Approval {
    checking,  ///< XBDK is checking cached files.
    install,  ///< New download needs consent.
    replace,  ///< Replacing the cached driver needs consent.
    approved,  ///< User explicitly approved the download.
  };

  /**
   * @brief One cancellable XBDK firmware task.
   */
  struct FirmwareJob {
    SDL_Thread *thread = nullptr;  ///< Worker joined before shutdown and before starting another job.
    DriverFirmwareTarget target = XBDK_FIRMWARE_RTL8761BU;  ///< Pinned package requested by the user.
    std::atomic<Approval> approval {Approval::checking};  ///< Consent and cache state.
    std::atomic<bool> cancel {false};  ///< Cancellation observed from XBDK callbacks.
    std::atomic<DriverFirmwareStage> stage {XBDK_FIRMWARE_CONNECTING};  ///< Latest SDK progress stage.
    std::atomic<unsigned> percent {0};  ///< Download progress across all files.
    std::atomic<int> result {-1};  ///< SDK result, or minus one while running.
  };

  FirmwareJob firmware;  ///< Only one installer may write the shared XBDK driver cache at a time.

  /**
   * @brief Ask the title thread to render consent and wait until the user responds.
   * @param job Current firmware job.
   * @param replacing Whether XBDK found obsolete cached files.
   * @return True only after explicit approval.
   */
  bool approve_firmware(FirmwareJob &job, bool replacing) {
    job.approval.store(replacing ? Approval::replace : Approval::install);
    while (!job.cancel.load()) {
      if (job.approval.load() == Approval::approved) {
        return true;
      }
      SDL_Delay(16);
    }
    return false;
  }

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
      [](const DriverFirmwareRelease *, bool replacing, auto *userdata) {
        return approve_firmware(*static_cast<FirmwareJob *>(userdata), replacing);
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
    firmware.approval.store(Approval::checking);
    firmware.stage.store(XBDK_FIRMWARE_CONNECTING);
    firmware.percent.store(0);
    firmware.result.store(-1);
    firmware.thread = SDL_CreateThread(install_firmware, "driver-firmware", &firmware);
    if (firmware.thread == nullptr) {
      app::show_notification(state, app::NotificationKind::error, "Driver installation failed", "Could not start the XBDK installer.");
    }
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
   * @brief Render approval or progress and publish one notification on completion.
   * @param state Receives the controller dialog and notifications.
   * @return True when visible content changed.
   */
  bool refresh_firmware(app::ClientState &state) {
    if (firmware.thread == nullptr) {
      return false;
    }
    if (const int result = firmware.result.load(); result >= 0) {
      SDL_WaitThread(std::exchange(firmware.thread, nullptr), nullptr);
      app::close_controller_dialog(state);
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
      return true;
    }
    const auto approval = firmware.approval.load();
    const std::string title = std::string(adapter_name(firmware.target)) + " driver";
    if (firmware.cancel.load()) {
      return app::show_controller_dialog(state, {title, {"Canceling installation…"}, {}, "firmware-cancel"});
    }
    if (approval == Approval::install || approval == Approval::replace) {
      const auto *release = driver_firmware_release(firmware.target);
      return app::show_controller_dialog(state, {title, {approval == Approval::replace ? "Replace the cached driver on E:?" : "Download and install the driver on E:?", std::string(release->filename) + " (" + release->version + ")", std::string("Terms: ") + release->terms_url}, {{"firmware-cancel", "Cancel", {}, true}, {"firmware-approve", approval == Approval::replace ? "Replace driver" : "Download driver", {}, true}}, "firmware-cancel"});
    }
    constexpr std::array stageLabels {"Connecting to the download server", "Downloading driver", "Verifying download", "Extracting firmware", "Writing driver files"};
    const auto stage = firmware.stage.load();
    std::string progress = approval == Approval::checking ? "Checking cached driver files" : stageLabels[stage];
    if (stage == XBDK_FIRMWARE_DOWNLOADING) {
      progress += " (" + std::to_string(firmware.percent.load()) + "%)";
    }
    return app::show_controller_dialog(state, {title, {std::move(progress)}, {{"firmware-cancel", "Cancel", {}, true}}, "firmware-cancel"});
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
      app::show_notification(state, app::NotificationKind::information, "Bluetooth driver available", "Install the Realtek driver in Settings > Input, then reconnect the adapter.", 8000);
      management.notifiedRealtek = true;
    } else if (bluetooth == XBOX_BT_NO_ADAPTER) {
      management.notifiedRealtek = false;
    }
    if (management.previousBluetooth != bluetooth && bluetooth == XBOX_BT_FAILED && !needsRealtekDriver) {
      app::show_notification(state, app::NotificationKind::error, "Bluetooth adapter error", xbox_bt_gamepads_error());
    }
    if (management.previousWireless != wireless && wireless == XBOX_WIRELESS_FIRMWARE_REQUIRED) {
      app::show_notification(state, app::NotificationKind::information, "Xbox Wireless driver required", "Install the Microsoft driver in Settings > Input.", 8000);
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
    return device.name[0] != '\0' ? device.name : "Bluetooth device " + device_action({}, device).substr(0, 4);
  }

  /**
   * @brief Append actions for nearby and previously paired Bluetooth controllers.
   * @param options Receives management rows.
   * @param bluetooth Current SDK radio state.
   * @param needsDriver Whether the Realtek driver is missing or inactive.
   */
  void add_bluetooth_options(std::vector<ui::MenuItem> &options, XboxBluetoothStatus bluetooth, bool needsDriver) {
    const auto &pendingBluetooth = controller_management().pendingBluetooth;
    switch (bluetooth) {
      case XBOX_BT_READY:
        options.push_back({"bluetooth-scan", "Find Bluetooth controllers", "Put a controller in pairing mode, then start discovery.", !pendingBluetooth});
        break;
      case XBOX_BT_DISCOVERING:
        options.push_back({"bluetooth-stop", "Stop Bluetooth discovery", "Nearby controllers appear below when found.", true});
        for (unsigned index = 0; index < xbox_bt_gamepads_candidates(); ++index) {
          if (XboxBluetoothDevice device {}; xbox_bt_gamepads_candidate(index, &device)) {
            options.push_back({device_action("bluetooth-pair:", device), "Pair " + device_name(device), "Pair this nearby Bluetooth Classic controller.", true});
          }
        }
        break;
      case XBOX_BT_PAIRING:
        options.push_back({"bluetooth-status", "Bluetooth pairing in progress", {}, false});
        break;
      case XBOX_BT_FAILED:
        options.push_back({"bluetooth-status", "Bluetooth adapter error", xbox_bt_gamepads_error(), false});
        break;
      case XBOX_BT_STARTING:
        options.push_back({"bluetooth-status", "Starting Bluetooth adapter", {}, false});
        break;
      case XBOX_BT_NO_ADAPTER:
        options.push_back({"bluetooth-status", "No Bluetooth adapter", {}, false});
        break;
    }
    if (needsDriver) {
      options.push_back({"firmware-realtek", "Install Realtek Bluetooth driver", "Download the pinned RTL8761BU firmware through XBDK.", true});
    }
    if (bluetooth != XBOX_BT_READY && bluetooth != XBOX_BT_DISCOVERING) {
      return;
    }
    const bool persistent = xbox_bt_gamepads_bonds_persistent();
    options.push_back({"bluetooth-trace", xbox_bt_gamepads_trace_enabled() ? "Stop Bluetooth reconnect logging" : "Log Bluetooth reconnects", "Save Bluetooth connection diagnostics to E:\\xbdk\\bluetooth\\reconnect.log.", true});
    for (unsigned index = 0; index < xbox_bt_gamepads_bonds(); ++index) {
      if (XboxBluetoothDevice device {}; xbox_bt_gamepads_bond(index, &device)) {
        const auto name = device_name(device);
        const bool connected = xbox_bt_gamepads_connection_state(device.address) == XBOX_BT_CONNECTION_CONNECTED;
        options.push_back({device_action("bluetooth-reconnect:", device), connected ? name + " (Bluetooth)" : "Reconnect " + name, persistent ? "Bond saved by XBDK." : "This bond could not be saved to E:.", !connected && !pendingBluetooth && bluetooth == XBOX_BT_READY});
        options.push_back({device_action("bluetooth-forget:", device), "Forget " + name, "Remove the saved bond and disconnect the controller.", !pendingBluetooth});
      }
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
        const bool started = !management.pendingBluetooth && (pairing ? xbox_bt_gamepads_pair(device.address) : xbox_bt_gamepads_reconnect(device.address));
        if (started) {
          management.pendingBluetooth = BluetoothConnection {device, SDL_GetTicks() + 45000, pairing};
          app::show_notification(state, app::NotificationKind::information, pairing ? "Pairing Bluetooth controller" : "Reconnecting Bluetooth controller", device_name(device), 3500);
        } else {
          app::show_notification(state, app::NotificationKind::error, "Bluetooth connection unavailable", "Check that the controller is in range and try again.");
        }
        return true;
      }
    }
    return false;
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

  bool refresh(app::ClientState &state, std::vector<ui::MenuItem> *options) {
    const bool firmwareChanged = refresh_firmware(state);
    const auto count = state.shell.notifications.size();
    const UsbLock lock;
    const auto bluetooth = xbox_bt_gamepads_status();
    const auto wireless = xbox_wireless_status();
    const bool realtek = (bluetooth == XBOX_BT_READY || bluetooth == XBOX_BT_FAILED || bluetooth == XBOX_BT_DISCOVERING) &&
                         xbox_bt_gamepads_uses_rtl8761bu() && !xbox_bt_gamepads_rtl8761bu_firmware_active();
    notify_adapter_status(state, bluetooth, wireless, realtek);
    auto &pendingBluetooth = controller_management().pendingBluetooth;
    if (pendingBluetooth) {
      const auto &pending = *pendingBluetooth;
      const auto connection = xbox_bt_gamepads_connection_state(pending.device.address);
      if (connection == XBOX_BT_CONNECTION_CONNECTED) {
        const bool saved = !pending.pairing || xbox_bt_gamepads_bonds_persistent();
        app::show_notification(state, saved ? app::NotificationKind::success : app::NotificationKind::error, pending.pairing ? "Bluetooth controller paired" : "Bluetooth controller connected", saved ? device_name(pending.device) : "Controller connected. XBDK could not save the bond to E:.", saved ? 5000 : 0);
        pendingBluetooth.reset();
      } else if (connection == XBOX_BT_CONNECTION_OFFLINE || SDL_GetTicks() >= pending.deadline) {
        const char *error = xbox_bt_gamepads_error();
        app::show_notification(state, app::NotificationKind::error, "Bluetooth connection failed", error[0] != '\0' ? error : "Put the controller in pairing mode or wake it and try again.");
        pendingBluetooth.reset();
      }
    }
    if (options != nullptr) {
      add_bluetooth_options(*options, bluetooth, realtek);
      if (wireless != XBOX_WIRELESS_DISCONNECTED) {
        options->push_back({"wireless-status", "Xbox Wireless Adapter", std::string(xbox_wireless_message()) + " To pair, press the buttons on the adapter and controller.", true});
      }
      if (wireless == XBOX_WIRELESS_FIRMWARE_REQUIRED) {
        options->push_back({"firmware-microsoft", "Install Xbox Wireless driver", "Download the pinned Microsoft driver through XBDK.", true});
      }
    } else if (bluetooth == XBOX_BT_DISCOVERING) {
      xbox_bt_gamepads_cancel_scan();
    }
    return firmwareChanged || count != state.shell.notifications.size();
  }

  void activate(app::ClientState &state, std::string_view action) {
    if (action == "firmware-realtek" || action == "firmware-microsoft") {
      start_firmware(state, action == "firmware-realtek" ? XBDK_FIRMWARE_RTL8761BU : XBDK_FIRMWARE_XBOX_WIRELESS);
      refresh_firmware(state);
      return;
    }
    if (action == "firmware-approve") {
      const auto approval = firmware.approval.load();
      if (firmware.thread != nullptr && (approval == Approval::install || approval == Approval::replace)) {
        firmware.approval.store(Approval::approved);
      }
      return;
    }
    if (action == "firmware-cancel") {
      firmware.cancel.store(true);
      return;
    }
    const UsbLock lock;
    if (action == "wireless-status") {
      app::show_controller_dialog(state, {"Xbox Wireless Adapter", {xbox_wireless_message(), "Press the pairing button on the adapter, then the pairing button on the controller."}, {}, {}});
      return;
    }
    if (action == "bluetooth-trace") {
      const bool enable = !xbox_bt_gamepads_trace_enabled();
      if (xbox_bt_gamepads_set_trace(enable)) {
        app::show_notification(state, app::NotificationKind::information, enable ? "Bluetooth logging enabled" : "Bluetooth logging stopped", "Connection diagnostics are saved to E:\\xbdk\\bluetooth\\reconnect.log.", 5000);
      } else {
        app::show_notification(state, app::NotificationKind::error, "Could not change Bluetooth logging", "Check that the Xbox can write to E:.");
      }
      return;
    }
    if (action == "bluetooth-scan" && !xbox_bt_gamepads_scan()) {
      app::show_notification(state, app::NotificationKind::error, "Bluetooth discovery unavailable", "Check the Bluetooth adapter and try again.");
    } else if (action == "bluetooth-stop") {
      xbox_bt_gamepads_cancel_scan();
    } else if (action.substr(0, 10) == "bluetooth-" && action != "bluetooth-scan" && action != "bluetooth-keep") {
      if (!activate_bluetooth_device(state, action)) {
        app::show_notification(state, app::NotificationKind::error, "Bluetooth controller unavailable", "Refresh the controller list and try again.");
      }
    }
    if (action == "bluetooth-keep" || action == "bluetooth-confirm-forget") {
      controller_management().forgetAction.clear();
      app::close_controller_dialog(state);
    }
  }

  void shutdown() {
    if (firmware.thread != nullptr) {
      firmware.cancel.store(true);
      SDL_WaitThread(std::exchange(firmware.thread, nullptr), nullptr);
    }
    for (auto &slot : wireless_gamepads().slots) {
      retire(slot);
    }
    SDL_PrepareXboxBluetoothForTitleLaunch();
    const UsbLock lock;
    xbox_wireless_stop();
  }
}  // namespace input::xbox_controllers
