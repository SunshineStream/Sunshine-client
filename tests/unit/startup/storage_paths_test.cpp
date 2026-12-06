/**
 * @file tests/unit/startup/storage_paths_test.cpp
 * @brief Verifies default save filenames and screenshot paths.
 */
// test header include
#include "src/startup/storage_paths.h"

// standard includes
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

// lib includes
#include <lizardbyte/common/testing.h>

// local includes
#include "src/app/settings_storage.h"
#include "src/logging/log_file.h"
#include "src/startup/host_storage.h"

// test includes
#include "tests/support/filesystem_test_utils.h"

/**
 * @brief Default settings, hosts, and logs use Sunshine filenames under the save root.
 */
TEST(StoragePathsTest, UsesSunshineSaveFilenames) {
  EXPECT_EQ(app::default_settings_path(), startup::default_storage_path("sunshine-config.toml"));
  EXPECT_EQ(startup::default_host_storage_path(), startup::default_storage_path("sunshine-hosts.tsv"));
  EXPECT_EQ(logging::default_log_file_path(), startup::default_storage_path("sunshine.log"));
}

/**
 * @brief Default screenshots live together under save data; custom Xbox and host separators are preserved.
 */
TEST(StoragePathsTest, ResolvesScreenshotFoldersAndTrailingSeparators) {
#ifdef NXDK
  EXPECT_EQ(startup::screenshot_storage_path("", "capture.bmp"), startup::title_scoped_storage_root() + "screenshots\\capture.bmp");
#else
  EXPECT_EQ(startup::screenshot_storage_path("", "capture.bmp"), startup::default_storage_path("screenshots") + "/capture.bmp");
#endif
  EXPECT_EQ(startup::screenshot_storage_path("F:\\Screenshots", "capture.bmp"), "F:\\Screenshots\\capture.bmp");
  EXPECT_EQ(startup::screenshot_storage_path("F:\\Screenshots\\", "capture.bmp"), "F:\\Screenshots\\capture.bmp");
  EXPECT_EQ(startup::screenshot_storage_path("/tmp/screenshots", "capture.bmp"), "/tmp/screenshots/capture.bmp");
  EXPECT_EQ(startup::screenshot_storage_path("shots/", "capture.bmp"), "shots/capture.bmp");
}

/**
 * @brief Backfill the dashboard names without changing files or adding empty saves.
 */
TEST(StoragePathsTest, RepairsXboxDashboardMetadataInPlace) {
  const std::filesystem::path titleRoot = test_support::scratch_path("dashboard-metadata-test");
  const auto pairing = titleRoot / "pairing";
  const auto screenshots = titleRoot / "screenshots";
  const auto custom = titleRoot / "custom";
  test_support::remove_tree_if_present(titleRoot.string());
  ASSERT_TRUE(std::filesystem::create_directories(pairing));
  ASSERT_TRUE(std::filesystem::create_directories(screenshots));
  ASSERT_TRUE(std::filesystem::create_directories(custom));
  std::ofstream(pairing / "uniqueid.dat", std::ios::binary) << "existing-id";
  std::ofstream(pairing / "SaveMeta.xbx", std::ios::binary) << "\xff";
  std::ofstream(titleRoot / "sunshine-config.toml", std::ios::binary) << "existing-settings";

  const auto readBytes = [](const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
  };
  const auto metadata = [](std::string_view line) {
    std::string bytes("\xff\xfe");
    for (const char character : line) {
      bytes += character;
      bytes += '\0';
    }
    return bytes;
  };

  EXPECT_TRUE(startup::refresh_xbox_dashboard_metadata(titleRoot.string()));
  EXPECT_EQ(readBytes(titleRoot / "TitleMeta.xbx"), metadata("TitleName=Sunshine\r\n"));
  EXPECT_EQ(readBytes(pairing / "SaveMeta.xbx"), metadata("Name=Pairing\r\n"));
  EXPECT_EQ(readBytes(screenshots / "SaveMeta.xbx"), metadata("Name=Screenshots\r\n"));
  EXPECT_EQ(readBytes(pairing / "uniqueid.dat"), "existing-id");
  EXPECT_EQ(readBytes(titleRoot / "sunshine-config.toml"), "existing-settings");
  EXPECT_FALSE(std::filesystem::exists(custom / "SaveMeta.xbx"));
  EXPECT_FALSE(std::filesystem::exists(titleRoot / "cover-art-cache"));

  const auto titleMetadataTime = std::filesystem::last_write_time(titleRoot / "TitleMeta.xbx");
  EXPECT_TRUE(startup::refresh_xbox_dashboard_metadata(titleRoot.string()));
  EXPECT_EQ(std::filesystem::last_write_time(titleRoot / "TitleMeta.xbx"), titleMetadataTime);
  test_support::remove_tree_if_present(titleRoot.string());
}
