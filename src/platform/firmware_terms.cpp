/**
 * @file src/platform/firmware_terms.cpp
 * @brief Loads publisher documents for the console's firmware terms viewer.
 */
#include "src/platform/firmware_terms.h"

// standard includes
#include <array>
#include <cstdint>
#include <optional>

#ifdef NXDK
  // standard includes
  #include <memory>
  #include <new>

  // lib includes
  #define CURL_STRICTER
  #include <curl/curl.h>
#endif

namespace {

  constexpr std::uint32_t MAX_CODE_POINT = 0x10FFFF;  ///< Upper bound on a Unicode code point.

#ifdef NXDK
  constexpr std::size_t DOCUMENT_LIMIT = 512 * 1024;  ///< Maximum firmware terms body size in bytes.

  /**
   * @brief Append one bounded chunk received by libcurl.
   * @param chunk Received bytes.
   * @param body Response string owned by the request.
   * @return Bytes accepted, or CURL_WRITEFUNC_ERROR when the transfer must stop.
   */
  std::size_t write_terms(std::string_view chunk, std::string &body) noexcept {
    if (chunk.size() > DOCUMENT_LIMIT - body.size()) {
      return CURL_WRITEFUNC_ERROR;
    }
    try {
      body.append(chunk);
    } catch (const std::bad_alloc &) {
      return CURL_WRITEFUNC_ERROR;
    }
    return chunk.size();
  }

  /**
   * @brief Run one HTTPS transfer and check for cancellation even while the socket is idle.
   * @param multi Multi handle owned by the caller.
   * @param request Configured easy handle.
   * @param cancel Cancellation flag checked between polls.
   * @param error Receives multi-handle errors.
   * @return The transfer result reported by libcurl.
   */
  CURLcode perform_terms_request(CURLM *multi, CURL *request, const std::atomic<bool> &cancel, std::string &error) {
    auto status = curl_multi_add_handle(multi, request);
    if (status != CURLM_OK) {
      error = curl_multi_strerror(status);
      return CURLE_FAILED_INIT;
    }
    while (status == CURLM_OK && !cancel.load()) {
      int running = 0;
      status = curl_multi_perform(multi, &running);
      if (status != CURLM_OK || running == 0) {
        break;
      }
      status = curl_multi_poll(multi, nullptr, 0, 100, nullptr);
    }
    int remaining = 0;
    const auto *message = curl_multi_info_read(multi, &remaining);
    const auto result = message && message->msg == CURLMSG_DONE ? message->data.result : CURLE_FAILED_INIT;
    curl_multi_remove_handle(multi, request);
    if (status != CURLM_OK) {
      error = curl_multi_strerror(status);
      return CURLE_FAILED_INIT;
    }
    return cancel.load() ? CURLE_ABORTED_BY_CALLBACK : result;
  }
#endif

