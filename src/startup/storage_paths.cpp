/**
 * @file src/startup/storage_paths.cpp
 * @brief Implements persistent storage path helpers.
 */
// class header include
#include "src/startup/storage_paths.h"

// standard includes
#include <array>
#include <cstdio>
#include <mutex>
#include <string>

#if defined(SUNSHINE_NATIVE_CLIENT) || defined(NXDK)
  // lib includes
  #include <SDL3/SDL.h>
#endif

// local includes
#include "src/platform/filesystem_utils.h"
#ifdef NXDK
  #include "src/logging/logger.h"
#endif

// nxdk includes
#if defined(__has_include) && __has_include(<nxdk/xbe.h>)
  #include <nxdk/xbe.h>
  #if __has_include(<nxdk/mount.h>)
    #include <nxdk/mount.h>
  #endif

  // platform includes
  #include <winnt.h>
#endif

namespace {

  /**
   * @brief A Sunshine directory shown as an individual save in the Xbox dashboard.
   */
  struct DashboardSave {
    const char *folder;  ///< Existing directory name under the title ID.
    std::u16string_view metadata;  ///< SaveMeta.xbx text, before encoding.
  };

  constexpr std::array<DashboardSave, 6> DASHBOARD_SAVES {{
    {"pairing", u"Name=Pairing\r\n"},
    {"screenshots", u"Name=Screenshots\r\n"},
    {"cover-art-cache", u"Name=Cover Art Cache\r\n"},
    {"demo-pairing", u"Name=Demo Pairing\r\n"},
    {"demo-screenshots", u"Name=Demo Screenshots\r\n"},
    {"demo-cover-art-cache", u"Name=Demo Cover Art Cache\r\n"},
  }};  ///< Both builds use the same title ID.

  /**
   * @brief Write only when the installed dashboard file differs.
   * @param path Destination metadata or artwork file.
   * @param bytes Complete contents to install.
   * @return True when the file already matches or was successfully updated.
   */
  bool write_dashboard_file(const std::string &path, std::string_view bytes) {
    // Startup and the save workers share this writer.
    static std::mutex mutex;
    const std::scoped_lock lock(mutex);
    if (auto *file = std::fopen(path.c_str(), "rb")) {
      std::string existing(bytes.size(), '\0');
      const bool matches = std::fread(existing.data(), 1, existing.size(), file) == bytes.size() &&
                           std::fgetc(file) == EOF && std::feof(file) != 0 && existing == bytes;
      std::fclose(file);
      if (matches) {
        return true;
      }
    }

    auto *file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
      return false;
    }
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    return std::fclose(file) == 0 && written;
  }

#ifdef NXDK
  /**
   * @brief Install the dashboard icons from the running XBE's directory.
   * @param titleRoot Destination title ID directory in UDATA.
   * @return True when available artwork was installed and the temporary drive was released.
   */
  bool install_dashboard_artwork(const std::string &titleRoot) {
    // Use a temporary alias because D: may still refer to a DVD during a hard-drive launch.
    char drive = 'S';
    for (; drive >= 'H'; --drive) {
      if (!nxIsDriveMounted(drive) && nxMountCurrentXbeDirectory(drive)) {
        break;
      }
    }
    if (drive < 'H') {
      return false;
    }

    bool success = true;
    const std::string sourceRoot = std::string(1, drive) + ":\\";
    // A SaveImage.xbx in the title root supplies the shared icon for every save.
    for (const char *fileName : {"TitleImage.xbx", "SaveImage.xbx"}) {
      const auto sourcePath = platform::join_path(sourceRoot, fileName);
      std::size_t imageSize = 0;
      if (auto *image = static_cast<char *>(SDL_LoadFile(sourcePath.c_str(), &imageSize))) {
        success = write_dashboard_file(platform::join_path(titleRoot, fileName), {image, imageSize}) && success;
        SDL_free(image);
      }
    }
    return nxUnmountDrive(drive) && success;
  }
