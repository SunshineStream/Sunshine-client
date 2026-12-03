/**
 * @file tests/xbox/guest/gtest_port.h
 * @brief Provide the shared test fixture alias for the Xbox guest.
 */
#pragma once

// Shared test fixtures can run without the host-only stdio capture hooks.
#include <lizardbyte/common/testing.h>

/** @brief GoogleTest fixture base for shared tests running in the Xbox guest. */
using BaseTest = ::testing::Test;
