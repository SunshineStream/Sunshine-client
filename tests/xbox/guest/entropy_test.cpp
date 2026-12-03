/**
 * @file tests/xbox/guest/entropy_test.cpp
 * @brief Exercise the Xbox entropy provider through the packaged OpenSSL generator.
 */
// standard includes
#include <array>

// lib includes
#include <lizardbyte/common/testing.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

/** @brief The registered Xbox provider seeds and reseeds the OpenSSL generator. */
TEST(XboxGuestEntropy, SeedsAndReseedsOpenSSL) {
  std::array<unsigned char, 32> first {};
  std::array<unsigned char, 32> second {};
  ASSERT_EQ(RAND_bytes(first.data(), first.size()), 1);
  auto *primary = RAND_get0_primary(nullptr);
  ASSERT_NE(primary, nullptr);
  ASSERT_EQ(EVP_RAND_reseed(primary, 1, nullptr, 0, nullptr, 0), 1);
  ASSERT_EQ(RAND_bytes(second.data(), second.size()), 1);
  EXPECT_NE(first, second);
}
