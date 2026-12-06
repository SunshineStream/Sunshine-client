/**
 * @file tests/unit/startup/storage_paths_test.cpp
 * @brief Verifies default save filenames and screenshot paths.
 */
// test header include
#include "src/startup/storage_paths.h"

// standard includes
#ifndef NXDK
  #include <filesystem>
#endif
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
  using test_support::join_path;

  const auto titleRoot = test_support::scratch_path("dashboard-metadata-test");
  const auto pairing = join_path(titleRoot, "pairing");
  const auto screenshots = join_path(titleRoot, "screenshots");
  const auto custom = join_path(titleRoot, "custom");
  const auto titleMeta = join_path(titleRoot, "TitleMeta.xbx");
  const auto pairingMeta = join_path(pairing, "SaveMeta.xbx");
  const auto pairingId = join_path(pairing, "uniqueid.dat");
  const auto settings = join_path(titleRoot, "sunshine-config.toml");

  test_support::remove_tree_if_present(titleRoot);
  ASSERT_TRUE(test_support::create_directory(titleRoot));
  ASSERT_TRUE(test_support::create_directory(pairing));
  ASSERT_TRUE(test_support::create_directory(screenshots));
  ASSERT_TRUE(test_support::create_directory(custom));
  std::ofstream(pairingId, std::ios::binary) << "existing-id";
  std::ofstream(pairingMeta, std::ios::binary) << "\xff";
  std::ofstream(settings, std::ios::binary) << "existing-settings";

  const auto readBytes = [](const std::string &path) {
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

  const auto expectedTitle = metadata("TitleName=Sunshine\r\n");
  ASSERT_TRUE(startup::refresh_xbox_dashboard_metadata(titleRoot));
  EXPECT_EQ(readBytes(titleMeta), expectedTitle);
  EXPECT_EQ(readBytes(pairingMeta), metadata("Name=Pairing\r\n"));
  EXPECT_EQ(readBytes(join_path(screenshots, "SaveMeta.xbx")), metadata("Name=Screenshots\r\n"));
  EXPECT_EQ(readBytes(pairingId), "existing-id");
  EXPECT_EQ(readBytes(settings), "existing-settings");
  EXPECT_FALSE(test_support::exists(join_path(custom, "SaveMeta.xbx")));
  EXPECT_FALSE(test_support::exists(join_path(titleRoot, "cover-art-cache")));

#ifndef NXDK
  // The Xbox C++ runtime does not link std::filesystem, so check the timestamp on the host.
  const std::filesystem::path titleMetaFile(titleMeta);
  const auto titleMetadataTime = std::filesystem::last_write_time(titleMetaFile);
#endif
  EXPECT_TRUE(startup::refresh_xbox_dashboard_metadata(titleRoot));
  EXPECT_EQ(readBytes(titleMeta), expectedTitle);
#ifndef NXDK
  EXPECT_EQ(std::filesystem::last_write_time(titleMetaFile), titleMetadataTime);
#endif
  test_support::remove_tree_if_present(titleRoot);
}
