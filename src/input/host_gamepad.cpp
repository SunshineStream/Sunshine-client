/**
 * @file src/input/host_gamepad.cpp
 * @brief Detects local Sunshine virtual gamepads using native controller metadata.
 */
// class header include
#include "src/input/host_gamepad.h"

// standard includes
#if defined(SUNSHINE_DESKTOP) && defined(_WIN32)
  #include <array>

  // Include Windows headers before the device and configuration manager APIs.
  // clang-format off
  #include <Windows.h>
  #include <cfgmgr32.h>
  #include <SetupAPI.h>
// clang-format on
#elif defined(SUNSHINE_DESKTOP) && defined(__linux__)
  #include <filesystem>
  #include <fstream>
#elif defined(SUNSHINE_DESKTOP) && defined(__APPLE__)
  #include <array>
  #include <charconv>
  #include <cstdint>
  #include <IOKit/hid/IOHIDKeys.h>
  #include <IOKit/IOKitLib.h>
#endif

namespace {

  /**
   * @brief Check for a leading device name or path marker.
   * @param value Device metadata.
   * @param prefix Marker expected at the beginning.
   * @return True when the string begins with the marker.
   */
  bool starts_with(std::string_view value, std::string_view prefix) {
    return value.substr(0, prefix.size()) == prefix;
  }

  /**
   * @brief Recognize the product name Sunshine assigns to its libvirtualhid gamepads.
   * @param name Joystick name reported by SDL or the operating system.
   * @return True when the name carries Sunshine's libvirtualhid product prefix.
   */
  bool is_sunshine_gamepad_name(std::string_view name) {
    constexpr std::string_view prefix = "Sunshine (libvirtualhid) ";
    return name.size() > prefix.size() && starts_with(name, prefix);
  }

#if defined(SUNSHINE_DESKTOP) && defined(_WIN32)
  /**
   * @brief Determine whether a PnP device is attached to the libvirtualhid driver or software enumerator.
   * @param path Device interface path returned by SDL or Windows Raw Input.
   * @return True when the device or an ancestor belongs to libvirtualhid.
   */
  bool has_libvirtualhid_ancestor(const wchar_t *path) {
    const HDEVINFO devices = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (devices == INVALID_HANDLE_VALUE) {
      return false;
    }

    SP_DEVICE_INTERFACE_DATA interfaceData {};
    interfaceData.cbSize = sizeof(interfaceData);
    SP_DEVINFO_DATA deviceData {};
    deviceData.cbSize = sizeof(deviceData);
    DWORD detailSize = 0;
    const bool found = SetupDiOpenDeviceInterfaceW(devices, path, 0, &interfaceData) &&
                       // The size query also returns the device node, so the detail buffer is unnecessary.
                       !SetupDiGetDeviceInterfaceDetailW(devices, &interfaceData, nullptr, 0, &detailSize, &deviceData) &&
                       GetLastError() == ERROR_INSUFFICIENT_BUFFER;
    SetupDiDestroyDeviceInfoList(devices);
    if (!found) {
      return false;
    }

    DEVINST node = deviceData.DevInst;
    do {
      std::array<wchar_t, MAX_DEVICE_ID_LEN> id {};
      if (CM_Get_Device_IDW(node, id.data(), static_cast<ULONG>(id.size()), 0) != CR_SUCCESS) {
        continue;
      }
      const std::wstring_view instance(id.data());
      const auto separator = instance.rfind(L'\\');
      if (separator == std::wstring_view::npos) {
        continue;
      }
      const auto enumerator = instance.substr(0, separator);
      for (const std::wstring_view driver : {L"ROOT\\LIBVIRTUALHID", L"ROOT\\LIBVIRTUALHID_XBOX360", L"SWD\\LIBVIRTUALHID"}) {
        if (CompareStringOrdinal(enumerator.data(), static_cast<int>(enumerator.size()), driver.data(), static_cast<int>(driver.size()), TRUE) == CSTR_EQUAL) {
          return true;
        }
      }
    } while (CM_Get_Parent(&node, node, 0) == CR_SUCCESS);
    return false;
  }