#endif

  /**
   * @brief Encode a dashboard metadata file as UTF-16LE with a byte-order mark.
   * @param path Destination TitleMeta.xbx or SaveMeta.xbx.
   * @param text Metadata lines, including their line endings.
   * @return True when the encoded file is installed.
   */
  bool write_dashboard_text(const std::string &path, std::u16string_view text) {
    std::string bytes("\xff\xfe");
    for (char16_t unit : text) {
      bytes.push_back(static_cast<char>(unit & 0xff));
      bytes.push_back(static_cast<char>(unit >> 8));
    }
    return write_dashboard_file(path, bytes);
  }

  /**
   * @brief Write metadata for a known save folder under the selected title ID.
   * @param titleRoot Title ID directory within UDATA.
   * @param directory Existing directory to identify and label.
   * @return True on success or if the directory is outside the managed save folders.
   */
  bool write_dashboard_save(const std::string &titleRoot, std::string_view directory) {
    while (!directory.empty() && platform::is_path_separator(directory.back())) {
      directory.remove_suffix(1);
    }
    const std::string path(directory);
    for (const auto &save : DASHBOARD_SAVES) {
      const auto expected = platform::join_path(titleRoot, save.folder);
      if (path.size() == expected.size() && platform::path_has_prefix(path, expected)) {
        return write_dashboard_text(platform::join_path(path, "SaveMeta.xbx"), save.metadata);
      }
    }
    return true;
  }

}  // namespace

namespace startup {

  std::string title_scoped_storage_root() {
#if defined(__has_include) && __has_include(<nxdk/xbe.h>)
  #if __has_include(<nxdk/mount.h>)
    if (!nxIsDriveMounted('E') && !nxMountDrive('E', "\\Device\\Harddisk0\\Partition1\\")) {
      return {};
    }
  #endif

    std::array<char, 9> titleIdBuffer {};
    std::snprintf(titleIdBuffer.data(), titleIdBuffer.size(), "%08X", CURRENT_XBE_HEADER->CertificateHeader->TitleID);
    return std::string("E:\\UDATA\\") + titleIdBuffer.data() + "\\";
#else
    return {};
#endif
  }

  bool refresh_xbox_dashboard_metadata(const std::string &titleRoot) {
    if (titleRoot.empty()) {
      return false;
    }

    bool success = write_dashboard_text(platform::join_path(titleRoot, "TitleMeta.xbx"), u"TitleName=Sunshine\r\n");
#ifdef NXDK
    success = install_dashboard_artwork(titleRoot) && success;
#endif

    const auto listing = platform::list_directories(titleRoot);
    for (const auto &directory : listing.paths) {
      success = write_dashboard_save(titleRoot, directory) && success;
    }
    return success && listing.error.empty();
  }

  void register_xbox_save_directory([[maybe_unused]] std::string_view directory) {
#ifdef NXDK
    const std::string root = title_scoped_storage_root();
    if (!root.empty() && !write_dashboard_save(root, directory)) {
      logging::warn("storage", "Could not write Xbox dashboard metadata for " + std::string(directory));
    }
#endif
  }

  std::string default_storage_path(std::string_view entryName) {
#ifdef SUNSHINE_NATIVE_CLIENT
    static const auto root = [] {
  #ifdef SUNSHINE_SCREENSHOT_DEMO
      const char *appDirectory = "SunshineDocsDemo";
  #else
      const char *appDirectory = "Sunshine";
  #endif
      char *path = SDL_GetPrefPath("SunshineStream", appDirectory);
      std::string result = path == nullptr ? "" : path;
      SDL_free(path);
      return result;
    }();
    return root + std::string(entryName);
#else
  #ifdef SUNSHINE_SCREENSHOT_DEMO
    const char *prefix = "demo-";
  #else
    const char *prefix = "";
  #endif
    return title_scoped_storage_root() + prefix + std::string(entryName);
#endif
  }

  std::string screenshot_storage_path(std::string_view directory, std::string_view filename) {
    std::string path = directory.empty() ? default_storage_path("screenshots") : std::string(directory);
    if (path.back() != '/' && path.back() != '\\') {
      path += path.find('\\') == std::string::npos ? '/' : '\\';
    }
    return path + std::string(filename);
  }
}  // namespace startup