  /**
   * @brief Check for ASCII whitespace used in the publisher's documents.
   * @param c Input byte.
   * @return True for an ASCII space, tab or line break.
   */
  bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
  }

  /**
   * @brief Append a valid Unicode code point as UTF-8.
   * @param output Destination text.
   * @param code Unicode scalar value.
   * @return True if the code point was appended.
   */
  bool append_code_point(std::string &output, std::uint32_t code) {
    if (code == 0 || code > MAX_CODE_POINT || (code >= 0xD800 && code <= 0xDFFF)) {
      return false;
    }
    if (code < 0x80) {
      output += static_cast<char>(code);
      return true;
    }
    const int shortCount = code < 0x800 ? 2 : 3;
    const int count = code < 0x10000 ? shortCount : 4;
    output += static_cast<char>((0xFF << (8 - count)) | (code >> (6 * (count - 1))));
    for (int shift = 6 * (count - 2); shift >= 0; shift -= 6) {
      output += static_cast<char>(0x80 | ((code >> shift) & 0x3F));
    }
    return true;
  }

  /**
   * @brief Decode entities used by the Microsoft terms page without changing literal text.
   * @param entity Name or numeric reference without the delimiters.
   * @param output Destination text.
   * @return True on a recognized reference.
   */
  bool decode_entity(std::string_view entity, std::string &output) {
    if (entity.empty()) {
      return false;
    }
    if (entity.front() == '#') {
      entity.remove_prefix(1);
      const bool hex = !entity.empty() && (entity.front() == 'x' || entity.front() == 'X');
      entity.remove_prefix(hex ? 1 : 0);
      constexpr std::string_view digits = "0123456789abcdef";
      const std::uint32_t base = hex ? 16 : 10;
      std::uint32_t code = 0;
      // The Xbox libc++ implementation of from_chars for base 16 calls the stubbed log2f.
      for (const char c : entity) {
        const auto digit = digits.find(c >= 'A' && c <= 'F' ? static_cast<char>(c + ('a' - 'A')) : c);
        if (digit >= base || code > (MAX_CODE_POINT - digit) / base) {
          return false;
        }
        code = code * base + static_cast<std::uint32_t>(digit);
      }
      return append_code_point(output, code == 160 ? 32 : code);
    }
    using namespace std::string_view_literals;
    constexpr std::array names {"amp"sv, "lt"sv, "gt"sv, "quot"sv, "apos"sv, "nbsp"sv};
    constexpr std::string_view characters = "&<>\"' ";
    for (std::size_t index = 0; index < characters.size(); ++index) {
      if (entity == names[index]) {
        output += characters[index];
        return true;
      }
    }
    return false;
  }

  /**
   * @brief Consume an HTML tag, comment or raw-content element from the terms body.
   * @param fragment Starts at the opening bracket and advances past the element.
   * @return The visible tag name, an empty name for skipped content or nullopt for malformed HTML.
   */
  std::optional<std::string_view> take_html_tag(std::string_view &fragment) {
    if (fragment.substr(0, 4) == "<!--") {
      const auto end = fragment.find("-->");
      if (end == std::string_view::npos) {
        return std::nullopt;
      }
      fragment.remove_prefix(end + 3);
      return std::string_view {};
    }

    const auto end = fragment.find('>');
    if (end == std::string_view::npos) {
      return std::nullopt;
    }
    const auto tag = fragment.substr(1, end - 1);
    const auto name = tag.substr(0, tag.find_first_of(" /\r\n\t"));
    fragment.remove_prefix(end + 1);
    if (name != "script" && name != "style") {
      return name;
    }

    const std::string_view closingTag = name == "script" ? "</script>" : "</style>";
    const auto stop = fragment.find(closingTag);
    if (stop == std::string_view::npos) {
      return std::nullopt;
    }
    fragment.remove_prefix(stop + closingTag.size());
    return std::string_view {};
  }

  /**
   * @brief Copy an HTML text node, collapsing source whitespace and decoding entities.
   * @param output Accumulated terms.
   * @param text Text node content.
   */
  void append_html_text(std::string &output, std::string_view text) {
    while (!text.empty()) {
      const auto c = text.front();
      text.remove_prefix(1);
      if (is_space(c)) {
        if (!output.empty() && !is_space(output.back())) {
          output += ' ';
        }
        continue;
      }
      if (c == '&') {
        const auto end = text.substr(0, 16).find(';');
        if (end != std::string_view::npos && decode_entity(text.substr(0, end), output)) {
          text.remove_prefix(end + 1);
          continue;
        }
      }
      output += c;
    }
  }

  /**
   * @brief Extract the legal copy from the Microsoft site's main region.
   * @param html Publisher HTML document.
   * @return Text with section and list boundaries, or empty if the main region is missing.
   */
  std::string extract_main_text(std::string_view html) {
    const auto start = html.find("<main ");
    const auto open = start == std::string_view::npos ? start : html.find('>', start);
    const auto close = open == std::string_view::npos ? open : html.find("</main>", open);
    if (close == std::string_view::npos) {
      return {};
    }
    auto fragment = html.substr(open + 1, close - open - 1);
    std::string output;
    while (!fragment.empty()) {
      const auto mark = fragment.find('<');
      append_html_text(output, fragment.substr(0, mark));
      if (mark == std::string_view::npos) {
        break;
      }
      fragment.remove_prefix(mark);
      const auto tag = take_html_tag(fragment);
      if (!tag) {
        return {};
      }
      const auto name = *tag;
      const bool startsBlock = name == "p" || name == "li" || name == "h1" || name == "h2" || name == "h3" || name == "br" || name == "div";
      if (startsBlock && !output.empty() && output.back() != '\n') {
        output += '\n';
      }
    }
    return output;
  }

  /**
   * @brief Keep paragraph boundaries while joining line wraps from plain-text licenses.
   * @param text Publisher text.
   * @param softWraps True when single newlines are wrapping inserted by the publisher.
   * @return Document paragraphs ready to be wrapped to the dialog width.
   */
  std::vector<std::string> split_paragraphs(std::string_view text, bool softWraps) {
    std::vector<std::string> paragraphs;
    bool newParagraph = true;
    while (!text.empty()) {
      const auto separator = text.find('\n');
      auto line = text.substr(0, separator);
      text.remove_prefix(separator == std::string_view::npos ? text.size() : separator + 1);
      while (!line.empty() && is_space(line.front())) {
        line.remove_prefix(1);
      }
      while (!line.empty() && is_space(line.back())) {
        line.remove_suffix(1);
      }
      if (line.empty()) {
        newParagraph = true;
        continue;
      }
      if (newParagraph || !softWraps || line.substr(0, 2) == "* ") {
        paragraphs.emplace_back(line);
      } else {
        paragraphs.back() += ' ';
        paragraphs.back() += line;
      }
      newParagraph = false;
    }
    return paragraphs;
  }

}  // namespace

