/**
 * @file src/platform/firmware_terms.h
 * @brief Loads publisher documents for the console's firmware terms viewer.
 */
#pragma once

// standard includes
#ifdef NXDK
  #include <atomic>
#endif
#include <string>
#include <string_view>
#include <vector>

namespace input {

#ifdef NXDK
  /**
   * @brief Fetch a bounded publisher document using XBDK's shared CA store.
   * @param url Null-terminated publisher HTTPS URL.
   * @param cancel Cancellation flag set by the dialog or at shutdown.
   * @param error Receives the transfer failure reason.
   * @return The complete HTTP 200 body, or an empty string on failure or cancellation.
   */
  std::string fetch_firmware_terms(const char *url, const std::atomic<bool> &cancel, std::string &error);
#endif

  /**
   * @brief Extract readable paragraphs for the Xbox firmware terms viewer.
   * @param body Complete HTTPS response body from the firmware publisher.
   * @param html True for the Microsoft terms page, false for the Realtek text license.
   * @return Paragraphs in document order, or an empty collection for an unreadable document.
   */
  std::vector<std::string> firmware_terms_paragraphs(std::string_view body, bool html);

}  // namespace input
