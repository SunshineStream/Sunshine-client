/**
 * @file tests/unit/startup/storage_paths_test.cpp
 * @brief Verifies default save filenames and screenshot paths.
 */
// test header include
#include "src/startup/storage_paths.h"

// lib includes
#include <lizardbyte/common/testing.h>

// local includes
#include "src/app/settings_storage.h"
#include "src/logging/log_file.h"
#include "src/startup/host_storage.h"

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