namespace input {

#ifdef NXDK
  std::string fetch_firmware_terms(const char *url, const std::atomic<bool> &cancel, std::string &error) {
    if (cancel.load()) {
      return {};
    }

    std::array<char, CURL_ERROR_SIZE> detail {};
    std::string body;
    auto *handle = curl_easy_init();
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> request(handle, &curl_easy_cleanup);
    const std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi(curl_multi_init(), &curl_multi_cleanup);
    if (handle == nullptr || !multi) {
      error = "Could not allocate the firmware terms request";
      return {};
    }

    if (curl_easy_setopt(handle, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2) != CURLE_OK) {
      error = "Could not require TLS 1.2 for the firmware terms request";
      return {};
    }

    const curl_write_callback receive = [](auto data, auto, std::size_t count, auto context) noexcept {
      return write_terms({data, count}, *static_cast<std::string *>(context));
    };
    // XBDK supplies the default trust store. Verify the peer and hostname on every hop.
    if (curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, detail.data()) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_URL, url) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_USERAGENT, "Sunshine-client") != CURLE_OK || curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "https") != CURLE_OK || curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "https") != CURLE_OK || curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 1L) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 2L) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, 10000L) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, 30000L) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(DOCUMENT_LIMIT)) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, receive) != CURLE_OK || curl_easy_setopt(handle, CURLOPT_WRITEDATA, &body) != CURLE_OK) {
      error = "Could not configure the firmware terms request";
      return {};
    }

    if (const auto result = perform_terms_request(multi.get(), handle, cancel, error); result != CURLE_OK) {
      if (result == CURLE_UNSUPPORTED_PROTOCOL) {
        error = "Firmware terms require HTTPS";
      } else if (error.empty() && result != CURLE_ABORTED_BY_CALLBACK) {
        error = detail[0] == '\0' ? curl_easy_strerror(result) : detail.data();
      }
      return {};
    }
    if (long status = 0; curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status != 200 || body.empty()) {
      error = "The publisher did not return a complete firmware terms document";
      return {};
    }
    return body;
  }
#endif

  std::vector<std::string> firmware_terms_paragraphs(std::string_view body, bool html) {
    if (html) {
      return split_paragraphs(extract_main_text(body), false);
    }
    if (body.substr(0, 3) == "\xEF\xBB\xBF") {
      body.remove_prefix(3);
    }
    while (!body.empty() && is_space(body.front())) {
      body.remove_prefix(1);
    }
    if (body.empty() || body.front() == '<' || body.find('\0') != std::string_view::npos) {
      return {};
    }
    return split_paragraphs(body, true);
  }

}  // namespace input
