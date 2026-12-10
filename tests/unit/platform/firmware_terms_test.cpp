/**
 * @file tests/unit/platform/firmware_terms_test.cpp
 * @brief Verifies firmware terms downloads and the contents available to the dialog.
 */
// test header include
#include "src/platform/firmware_terms.h"

// standard includes
#ifdef NXDK
  #include <atomic>
#endif
#include <string>
#include <vector>

// lib includes
#include <lizardbyte/common/testing.h>

#ifdef NXDK
  #include <curl/curl.h>
#endif

/**
 * @brief Display clauses from Microsoft's main content without scripts, navigation, or HTML markup.
 */
TEST(FirmwareTermsTest, ExtractsPublisherTextAndDecodesReferences) {
  const auto paragraphs = input::firmware_terms_paragraphs(
    "<nav>Menu</nav><main id=\"terms\"><h1>Firmware terms</h1><p>You may <strong>keep</strong> a copy &#38; read &#34;terms&#34;.</p>"
    "<script>noise('<p>ignored</p>');</script><!-- ignored --><style>body {color: red}</style>"
    "<ul><li>Firmware &lt;version&gt;</li><li>Coverage and caf&#xE9;</li></ul></main><footer>Other content</footer>",
    true
  );
  const std::vector<std::string> expected {"Firmware terms", "You may keep a copy & read \"terms\".", "Firmware <version>", "Coverage and caf\xC3\xA9"};
  EXPECT_EQ(paragraphs, expected);
}

/** @brief Decode supplementary characters and retain invalid numeric references as literal text. */
TEST(FirmwareTermsTest, BoundsNumericReferences) {
  const auto paragraphs = input::firmware_terms_paragraphs(
    "<main id=\"terms\"><p>Gamepad: &#X1F3AE;. Invalid: &#x110000;, &#999999999999;, &#xD800;, &#12A; and &#x;.</p></main>",
    true
  );
  const std::vector<std::string> expected {"Gamepad: \xF0\x9F\x8E\xAE. Invalid: &#x110000;, &#999999999999;, &#xD800;, &#12A; and &#x;."};
  EXPECT_EQ(paragraphs, expected);
}

/**
 * @brief Reflow the publisher's hard wraps while retaining paragraphs, bullets and UTF-8.
 */
TEST(FirmwareTermsTest, ReflowsPlainTextWithoutLosingParagraphsOrBullets) {
  const auto paragraphs = input::firmware_terms_paragraphs(
    "\xEF\xBB\xBF"
    "Copyright\r\nAll rights reserved.\r\n\r\nKeep the license\r\nwith the software.\r\n\r\n"
    "* First item\r\n  continues here.\r\n* Second item: caf\xC3\xA9\r\n\r\nLast clause",
    false
  );
  const std::vector<std::string> expected {"Copyright All rights reserved.", "Keep the license with the software.", "* First item continues here.", "* Second item: caf\xC3\xA9", "Last clause"};
  EXPECT_EQ(paragraphs, expected);
}

/** @brief Reject unusable responses instead of offering consent on a blank or error page. */
TEST(FirmwareTermsTest, RejectsMissingOrIncompleteDocuments) {
  EXPECT_TRUE(input::firmware_terms_paragraphs(" \r\n ", false).empty());
  EXPECT_TRUE(input::firmware_terms_paragraphs("<html><p>Not found</p></html>", false).empty());
  EXPECT_TRUE(input::firmware_terms_paragraphs("<main id=\"terms\"><p>One clause", true).empty());
  EXPECT_TRUE(input::firmware_terms_paragraphs("<main id=\"terms\"><script>missing close</main>", true).empty());
}

#ifdef NXDK
/**
 * @brief Reject a plain HTTP terms URL without depending on the console's network or CA store.
 */
TEST(FirmwareTermsTest, RejectsUnencryptedTerms) {
  ASSERT_EQ(curl_global_init(CURL_GLOBAL_DEFAULT), CURLE_OK);
  const std::atomic<bool> cancel {false};
  std::string error;
  const auto body = input::fetch_firmware_terms("http://127.0.0.1:1/terms", cancel, error);
  curl_global_cleanup();

  EXPECT_TRUE(body.empty());
  EXPECT_EQ(error, "Firmware terms require HTTPS");
}

/**
 * @brief Exit a pre-cancelled request before accessing libcurl or the network.
 */
TEST(FirmwareTermsTest, CancelsBeforeOpeningATransfer) {
  const std::atomic<bool> cancel {true};
  std::string error;
  EXPECT_TRUE(input::fetch_firmware_terms("https://example.com/terms", cancel, error).empty());
  EXPECT_TRUE(error.empty());
}
#endif