  /**
   * @brief Convert a native SDL interface path to UTF-16 and check its provenance.
   * @param path SDL joystick path.
   * @return True when the path resolves to libvirtualhid.
   */
  bool is_windows_virtual_gamepad(std::string_view path) {
    std::array<wchar_t, 512> wide {};
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), static_cast<int>(path.size()), wide.data(), static_cast<int>(wide.size() - 1)) > 0 &&
           has_libvirtualhid_ancestor(wide.data());
  }
#elif defined(SUNSHINE_DESKTOP) && defined(__linux__)
  /**
   * @brief Read the kernel's original product string, which SDL may replace with a model name.
   * @param path Joystick interface reported by SDL.
   * @return True when the corresponding input or hidraw interface is named by Sunshine.
   */
  bool is_linux_host_gamepad(std::string_view path) {
    const std::filesystem::path device(path);
    const auto node = device.filename().string();
    if (device.parent_path() == "/dev/input" && (starts_with(node, "event") || starts_with(node, "js"))) {
      std::ifstream attributes(std::filesystem::path("/sys/class/input") / node / "device/name");
      std::string name;
      return std::getline(attributes, name) && is_sunshine_gamepad_name(name);
    }
    if (device.parent_path() == "/dev" && starts_with(node, "hidraw")) {
      std::ifstream attributes(std::filesystem::path("/sys/class/hidraw") / node / "device/uevent");
      constexpr std::string_view nameKey = "HID_NAME=";
      for (std::string line; std::getline(attributes, line);) {
        if (starts_with(line, nameKey)) {
          return is_sunshine_gamepad_name(std::string_view(line).substr(nameKey.size()));
        }
      }
    }
    return false;
  }
#elif defined(SUNSHINE_DESKTOP) && defined(__APPLE__)
  /**
   * @brief Read the original product name from the HID service for an SDL joystick.
   * @param path Registry entry path used by SDL's IOKit and HIDAPI drivers.
   * @return True when the HID service carries Sunshine's virtual product name.
   */
  bool is_macos_host_gamepad(std::string_view path) {
    constexpr std::string_view prefix = "DevSrvsID:";
    if (!starts_with(path, prefix)) {
      return false;
    }
    path.remove_prefix(prefix.size());
    uint64_t id = 0;
    const auto result = std::from_chars(path.data(), path.data() + path.size(), id);
    if (result.ec != std::errc {} || result.ptr != path.data() + path.size()) {
      return false;
    }
    auto *matching = IORegistryEntryIDMatching(id);
    const auto device = matching != nullptr ? IOServiceGetMatchingService(MACH_PORT_NULL, matching) : IO_OBJECT_NULL;
    if (device == IO_OBJECT_NULL) {
      return false;
    }
    const auto product = IORegistryEntryCreateCFProperty(device, CFSTR(kIOHIDProductKey), kCFAllocatorDefault, 0);
    IOObjectRelease(device);
    if (product == nullptr) {
      return false;
    }
    std::array<char, 256> name {};
    const bool matches = CFGetTypeID(product) == CFStringGetTypeID() &&
                         CFStringGetCString(static_cast<CFStringRef>(product), name.data(), name.size(), kCFStringEncodingUTF8) &&
                         is_sunshine_gamepad_name(name.data());
    CFRelease(product);
    return matches;
  }
#endif

}  // namespace

namespace input {

  bool is_host_gamepad(bool localHost, std::string_view name, [[maybe_unused]] std::string_view path) {
    if (!localHost) {
      return false;
    }
    if (is_sunshine_gamepad_name(name)) {
      return true;
    }
#if defined(SUNSHINE_DESKTOP) && defined(_WIN32)
    return starts_with(path, R"(\\?\)") && is_windows_virtual_gamepad(path);
#elif defined(SUNSHINE_DESKTOP) && defined(__linux__)
    return is_linux_host_gamepad(path);
#elif defined(SUNSHINE_DESKTOP) && defined(__APPLE__)
    return is_macos_host_gamepad(path);
#else
    return false;
#endif
  }

}  // namespace input
