/**
 * @file tests/unit/network/host_pairing_test.cpp
 * @brief Verifies host pairing helpers.
 */
// test header include
#include "src/network/host_pairing.h"

// standard includes
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// lib includes
#include <Limelight.h>
#include <lizardbyte/common/testing.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

// test includes
#include "tests/support/network_test_constants.h"

namespace {

  using network::testing::HostPairingHttpTestRequest;
  using network::testing::HostPairingHttpTestResponse;

  constexpr int kDefaultPairingSocketTimeoutMilliseconds = 5000;
  constexpr int kPinEntrySocketTimeoutMilliseconds = 90000;
  constexpr int kStreamStartSocketTimeoutMilliseconds = 120000;
  constexpr std::string_view kUnpairedClientErrorMessage = "The host reports that this client is no longer paired. Pair the host again.";

  class ScopedHostPairingHttpTestHandler {
  public:
    explicit ScopedHostPairingHttpTestHandler(network::testing::HostPairingHttpTestHandler handler) {
      network::testing::set_host_pairing_http_test_handler(std::move(handler));
    }

    ~ScopedHostPairingHttpTestHandler() {
      network::testing::clear_host_pairing_http_test_handler();
    }

    ScopedHostPairingHttpTestHandler(const ScopedHostPairingHttpTestHandler &) = delete;
    ScopedHostPairingHttpTestHandler &operator=(const ScopedHostPairingHttpTestHandler &) = delete;
  };

  struct ScriptedHttpExchange {
    std::function<void(const HostPairingHttpTestRequest &)> validateRequest;
    bool success = true;
    int statusCode = 200;
    std::string body;
    std::string errorMessage;
  };

  class ScriptedHostPairingHttpHandler {
  public:
    explicit ScriptedHostPairingHttpHandler(std::vector<ScriptedHttpExchange> exchanges):
        exchanges_(std::move(exchanges)) {
    }

    bool operator()(const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *errorMessage, const std::atomic<bool> *) {
      if (index_ >= exchanges_.size()) {
        ADD_FAILURE() << "Unexpected host_pairing HTTP request: " << request.pathAndQuery;
        if (errorMessage != nullptr) {
          *errorMessage = "Unexpected host_pairing HTTP request";
        }
        return false;
      }

      const ScriptedHttpExchange &exchange = exchanges_[index_];
      ++index_;
      if (exchange.validateRequest) {
        exchange.validateRequest(request);
      }
      if (!exchange.success) {
        if (errorMessage != nullptr) {
          *errorMessage = exchange.errorMessage;
        }
        return false;
      }

      if (response != nullptr) {
        response->statusCode = exchange.statusCode;
        response->body = exchange.body;
      }
      if (errorMessage != nullptr) {
        errorMessage->clear();
      }
      return true;
    }

    [[nodiscard]] bool all_consumed() const {
      return index_ == exchanges_.size();
    }

  private:
    std::vector<ScriptedHttpExchange> exchanges_;
    std::size_t index_ = 0U;
  };

  template<typename Handler>
  network::testing::HostPairingHttpTestHandler make_host_pairing_http_test_handler(Handler *handler) {
    return [handler](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *errorMessage, const std::atomic<bool> *cancelRequested) {
      return (*handler)(request, response, errorMessage, cancelRequested);
    };
  }

  struct PkeyDeleter {
    void operator()(EVP_PKEY *key) const {
      if (key != nullptr) {
        EVP_PKEY_free(key);
      }
    }
  };

  struct BioDeleter {
    void operator()(BIO *bio) const {
      if (bio != nullptr) {
        BIO_free(bio);
      }
    }
  };

  std::string extract_query_parameter(std::string_view pathAndQuery, std::string_view parameterName) {
    const std::string needle = std::string(parameterName) + "=";
    const std::size_t parameterStart = pathAndQuery.find(needle);
    if (parameterStart == std::string_view::npos) {
      return {};
    }

    const std::size_t valueStart = parameterStart + needle.size();
    const std::size_t valueEnd = pathAndQuery.find('&', valueStart);
    return std::string(pathAndQuery.substr(valueStart, valueEnd == std::string_view::npos ? std::string_view::npos : valueEnd - valueStart));
  }

  void expect_unique_id_request(const HostPairingHttpTestRequest &request, const network::PairingIdentity &identity, std::string_view path) {
    EXPECT_NE(request.pathAndQuery.find(std::string(path) + "?uniqueid=" + identity.uniqueId), std::string::npos);
  }

  void expect_unauthenticated_unique_id_request(const HostPairingHttpTestRequest &request, const network::PairingIdentity &identity, std::string_view path) {
    EXPECT_FALSE(request.useTls);
    expect_unique_id_request(request, identity, path);
  }

  void expect_authenticated_unique_id_request(const HostPairingHttpTestRequest &request, const network::PairingIdentity &identity, std::string_view path) {
    EXPECT_TRUE(request.useTls);
    ASSERT_NE(request.tlsClientIdentity, nullptr);
    EXPECT_EQ(request.tlsClientIdentity->uniqueId, identity.uniqueId);
    expect_unique_id_request(request, identity, path);
  }

  std::vector<unsigned char> to_unsigned_bytes(const std::byte *data, std::size_t size) {
    std::vector<unsigned char> bytes;
    bytes.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
      bytes.push_back(std::to_integer<unsigned char>(data[index]));
    }
    return bytes;
  }

  std::vector<std::byte> to_std_bytes(const unsigned char *data, std::size_t size) {
    std::vector<std::byte> bytes;
    bytes.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
      bytes.push_back(static_cast<std::byte>(data[index]));
    }
    return bytes;
  }

  std::string hex_encode_bytes(const std::byte *data, std::size_t size) {
    static constexpr char kHexDigits[] = "0123456789abcdef";

    std::string output;
    output.reserve(size * 2U);
    for (std::size_t index = 0; index < size; ++index) {
      const unsigned int byteValue = std::to_integer<unsigned int>(data[index]);
      output.push_back(kHexDigits[(byteValue >> 4U) & 0x0F]);
      output.push_back(kHexDigits[byteValue & 0x0F]);
    }
    return output;
  }

  std::string hex_encode_text(std::string_view text) {
    std::string output;
    output.reserve(text.size() * 2U);
    for (const char character : text) {
      const unsigned int byteValue = static_cast<unsigned char>(character);
      output.push_back("0123456789abcdef"[(byteValue >> 4U) & 0x0F]);
      output.push_back("0123456789abcdef"[byteValue & 0x0F]);
    }
    return output;
  }

  std::vector<std::byte> hex_decode_text(std::string_view text) {
    std::vector<std::byte> bytes;
    EXPECT_EQ(text.size() % 2U, 0U);
    bytes.reserve(text.size() / 2U);
    for (std::size_t index = 0; index + 1U < text.size(); index += 2U) {
      const std::array encodedByte {text[index], text[index + 1], '\0'};
      char *end = nullptr;
      const auto value = std::strtoul(encodedByte.data(), &end, 16);
      EXPECT_EQ(end, encodedByte.data() + 2U);
      bytes.push_back(static_cast<std::byte>(value));
    }
    return bytes;
  }

  std::vector<std::byte> sha256_digest(const std::byte *data, std::size_t size) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digestBuffer {};
    unsigned int digestSize = 0U;
    const std::vector<unsigned char> unsignedData = to_unsigned_bytes(data, size);
    EXPECT_EQ(EVP_Digest(unsignedData.data(), unsignedData.size(), digestBuffer.data(), &digestSize, EVP_sha256(), nullptr), 1);
    return to_std_bytes(digestBuffer.data(), digestSize);
  }

  std::vector<std::byte> derive_pairing_aes_key(std::string_view saltHex, std::string_view pin) {
    std::vector<std::byte> source = hex_decode_text(saltHex);
    source.reserve(source.size() + pin.size());
    for (const char character : pin) {
      source.push_back(static_cast<std::byte>(static_cast<unsigned char>(character)));
    }
    return sha256_digest(source.data(), source.size());
  }

  std::vector<std::byte> aes_128_ecb_encrypt(const std::vector<std::byte> &plaintext, const std::vector<std::byte> &key) {
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> context(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    EXPECT_NE(context, nullptr);
    const std::vector<unsigned char> unsignedKey = to_unsigned_bytes(key.data(), key.size());
    const std::vector<unsigned char> unsignedPlaintext = to_unsigned_bytes(plaintext.data(), plaintext.size());
    EXPECT_EQ(EVP_EncryptInit_ex(context.get(), EVP_aes_128_ecb(), nullptr, unsignedKey.data(), nullptr), 1);
    EXPECT_EQ(EVP_CIPHER_CTX_set_padding(context.get(), 0), 1);

    std::vector<unsigned char> ciphertext(plaintext.size() + 16U);
    int ciphertextSize = 0;
    EXPECT_EQ(EVP_EncryptUpdate(context.get(), ciphertext.data(), &ciphertextSize, unsignedPlaintext.data(), static_cast<int>(unsignedPlaintext.size())), 1);
    ciphertext.resize(static_cast<std::size_t>(ciphertextSize));
    return to_std_bytes(ciphertext.data(), ciphertext.size());
  }

  std::string sign_sha256_hex(const std::vector<std::byte> &data, std::string_view privateKeyPem) {
    std::unique_ptr<BIO, BioDeleter> bio(BIO_new_mem_buf(privateKeyPem.data(), static_cast<int>(privateKeyPem.size())));
    EXPECT_NE(bio, nullptr);
    std::unique_ptr<EVP_PKEY, PkeyDeleter> privateKey(PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr));
    EXPECT_NE(privateKey, nullptr);

    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    EXPECT_NE(context, nullptr);
    EXPECT_EQ(EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, privateKey.get()), 1);
    const std::vector<unsigned char> unsignedData = to_unsigned_bytes(data.data(), data.size());
    EXPECT_EQ(EVP_DigestSignUpdate(context.get(), unsignedData.data(), unsignedData.size()), 1);

    std::size_t signatureSize = 0U;
    EXPECT_EQ(EVP_DigestSignFinal(context.get(), nullptr, &signatureSize), 1);
    std::vector<unsigned char> signature(signatureSize);
    EXPECT_EQ(EVP_DigestSignFinal(context.get(), signature.data(), &signatureSize), 1);
    signature.resize(signatureSize);
    return hex_encode_bytes(reinterpret_cast<const std::byte *>(signature.data()), signature.size());
  }

  std::vector<std::byte> filled_bytes(std::size_t size, std::byte value) {
    return std::vector<std::byte>(size, value);
  }

  std::vector<std::byte> sequential_bytes(std::size_t size) {
    std::vector<std::byte> bytes(size);
    for (std::size_t index = 0; index < size; ++index) {
      bytes[index] = static_cast<std::byte>(index + 1U);
    }
    return bytes;
  }

  std::string make_server_info_xml(
    bool paired,
    uint16_t httpPort,
    uint16_t httpsPort,
    std::string_view hostName = "Scripted Host",
    std::string_view uuid = "scripted-host",
    int serverCodecModeSupport = SCM_H264,
    std::string_view gfeVersion = "99.0.0"
  ) {
    return "<root status_code=\"200\"><hostname>" + std::string(hostName) + "</hostname><appversion>7.1.0.0</appversion><GfeVersion>" + std::string(gfeVersion) + "</GfeVersion><ServerCodecModeSupport>" +
           std::to_string(serverCodecModeSupport) + "</ServerCodecModeSupport><uuid>" + std::string(uuid) + "</uuid><LocalIP>" +
           std::string(test_support::kTestIpv4Addresses[test_support::kIpServerLocal]) + "</LocalIP><ExternalIP>" + std::string(test_support::kTestIpv4Addresses[test_support::kIpServerExternal]) +
           "</ExternalIP><ExternalPort>" + std::to_string(httpPort) + "</ExternalPort><HttpsPort>" + std::to_string(httpsPort) + "</HttpsPort><PairStatus>" + (paired ? "1" : "0") + "</PairStatus></root>";
  }

  // Xbox uses lwIP sockets and its OpenSSL package omits the listener BIO APIs.
#ifndef OPENSSL_NO_SOCK
  using LoopbackClock = std::chrono::steady_clock;
  using BioChain = std::unique_ptr<BIO, decltype(&BIO_free_all)>;
  using TlsContext = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>;

  /** @brief Run host queries against a test server on an ephemeral loopback port. */
  class HostPairingLoopbackTest: public ::testing::Test {
  protected:
    /** @brief Bind a nonblocking listener and record its assigned port. */
    void SetUp() override {
      listener_.reset(BIO_new_accept("127.0.0.1:0"));
      ASSERT_NE(listener_, nullptr);
      ASSERT_EQ(BIO_set_nbio_accept(listener_.get(), 1), 1);
      ASSERT_EQ(BIO_set_nbio(listener_.get(), 1), 1);
      ASSERT_EQ(BIO_do_accept(listener_.get()), 1);
      const auto *portText = BIO_get_accept_port(listener_.get());
      ASSERT_NE(portText, nullptr);
      port_ = static_cast<uint16_t>(std::stoi(portText));
      ASSERT_NE(port_, 0U);
    }

    /**
     * @brief Borrow the bound listener.
     * @return Listener for plain HTTP and TLS requests.
     */
    BIO &loopback_listener() const {
      return *listener_;
    }

    /**
     * @brief Get the port assigned to the listener.
     * @return Ephemeral TCP port for loopback requests.
     */
    uint16_t loopback_port() const {
      return port_;
    }

  private:
    std::unique_ptr<BIO, BioDeleter> listener_;  ///< Owned server listener.
    uint16_t port_ = 0;  ///< Bound server port.
  };

  /**
   * @brief Load TLS server credentials for loopback requests.
   * @param identity PEM certificate and key to present to the client.
   * @return The server context, or an empty context if the credentials could not be loaded.
   */
  TlsContext make_loopback_tls_context(const network::PairingIdentity &identity) {
    TlsContext context(SSL_CTX_new(TLS_server_method()), &SSL_CTX_free);
    if (context == nullptr) {
      return {nullptr, &SSL_CTX_free};
    }
    const std::unique_ptr<BIO, BioDeleter> certificateInput(BIO_new_mem_buf(identity.certificatePem.data(), static_cast<int>(identity.certificatePem.size())));
    const std::unique_ptr<BIO, BioDeleter> keyInput(BIO_new_mem_buf(identity.privateKeyPem.data(), static_cast<int>(identity.privateKeyPem.size())));
    if (certificateInput == nullptr || keyInput == nullptr) {
      return {nullptr, &SSL_CTX_free};
    }
    if (const std::unique_ptr<X509, decltype(&X509_free)> certificate(PEM_read_bio_X509(certificateInput.get(), nullptr, nullptr, nullptr), &X509_free); certificate == nullptr || SSL_CTX_use_certificate(context.get(), certificate.get()) != 1) {
      return {nullptr, &SSL_CTX_free};
    }
    if (const std::unique_ptr<EVP_PKEY, PkeyDeleter> key(PEM_read_bio_PrivateKey(keyInput.get(), nullptr, nullptr, nullptr)); key == nullptr || SSL_CTX_use_PrivateKey(context.get(), key.get()) != 1) {
      return {nullptr, &SSL_CTX_free};
    }
    SSL_CTX_set_quiet_shutdown(context.get(), 1);
    return context;
  }

  /**
   * @brief Retry a nonblocking test-host BIO operation until it progresses or times out.
   * @param bio BIO that records whether the operation is retryable.
   * @param deadline Test-host watchdog deadline.
   * @param operation Read, write, or accept operation to retry.
   * @tparam Operation Callable returning a BIO operation result.
   * @return The most recent result from the BIO operation.
   */
  template<typename Operation>
  int retry_loopback_io(const BIO &bio, LoopbackClock::time_point deadline, Operation operation) {
    int result = operation();
    while (result <= 0 && BIO_should_retry(&bio) && LoopbackClock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      result = operation();
    }
    return result;
  }

  /**
   * @brief Accept a test-host HTTP connection, optionally wrapping it in TLS.
   * @param listener Bound BIO that accepts the incoming client.
   * @param tlsContext Optional TLS server credentials.
   * @param deadline Test-host watchdog deadline.
   * @return Owned connection BIO chain, or an empty chain on failure.
   */
  BioChain accept_loopback_request(BIO &listener, SSL_CTX *tlsContext, LoopbackClock::time_point deadline) {
    BioChain connection(nullptr, &BIO_free_all);
    if (retry_loopback_io(listener, deadline, [&listener] {
          return static_cast<int>(BIO_do_accept(&listener));
        }) <= 0) {
      return connection;
    }
    connection.reset(BIO_pop(&listener));
    if (tlsContext == nullptr || connection == nullptr) {
      return connection;
    }

    BioChain tls(BIO_new_ssl(tlsContext, 0), &BIO_free_all);
    if (tls != nullptr) {
      BIO_push(tls.get(), connection.release());
    }
    return tls;
  }

  /**
   * @brief Read through the end of a test-host HTTP request's headers.
   * @param connection Socket or TLS BIO carrying the request.
   * @param deadline Test-host watchdog deadline.
   * @return The request headers, or an empty string on failure.
   */
  std::string read_loopback_request(BIO &connection, LoopbackClock::time_point deadline) {
    std::array<char, 1024> buffer {};
    std::string received;
    while (received.find("\r\n\r\n") == std::string::npos) {
      const int count = retry_loopback_io(connection, deadline, [&connection, &buffer] {
        return BIO_read(&connection, buffer.data(), static_cast<int>(buffer.size()));
      });
      if (count <= 0) {
        return {};
      }
      received.append(buffer.data(), static_cast<std::size_t>(count));
    }
    return received;
  }

  /**
   * @brief Accept one test-host request and send the specified response bytes.
   * @param listener Bound BIO that accepts the incoming client.
   * @param tls Optional TLS server credentials.
   * @param deadline Test-host watchdog deadline.
   * @param expectedPath Expected prefix of the HTTP request line.
   * @param response Complete response or initial response fragment to send.
   * @return The open connection after sending the response, or an empty chain on failure.
   */
  BioChain serve_loopback_request(BIO &listener, SSL_CTX *tls, LoopbackClock::time_point deadline, std::string_view expectedPath, std::string_view response) {
    auto connection = accept_loopback_request(listener, tls, deadline);
    if (connection == nullptr || read_loopback_request(*connection, deadline).find(expectedPath) != 0U) {
      return {nullptr, &BIO_free_all};
    }

    if (const auto responseSize = static_cast<int>(response.size()); retry_loopback_io(*connection, deadline, [bio = connection.get(), response, responseSize] {
                                                                       return BIO_write(bio, response.data(), responseSize);
                                                                     }) != responseSize) {
      connection.reset();
    }
    return connection;
  }

  /**
   * @brief Serve host discovery and hold the launch response open until the client exits.
   * @param listener Bound BIO that accepts the incoming client.
   * @param tls TLS server credentials for authenticated requests.
   * @param serverInfo HTTP response returned for the plain and encrypted server-info queries.
   * @param cancelRequested Flag set after writing a fragment of the launch response.
   * @param clientFinished Flag set after the client returns from launch.
   * @return True when the client returns before the test host closes the launch connection.
   */
  bool serve_cancellable_launch(BIO &listener, SSL_CTX &tls, std::string_view serverInfo, std::atomic<bool> &cancelRequested, const std::atomic<bool> &clientFinished) {
    using namespace std::chrono_literals;

    const auto deadline = LoopbackClock::now() + 5s;
    if (!serve_loopback_request(listener, nullptr, deadline, "GET /serverinfo?", serverInfo) || !serve_loopback_request(listener, &tls, deadline, "GET /serverinfo?", serverInfo)) {
      return false;
    }

    constexpr std::string_view partialResponse = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n<root>";
    if (const auto launchConnection = serve_loopback_request(listener, &tls, deadline, "GET /launch?", partialResponse); launchConnection != nullptr) {
      // Give the client time to enter its next TLS read. Keep the connection
      // alive through the watchdog to distinguish cancellation from EOF.
      std::this_thread::sleep_for(100ms);
      cancelRequested.store(true);
      const auto closeDeadline = LoopbackClock::now() + 2s;
      while (!clientFinished.load() && LoopbackClock::now() < closeDeadline) {
        std::this_thread::sleep_for(5ms);
      }
      return clientFinished.load();
    }
    return false;
  }
#endif

  std::string make_pair_phase_response(std::string_view pairedValue, std::string_view tagName = {}, std::string_view tagValue = {}) {
    std::string response = "<root><paired>" + std::string(pairedValue) + "</paired>";
    if (!tagName.empty()) {
      response += "<" + std::string(tagName) + ">" + std::string(tagValue) + "</" + std::string(tagName) + ">";
    }
    response += "</root>";
    return response;
  }

  bool fail_unexpected_pairing_request(std::string *errorMessage) {
    if (errorMessage != nullptr) {
      *errorMessage = "Unexpected extra pairing request";
    }
    ADD_FAILURE() << "Unexpected extra pairing request";
    return false;
  }

  bool handle_short_challenge_pairing_request(
    std::size_t *callCount,
    std::string *saltHex,
    std::string_view pin,
    const network::PairingIdentity &serverIdentity,
    const HostPairingHttpTestRequest &request,
    HostPairingHttpTestResponse *response
  ) {
    switch ((*callCount)++) {
      case 0U:
        response->statusCode = 200;
        response->body = make_server_info_xml(false, 47989U, 47990U, "Pair Host", "pair-host");
        return true;
      case 1U:
        EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "phrase"), "getservercert");
        *saltHex = extract_query_parameter(request.pathAndQuery, "salt");
        response->statusCode = 200;
        response->body = make_pair_phase_response("1", "plaincert", hex_encode_text(serverIdentity.certificatePem));
        return true;
      case 2U:
        {
          const std::vector<std::byte> aesKey = derive_pairing_aes_key(*saltHex, pin);
          const std::vector<std::byte> shortPlaintext = filled_bytes(16U, std::byte {0x2A});
          const std::vector<std::byte> encryptedResponse = aes_128_ecb_encrypt(shortPlaintext, aesKey);
          response->statusCode = 200;
          response->body = make_pair_phase_response("1", "challengeresponse", hex_encode_bytes(encryptedResponse.data(), encryptedResponse.size()));
          return true;
        }
      default:
        return fail_unexpected_pairing_request(nullptr);
    }
  }

  struct SuccessfulPairingScriptContext {
    std::size_t *callCount;
    std::string *saltHex;
    std::string_view pin;
    const network::PairingIdentity &clientIdentity;
    const network::PairingIdentity &serverIdentity;
  };

  bool handle_successful_pairing_request(
    const SuccessfulPairingScriptContext &contextData,
    const HostPairingHttpTestRequest &request,
    HostPairingHttpTestResponse *response,
    std::string *errorMessage
  ) {
    switch ((*contextData.callCount)++) {
      case 0U:
        EXPECT_FALSE(request.useTls);
        EXPECT_NE(request.pathAndQuery.find("/serverinfo?uniqueid=" + contextData.clientIdentity.uniqueId), std::string::npos);
        response->statusCode = 200;
        response->body = make_server_info_xml(false, 47989U, 47990U, "Pair Host", "pair-host");
        return true;
      case 1U:
        EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "phrase"), "getservercert");
        EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "clientcert"), hex_encode_text(contextData.clientIdentity.certificatePem));
        *contextData.saltHex = extract_query_parameter(request.pathAndQuery, "salt");
        response->statusCode = 200;
        response->body = make_pair_phase_response("1", "plaincert", hex_encode_text(contextData.serverIdentity.certificatePem));
        return true;
      case 2U:
        {
          const std::vector<std::byte> aesKey = derive_pairing_aes_key(*contextData.saltHex, contextData.pin);
          const std::vector<std::byte> challengePlaintext = sequential_bytes(48U);
          const std::vector<std::byte> encryptedResponse = aes_128_ecb_encrypt(challengePlaintext, aesKey);
          EXPECT_FALSE(extract_query_parameter(request.pathAndQuery, "clientchallenge").empty());
          response->statusCode = 200;
          response->body = make_pair_phase_response("1", "challengeresponse", hex_encode_bytes(encryptedResponse.data(), encryptedResponse.size()));
          return true;
        }
      case 3U:
        {
          const std::vector<std::byte> serverSecret = filled_bytes(16U, std::byte {0x5A});
          EXPECT_FALSE(extract_query_parameter(request.pathAndQuery, "serverchallengeresp").empty());
          response->statusCode = 200;
          response->body = make_pair_phase_response("1", "pairingsecret", hex_encode_bytes(serverSecret.data(), serverSecret.size()) + sign_sha256_hex(serverSecret, contextData.serverIdentity.privateKeyPem));
          return true;
        }
      case 4U:
        EXPECT_FALSE(extract_query_parameter(request.pathAndQuery, "clientpairingsecret").empty());
        response->statusCode = 200;
        response->body = make_pair_phase_response("1");
        return true;
      case 5U:
        EXPECT_TRUE(request.useTls);
        if (request.tlsClientIdentity == nullptr) {
          if (errorMessage != nullptr) {
            *errorMessage = "Expected a TLS client identity during pairchallenge";
          }
          ADD_FAILURE() << "Expected a TLS client identity during pairchallenge";
          return false;
        }
        EXPECT_EQ(request.tlsClientIdentity->uniqueId, contextData.clientIdentity.uniqueId);
        EXPECT_EQ(request.expectedTlsCertificatePem, contextData.serverIdentity.certificatePem);
        EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "phrase"), "pairchallenge");
        response->statusCode = 200;
        response->body = make_pair_phase_response("1");
        return true;
      default:
        return fail_unexpected_pairing_request(errorMessage);
    }
  }

  /** @brief Keep generated pairing identities compatible with GameStream hosts. */
  TEST(HostPairingTest, CreatesAValidClientIdentity) {
    std::string errorMessage;
    const network::PairingIdentity identity = network::create_pairing_identity(&errorMessage);

    EXPECT_TRUE(network::is_valid_pairing_identity(identity));
    EXPECT_TRUE(errorMessage.empty());
    EXPECT_EQ(identity.uniqueId.size(), 16U);
    EXPECT_NE(identity.certificatePem.find("BEGIN CERTIFICATE"), std::string::npos);
    EXPECT_NE(identity.privateKeyPem.find("BEGIN PRIVATE KEY"), std::string::npos);

    std::unique_ptr<BIO, BioDeleter> certificateBio(BIO_new_mem_buf(identity.certificatePem.data(), static_cast<int>(identity.certificatePem.size())));
    std::unique_ptr<BIO, BioDeleter> privateKeyBio(BIO_new_mem_buf(identity.privateKeyPem.data(), static_cast<int>(identity.privateKeyPem.size())));
    ASSERT_NE(certificateBio, nullptr);
    ASSERT_NE(privateKeyBio, nullptr);

    std::unique_ptr<X509, decltype(&X509_free)> certificate(PEM_read_bio_X509(certificateBio.get(), nullptr, nullptr, nullptr), &X509_free);
    std::unique_ptr<EVP_PKEY, PkeyDeleter> privateKey(PEM_read_bio_PrivateKey(privateKeyBio.get(), nullptr, nullptr, nullptr));
    ASSERT_NE(certificate, nullptr);
    ASSERT_NE(privateKey, nullptr);
    EXPECT_EQ(EVP_PKEY_is_a(privateKey.get(), "RSA"), 1);
    EXPECT_EQ(EVP_PKEY_get_bits(privateKey.get()), 2048);
    EXPECT_EQ(X509_check_private_key(certificate.get(), privateKey.get()), 1);
    EXPECT_EQ(X509_verify(certificate.get(), privateKey.get()), 1);
  }

  TEST(HostPairingTest, GeneratesSecureFourDigitPins) {
    for (int attempt = 0; attempt < 32; ++attempt) {
      std::string pin;
      std::string errorMessage;

      ASSERT_TRUE(network::generate_pairing_pin(&pin, &errorMessage)) << errorMessage;
      EXPECT_TRUE(errorMessage.empty());
      ASSERT_EQ(pin.size(), 4U);
      for (char character : pin) {
        EXPECT_GE(character, '0');
        EXPECT_LE(character, '9');
      }
    }
  }

  TEST(HostPairingTest, RequiresAnOutputBufferWhenGeneratingPins) {
    std::string errorMessage;

    EXPECT_FALSE(network::generate_pairing_pin(nullptr, &errorMessage));
    EXPECT_EQ(errorMessage, "A pairing PIN output buffer is required");
  }

  TEST(HostPairingTest, RejectsIncompletePairingIdentities) {
    EXPECT_FALSE(network::is_valid_pairing_identity({}));
    EXPECT_FALSE(network::is_valid_pairing_identity({"ABCDEF0123456789", "not a certificate", "not a key"}));
  }

  TEST(HostPairingTest, CancelledPairingReturnsImmediatelyBeforeStartingTheHandshake) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    std::atomic cancelRequested {true};
    const network::HostPairingResult result = network::pair_host({
                                                                   test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
                                                                   test_support::kTestPorts[test_support::kPortPairing],
                                                                   "1234",
                                                                   "Sunshine Client",
                                                                   identity,
                                                                 },
                                                                 &cancelRequested);

    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.alreadyPaired);
    EXPECT_EQ(result.message, "Pairing cancelled");
  }

  TEST(HostPairingTest, ParsesServerInfoResponsesForPairing) {
    const std::string xml =
      "<root status_code=\"200\">"
      "<hostname>Sunshine-PC</hostname>"
      "<appversion>7.1.431.0</appversion>"
      "<uuid>host-uuid-123</uuid>"
      "<LocalIP>" +
      std::string(test_support::kTestIpv4Addresses[test_support::kIpServerLocal]) +
      "</LocalIP>"
      "<ExternalIP>" +
      std::string(test_support::kTestIpv4Addresses[test_support::kIpServerExternal]) +
      "</ExternalIP>"
      "<LocalIP6>fe80::1234</LocalIP6>"
      "<MacAddress>00:11:22:33:44:55</MacAddress>"
      "<CurrentGame>42</CurrentGame>"
      "<ExternalPort>47989</ExternalPort>"
      "<HttpsPort>47990</HttpsPort>"
      "<PairStatus>1</PairStatus>"
      "</root>";

    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::parse_server_info_response(xml, test_support::kTestPorts[test_support::kPortPairing], &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_EQ(serverInfo.serverMajorVersion, 7);
    EXPECT_EQ(serverInfo.appVersion, "7.1.431.0");
    EXPECT_TRUE(serverInfo.gfeVersion.empty());
    EXPECT_EQ(serverInfo.httpPort, test_support::kTestPorts[test_support::kPortResolvedHttp]);
    EXPECT_EQ(serverInfo.httpsPort, test_support::kTestPorts[test_support::kPortResolvedHttps]);
    EXPECT_TRUE(serverInfo.paired);
    EXPECT_EQ(serverInfo.serverCodecModeSupport, SCM_H264);
    EXPECT_EQ(serverInfo.hostName, "Sunshine-PC");
    EXPECT_EQ(serverInfo.uuid, "host-uuid-123");
    EXPECT_EQ(serverInfo.activeAddress, test_support::kTestIpv4Addresses[test_support::kIpServerLocal]);
    EXPECT_EQ(serverInfo.localAddress, test_support::kTestIpv4Addresses[test_support::kIpServerLocal]);
    EXPECT_EQ(serverInfo.remoteAddress, test_support::kTestIpv4Addresses[test_support::kIpServerExternal]);
    EXPECT_EQ(serverInfo.ipv6Address, "fe80::1234");
    EXPECT_EQ(serverInfo.macAddress, "00:11:22:33:44:55");
    EXPECT_EQ(serverInfo.runningGameId, 42U);
  }

  TEST(HostPairingTest, RejectsServerInfoResponsesMissingRequiredFields) {
    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    EXPECT_FALSE(network::parse_server_info_response("<root><HttpsPort>47990</HttpsPort></root>", test_support::kTestPorts[test_support::kPortPairing], &serverInfo, &errorMessage));
    EXPECT_FALSE(errorMessage.empty());
  }

  TEST(HostPairingTest, ParsesAlternateServerInfoFieldNamesAndFallsBackToTheRequestedPort) {
    const std::string xml =
      "<root status_code=\"200\">"
      "<HostName>Bedroom PC</HostName>"
      "<appversion>8.2.0.0</appversion>"
      "<UniqueId>host-uuid-456</UniqueId>"
      "<localip>" +
      std::string(test_support::kTestIpv4Addresses[test_support::kIpLocalFallback]) +
      "</localip>"
      "<externalip>" +
      std::string(test_support::kTestIpv4Addresses[test_support::kIpExternalFallback]) +
      "</externalip>"
      "<IPv6>fe80::beef</IPv6>"
      "<mac>AA:BB:CC:DD:EE:FF</mac>"
      "<currentgame>invalid</currentgame>"
      "<HttpPort>bad</HttpPort>"
      "<HttpsPort>0</HttpsPort>"
      "<PairStatus>0</PairStatus>"
      "</root>";

    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::parse_server_info_response(xml, test_support::kTestPorts[test_support::kPortPairing], &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_EQ(serverInfo.serverMajorVersion, 8);
    EXPECT_EQ(serverInfo.appVersion, "8.2.0.0");
    EXPECT_EQ(serverInfo.httpPort, test_support::kTestPorts[test_support::kPortPairing]);
    EXPECT_EQ(serverInfo.httpsPort, 47990U);
    EXPECT_FALSE(serverInfo.paired);
    EXPECT_EQ(serverInfo.serverCodecModeSupport, SCM_H264);
    EXPECT_EQ(serverInfo.hostName, "Bedroom PC");
    EXPECT_EQ(serverInfo.uuid, "host-uuid-456");
    EXPECT_EQ(serverInfo.activeAddress, test_support::kTestIpv4Addresses[test_support::kIpLocalFallback]);
    EXPECT_EQ(serverInfo.localAddress, test_support::kTestIpv4Addresses[test_support::kIpLocalFallback]);
    EXPECT_EQ(serverInfo.remoteAddress, test_support::kTestIpv4Addresses[test_support::kIpExternalFallback]);
    EXPECT_EQ(serverInfo.ipv6Address, "fe80::beef");
    EXPECT_EQ(serverInfo.macAddress, "AA:BB:CC:DD:EE:FF");
    EXPECT_EQ(serverInfo.runningGameId, 0U);
  }

  TEST(HostPairingTest, PrefersRequestedAddressForFollowUpRequests) {
    const std::string xml =
      "<root status_code=\"200\">"
      "<hostname>Sunshine-PC</hostname>"
      "<appversion>7.1.431.0</appversion>"
      "<uuid>host-uuid-123</uuid>"
      "<LocalIP>" +
      std::string(test_support::kTestIpv4Addresses[test_support::kIpLoopback]) +
      "</LocalIP>"
      "<ExternalIP>" +
      std::string(test_support::kTestIpv4Addresses[test_support::kIpExternalFallback]) +
      "</ExternalIP>"
      "<HttpsPort>47990</HttpsPort>"
      "<PairStatus>1</PairStatus>"
      "</root>";

    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::parse_server_info_response(xml, test_support::kTestPorts[test_support::kPortPairing], &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_EQ(serverInfo.activeAddress, test_support::kTestIpv4Addresses[test_support::kIpLoopback]);
    EXPECT_EQ(
      network::resolve_reachable_address(test_support::kTestIpv4Addresses[test_support::kIpRuntimeDhcpGateway], serverInfo),
      test_support::kTestIpv4Addresses[test_support::kIpRuntimeDhcpGateway]
    );
  }

  TEST(HostPairingTest, ParsesServerCodecModeSupportAndGfeVersionWhenReported) {
    const std::string xml =
      "<root status_code=\"200\">"
      "<hostname>Codec Host</hostname>"
      "<appversion>7.2.0.0</appversion>"
      "<GfeVersion>Sunshine-2026.4.19</GfeVersion>"
      "<ServerCodecModeSupport>257</ServerCodecModeSupport>"
      "<HttpsPort>47990</HttpsPort>"
      "<PairStatus>1</PairStatus>"
      "</root>";

    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::parse_server_info_response(xml, test_support::kTestPorts[test_support::kPortPairing], &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_EQ(serverInfo.gfeVersion, "Sunshine-2026.4.19");
    EXPECT_EQ(serverInfo.serverCodecModeSupport, 257);
  }

  TEST(HostPairingTest, FallsBackToReportedAddressWhenRequestedAddressIsMissing) {
    network::HostPairingServerInfo serverInfo {};
    serverInfo.activeAddress = test_support::kTestIpv4Addresses[test_support::kIpExternalFallback];
    serverInfo.localAddress = test_support::kTestIpv4Addresses[test_support::kIpLocalFallback];
    serverInfo.remoteAddress = test_support::kTestIpv4Addresses[test_support::kIpServerExternalAlt];

    EXPECT_EQ(network::resolve_reachable_address({}, serverInfo), test_support::kTestIpv4Addresses[test_support::kIpExternalFallback]);
  }

  TEST(HostPairingTest, ParsesHostAppLists) {
    const std::string xml =
      "<root status_code=\"200\">"
      "<App><AppTitle>Steam</AppTitle><ID>101</ID><IsHdrSupported>1</IsHdrSupported></App>"
      "<App><AppTitle>Desktop</AppTitle><ID>102</ID><Hidden>0</Hidden></App>"
      "<App><AppTitle>Broken Entry</AppTitle><ID>oops</ID></App>"
      "</root>";

    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    ASSERT_TRUE(network::parse_app_list_response(xml, &apps, &errorMessage)) << errorMessage;
    ASSERT_EQ(apps.size(), 2U);
    EXPECT_EQ(apps[0].name, "Steam");
    EXPECT_EQ(apps[0].id, 101);
    EXPECT_TRUE(apps[0].hdrSupported);
    EXPECT_EQ(apps[1].name, "Desktop");
    EXPECT_EQ(apps[1].id, 102);
    EXPECT_FALSE(apps[1].hidden);
  }

  TEST(HostPairingTest, RejectsAppListsWithoutValidApps) {
    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    EXPECT_FALSE(network::parse_app_list_response("<root><App><AppTitle>Broken</AppTitle><ID>bad</ID></App></root>", &apps, &errorMessage));
    EXPECT_FALSE(errorMessage.empty());
  }

  TEST(HostPairingTest, ReportsExplicitHostStatusErrorsWhenAppEntriesAreMissing) {
    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    EXPECT_FALSE(network::parse_app_list_response("<root status_code=\"503\" status_message=\"Host is busy\"></root>", &apps, &errorMessage));
    EXPECT_EQ(errorMessage, "Host is busy");
  }

  TEST(HostPairingTest, ParsesAttributeBasedHostAppLists) {
    const std::string xml = R"(<root status_code="200"><App ID="201" AppTitle="Steam" IsHdrSupported="1" /><App appid="202" title="Desktop" hidden="0" /></root>)";

    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    ASSERT_TRUE(network::parse_app_list_response(xml, &apps, &errorMessage)) << errorMessage;
    ASSERT_EQ(apps.size(), 2U);
    EXPECT_EQ(apps[0].name, "Steam");
    EXPECT_EQ(apps[0].id, 201);
    EXPECT_TRUE(apps[0].hdrSupported);
    EXPECT_EQ(apps[1].name, "Desktop");
    EXPECT_EQ(apps[1].id, 202);
    EXPECT_FALSE(apps[1].hidden);
  }

  TEST(HostPairingTest, ParsesAlternateXmlGameElementsInAppLists) {
    const std::string xml = R"(<root status_code="200"><Game><Name>Steam</Name><ID>301</ID><Hidden>false</Hidden></Game><Game title="Desktop" id="302" IsHdrSupported="true" /></root>)";

    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    ASSERT_TRUE(network::parse_app_list_response(xml, &apps, &errorMessage)) << errorMessage;
    ASSERT_EQ(apps.size(), 2U);
    EXPECT_EQ(apps[0].name, "Steam");
    EXPECT_EQ(apps[0].id, 301);
    EXPECT_FALSE(apps[0].hidden);
    EXPECT_EQ(apps[1].name, "Desktop");
    EXPECT_EQ(apps[1].id, 302);
    EXPECT_TRUE(apps[1].hdrSupported);
  }

  TEST(HostPairingTest, ParsesProgramAndApplicationElementsWithAttributeFlags) {
    const std::string xml =
      R"(<root status_code="200"><Application Name="Big Picture" id="501" hidden="yes" HDRSupported="true" /><Application title="Desktop" appId="502" IsHidden="no" /></root>)";

    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    ASSERT_TRUE(network::parse_app_list_response(xml, &apps, &errorMessage)) << errorMessage;
    ASSERT_EQ(apps.size(), 2U);
    EXPECT_EQ(apps[0].name, "Big Picture");
    EXPECT_EQ(apps[0].id, 501);
    EXPECT_TRUE(apps[0].hdrSupported);
    EXPECT_TRUE(apps[0].hidden);
    EXPECT_EQ(apps[1].name, "Desktop");
    EXPECT_EQ(apps[1].id, 502);
    EXPECT_FALSE(apps[1].hidden);
  }

  TEST(HostPairingTest, RejectsNonXmlAppLists) {
    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    EXPECT_FALSE(network::parse_app_list_response(R"({"apps":[{"name":"Steam","id":401}]})", &apps, &errorMessage));
    EXPECT_NE(errorMessage.find("not XML"), std::string::npos);
  }

  TEST(HostPairingTest, HashesEquivalentAppListsStablyAndDetectsChanges) {
    const std::vector<network::HostAppEntry> baseline = {
      {"Steam", 101, true, false},
      {"Desktop", 102, false, false},
    };
    const std::vector<network::HostAppEntry> identical = {
      {"Steam", 101, true, false},
      {"Desktop", 102, false, false},
    };
    const std::vector<network::HostAppEntry> changed = {
      {"Steam", 101, true, false},
      {"Desktop", 102, false, true},
    };

    EXPECT_EQ(network::hash_app_list_entries(baseline), network::hash_app_list_entries(identical));
    EXPECT_NE(network::hash_app_list_entries(baseline), network::hash_app_list_entries(changed));
  }

  TEST(HostPairingTest, DetectsExplicitUnpairedClientErrors) {
    EXPECT_TRUE(network::error_indicates_unpaired_client("The host reports that this client is no longer paired. Pair the host again."));
    EXPECT_TRUE(network::error_indicates_unpaired_client("The client is not authorized. Certificate verification failed."));
    EXPECT_TRUE(network::error_indicates_unpaired_client("The host returned HTTP 401 while requesting /applist"));
    EXPECT_TRUE(network::error_indicates_unpaired_client("Request failed with HTTP 403 FORBIDDEN"));
    EXPECT_TRUE(network::error_indicates_unpaired_client("The client is UNAUTHORIZED to access this host"));
    EXPECT_FALSE(network::error_indicates_unpaired_client("Timed out while refreshing apps"));
  }

  TEST(HostPairingTest, ResolvesReachableAddressesInPriorityOrder) {
    network::HostPairingServerInfo serverInfo {};
    serverInfo.activeAddress = test_support::kTestIpv4Addresses[test_support::kIpServerExternalAlt];
    serverInfo.localAddress = test_support::kTestIpv4Addresses[test_support::kIpLocalFallback];
    serverInfo.remoteAddress = test_support::kTestIpv4Addresses[test_support::kIpExternalFallback];

    EXPECT_EQ(
      network::resolve_reachable_address(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], serverInfo),
      test_support::kTestIpv4Addresses[test_support::kIpLivingRoom]
    );

    EXPECT_EQ(network::resolve_reachable_address({}, serverInfo), test_support::kTestIpv4Addresses[test_support::kIpServerExternalAlt]);

    serverInfo.activeAddress.clear();
    EXPECT_EQ(network::resolve_reachable_address({}, serverInfo), test_support::kTestIpv4Addresses[test_support::kIpLocalFallback]);

    serverInfo.localAddress.clear();
    EXPECT_EQ(network::resolve_reachable_address({}, serverInfo), test_support::kTestIpv4Addresses[test_support::kIpExternalFallback]);

    serverInfo.remoteAddress.clear();
    EXPECT_TRUE(network::resolve_reachable_address({}, serverInfo).empty());
  }

#ifndef NXDK
  /**
   * @brief Exercise socket creation without the scripted transport or a listening server.
   */
  TEST(HostPairingTest, OpensSocketBeforeCheckingTheHostAddress) {
    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    EXPECT_FALSE(network::query_server_info("not-an-ip-address", 47989, nullptr, &serverInfo, &errorMessage));
    EXPECT_NE(errorMessage.find("Pairing requires a numeric IPv4 or IPv6 host address"), std::string::npos) << errorMessage;
  }
#endif

  /**
   * @brief Default and custom HTTP ports remain independent when a connection fails.
   */
  TEST(HostPairingTest, DoesNotProbeAnotherInstanceWhenTheSavedPortFails) {
    ScriptedHostPairingHttpHandler handler({
      {
        [](const HostPairingHttpTestRequest &request) {
          EXPECT_EQ(request.port, 37989U);
          EXPECT_FALSE(request.useTls);
          EXPECT_EQ(request.pathAndQuery, "/serverinfo?uniqueid=0123456789ABCDEF&uuid=11111111-2222-3333-4444-555555555555");
        },
        false,
        0,
        {},
        "custom instance offline",
      },
      {
        [](const HostPairingHttpTestRequest &request) {
          EXPECT_EQ(request.port, 47989U);
          EXPECT_FALSE(request.useTls);
        },
        true,
        200,
        make_server_info_xml(false, 47989U, 47984U, "Archer", "same-host"),
      },
      {
        [](const HostPairingHttpTestRequest &request) {
          EXPECT_EQ(request.port, 37989U);
          EXPECT_FALSE(request.useTls);
        },
        true,
        200,
        make_server_info_xml(false, 47989U, 37984U, "CLion", "same-host"),
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    const std::string address = test_support::kTestIpv4Addresses[test_support::kIpLivingRoom];
    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    EXPECT_FALSE(network::query_server_info(address, 37989, nullptr, &serverInfo, &errorMessage));
    EXPECT_NE(errorMessage.find("custom instance offline"), std::string::npos);
    EXPECT_TRUE(serverInfo.hostName.empty());
    ASSERT_TRUE(network::query_server_info(address, 0, nullptr, &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_EQ(serverInfo.hostName, "Archer");
    EXPECT_EQ(serverInfo.httpPort, 47989U);
    ASSERT_TRUE(network::query_server_info(address, 37989, nullptr, &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_EQ(serverInfo.hostName, "CLion");
    EXPECT_EQ(serverInfo.httpPort, 37989U);
    EXPECT_EQ(serverInfo.httpsPort, 37984U);
    EXPECT_TRUE(handler.all_consumed());
  }

  /** @brief Reject a failed pin check even when an IPv6 endpoint returns valid-looking HTTP metadata. */
  TEST(HostPairingTest, PinnedServerInfoRequiresVerifiedHttps) {
    const auto identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));
    const std::string pin(64, 'a');
    const std::string address = "fe80::20%4";
    bool acceptPin = false;
    ScopedHostPairingHttpTestHandler guard([&](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *error, const std::atomic<bool> *) {
      EXPECT_EQ(request.address, address);
      if (!request.useTls) {
        EXPECT_EQ(request.port, 37989U);
        *response = {200, make_server_info_xml(true, 37989U, 37984U, "Untrusted name", "untrusted")};
        return true;
      }
      EXPECT_EQ(request.port, 37984U);
      EXPECT_EQ(request.expectedTlsCertificatePem, pin);
      if (!acceptPin) {
        *error = "The host presented an unexpected TLS certificate";
        return false;
      }
      *response = {200, make_server_info_xml(true, 37989U, 37984U, "CLion", "known-instance"), pin};
      return true;
    });
    network::HostPairingServerInfo info {};
    std::string error;
    EXPECT_FALSE(network::query_server_info(address, 37989, &identity, &info, &error, pin));
    EXPECT_NE(error.find("unexpected TLS certificate"), std::string::npos);
    acceptPin = true;
    ASSERT_TRUE(network::query_server_info(address, 37989, &identity, &info, &error, pin));
    EXPECT_EQ(info.hostName, "CLion");
    EXPECT_EQ(info.serverCertificateFingerprint, pin);
    EXPECT_TRUE(info.pairingStatusCurrentClient);
  }

  TEST(HostPairingTest, QueriesAuthorizedServerInfoForTheCurrentClientWhenIdentityIsAvailable) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    ScriptedHostPairingHttpHandler handler({
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          EXPECT_FALSE(request.useTls);
          EXPECT_EQ(request.tlsClientIdentity, nullptr);
          EXPECT_NE(request.pathAndQuery.find("uniqueid=" + identity.uniqueId), std::string::npos);
        },
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U, "Base Host", "base-host"),
      },
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          ASSERT_NE(request.tlsClientIdentity, nullptr);
          EXPECT_TRUE(request.useTls);
          EXPECT_EQ(request.port, 47990U);
          EXPECT_EQ(request.tlsClientIdentity->uniqueId, identity.uniqueId);
        },
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U, "Authorized Host", "authorized-host"),
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::query_server_info(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], test_support::kTestPorts[test_support::kPortPairing], &identity, &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_TRUE(handler.all_consumed());
    EXPECT_TRUE(serverInfo.pairingStatusCurrentClientKnown);
    EXPECT_TRUE(serverInfo.pairingStatusCurrentClient);
    EXPECT_TRUE(serverInfo.paired);
    EXPECT_EQ(serverInfo.hostName, "Authorized Host");
    EXPECT_EQ(serverInfo.uuid, "authorized-host");
  }

  TEST(HostPairingTest, MarksTheCurrentClientUnpairedWhenAuthorizedServerInfoReturnsUnauthorized) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    ScriptedHostPairingHttpHandler handler({
      {
        {},
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U, "Base Host", "base-host"),
      },
      {
        {},
        true,
        401,
        "",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::query_server_info(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], test_support::kTestPorts[test_support::kPortPairing], &identity, &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_TRUE(serverInfo.pairingStatusCurrentClientKnown);
    EXPECT_FALSE(serverInfo.pairingStatusCurrentClient);
    EXPECT_FALSE(serverInfo.paired);
  }

  /** @brief Preserve the TLS peer fingerprint even when Sunshine denies the disabled client. */
  TEST(HostPairingTest, DisabledClientServerInfoRetainsTheHostCertificateFingerprint) {
    const auto identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));
    const std::string pin(64, 'a');
    ScopedHostPairingHttpTestHandler guard([&](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *) {
      if (request.useTls) {
        EXPECT_EQ(request.tlsClientIdentity, &identity);
        *response = {200, R"(<root status_code="401" status_message="The client is not authorized. Certificate verification failed."/>)", pin};
      } else {
        *response = {200, make_server_info_xml(true, 47989U, 47984U, "Archer", "archer")};
      }
      return true;
    });

    const std::string address = "fe80::20%4";
    network::HostPairingServerInfo info {};
    std::string error;
    ASSERT_TRUE(network::query_server_info(address, 0, &identity, &info, &error)) << error;
    EXPECT_EQ(info.uuid, "archer");
    EXPECT_EQ(info.serverCertificateFingerprint, pin);
    EXPECT_TRUE(info.pairingStatusCurrentClientKnown);
    EXPECT_FALSE(info.pairingStatusCurrentClient);
    EXPECT_FALSE(info.paired);

    ASSERT_TRUE(network::query_server_info(address, 0, &identity, &info, &error, pin)) << error;
    EXPECT_TRUE(info.uuid.empty());
    EXPECT_EQ(info.serverCertificateFingerprint, pin);
    EXPECT_TRUE(info.pairingStatusCurrentClientKnown);
    EXPECT_FALSE(info.pairingStatusCurrentClient);
    EXPECT_FALSE(info.paired);
  }

  TEST(HostPairingTest, LeavesCurrentClientPairingStatusUnknownWhenAuthorizedServerInfoCannotBeParsed) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    ScriptedHostPairingHttpHandler handler({
      {
        {},
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U, "Base Host", "base-host"),
      },
      {
        {},
        true,
        200,
        "<root><bad>response</bad></root>",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::query_server_info(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], test_support::kTestPorts[test_support::kPortPairing], &identity, &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_FALSE(serverInfo.pairingStatusCurrentClientKnown);
    EXPECT_TRUE(serverInfo.paired);
    EXPECT_EQ(serverInfo.hostName, "Base Host");
  }

  TEST(HostPairingTest, QueryAppListPropagatesServerInfoFailures) {
    ScopedHostPairingHttpTestHandler guard([](const HostPairingHttpTestRequest &, HostPairingHttpTestResponse *, std::string *errorMessage, const std::atomic<bool> *) {
      if (errorMessage != nullptr) {
        *errorMessage = "serverinfo unavailable";
      }
      return false;
    });

    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    EXPECT_FALSE(network::query_app_list(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], test_support::kTestPorts[test_support::kPortPairing], nullptr, &apps, nullptr, &errorMessage));
    EXPECT_NE(errorMessage.find("serverinfo unavailable"), std::string::npos);
  }

  /** @brief Give app startup its own timeout and encode the key ID in network byte order. */
  TEST(HostPairingTest, LaunchesANewStreamSessionWithAuthenticatedHttpsRequest) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    ScriptedHostPairingHttpHandler handler({
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          expect_unauthenticated_unique_id_request(request, identity, "/serverinfo");
          EXPECT_EQ(request.socketIoTimeoutMilliseconds, kDefaultPairingSocketTimeoutMilliseconds);
        },
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U, "Launch Host", "launch-host", SCM_H264 | SCM_HEVC, "Sunshine-2026.4.19"),
      },
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          expect_authenticated_unique_id_request(request, identity, "/serverinfo");
          EXPECT_EQ(request.socketIoTimeoutMilliseconds, kDefaultPairingSocketTimeoutMilliseconds);
        },
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U, "Launch Host", "launch-host", SCM_H264 | SCM_HEVC, "Sunshine-2026.4.19"),
      },
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          expect_authenticated_unique_id_request(request, identity, "/launch");
          EXPECT_EQ(request.socketIoTimeoutMilliseconds, kStreamStartSocketTimeoutMilliseconds);
          EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "appid"), "101");
          EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "mode"), "640x480x30");
          EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "localAudioPlayMode"), "1");
          EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "surroundAudioInfo"), std::to_string(SURROUNDAUDIOINFO_FROM_AUDIO_CONFIGURATION(AUDIO_CONFIGURATION_STEREO)));
          EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "rikey"), std::string(32U, '1'));
          EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "rikeyid"), "16909060");
        },
        true,
        200,
        "<root status_code=\"200\"><sessionUrl0>rtsp://10.0.0.2:48010</sessionUrl0><appversion>7.1.431.0</appversion><GfeVersion>Sunshine-2026.4.19</GfeVersion><ServerCodecModeSupport>257</ServerCodecModeSupport></root>",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    network::StreamLaunchResult result {};
    std::string errorMessage;

    ASSERT_TRUE(
      network::launch_or_resume_stream(
        test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
        test_support::kTestPorts[test_support::kPortPairing],
        identity,
        {
          101,
          640,
          480,
          30,
          AUDIO_CONFIGURATION_STEREO,
          true,
          6000,
          std::string(32U, '1'),
          "01020304" + std::string(24U, '2'),
        },
        &result,
        &errorMessage
      )
    ) << errorMessage;
    EXPECT_TRUE(handler.all_consumed());
    EXPECT_FALSE(result.resumedSession);
    EXPECT_EQ(result.rtspSessionUrl, "rtsp://10.0.0.2:48010");
    EXPECT_EQ(result.appVersion, "7.1.431.0");
    EXPECT_EQ(result.gfeVersion, "Sunshine-2026.4.19");
    EXPECT_EQ(result.serverCodecModeSupport, 257);
  }

  TEST(HostPairingTest, LaunchPreservesTheReachableRequestAddressForStreaming) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    ScriptedHostPairingHttpHandler handler({
      {
        {},
        true,
        200,
        std::string("<root status_code=\"200\"><hostname>Loopback Host</hostname><appversion>7.1.431.0</appversion><GfeVersion>Sunshine-2026.4.19</GfeVersion><ServerCodecModeSupport>257</ServerCodecModeSupport><LocalIP>127.0.0.1</LocalIP><ExternalIP>203.0.113.25</ExternalIP><HttpsPort>47990</HttpsPort><PairStatus>1</PairStatus></root>"),
      },
      {
        {},
        true,
        200,
        std::string("<root status_code=\"200\"><hostname>Loopback Host</hostname><appversion>7.1.431.0</appversion><GfeVersion>Sunshine-2026.4.19</GfeVersion><ServerCodecModeSupport>257</ServerCodecModeSupport><LocalIP>127.0.0.1</LocalIP><ExternalIP>203.0.113.25</ExternalIP><HttpsPort>47990</HttpsPort><PairStatus>1</PairStatus></root>"),
      },
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          expect_authenticated_unique_id_request(request, identity, "/launch");
          EXPECT_EQ(request.address, test_support::kTestIpv4Addresses[test_support::kIpLivingRoom]);
        },
        true,
        200,
        "<root status_code=\"200\"><sessionUrl0>rtsp://127.0.0.1:48010</sessionUrl0><appversion>7.1.431.0</appversion><GfeVersion>Sunshine-2026.4.19</GfeVersion><ServerCodecModeSupport>257</ServerCodecModeSupport></root>",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    network::StreamLaunchResult result {};
    std::string errorMessage;

    ASSERT_TRUE(
      network::launch_or_resume_stream(
        test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
        test_support::kTestPorts[test_support::kPortPairing],
        identity,
        {
          101,
          640,
          480,
          30,
          AUDIO_CONFIGURATION_STEREO,
          false,
          6000,
          std::string(32U, '1'),
          std::string(32U, '2'),
        },
        &result,
        &errorMessage
      )
    ) << errorMessage;

    EXPECT_TRUE(handler.all_consumed());
    EXPECT_EQ(result.serverInfo.localAddress, "127.0.0.1");
    EXPECT_EQ(result.serverInfo.activeAddress, test_support::kTestIpv4Addresses[test_support::kIpLivingRoom]);
    EXPECT_EQ(result.rtspSessionUrl, "rtsp://127.0.0.1:48010");
  }

  /** @brief Give resume time for encoder probes and preserve the sign bit of the key ID. */
  TEST(HostPairingTest, ResumesTheRunningSessionWhenTheRequestedAppIsAlreadyActive) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    const std::string serverInfoXml =
      "<root status_code=\"200\"><hostname>Resume Host</hostname><appversion>7.1.0.0</appversion><ServerCodecModeSupport>1</ServerCodecModeSupport><CurrentGame>101</CurrentGame><ExternalPort>47989</ExternalPort><HttpsPort>47990</HttpsPort><PairStatus>1</PairStatus></root>";

    ScriptedHostPairingHttpHandler handler({
      {
        {},
        true,
        200,
        serverInfoXml,
      },
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          EXPECT_TRUE(request.useTls);
          EXPECT_NE(request.pathAndQuery.find("/serverinfo?uniqueid=" + identity.uniqueId), std::string::npos);
        },
        true,
        200,
        serverInfoXml,
      },
      {
        [&identity](const HostPairingHttpTestRequest &request) {
          EXPECT_TRUE(request.useTls);
          EXPECT_NE(request.pathAndQuery.find("/resume?uniqueid=" + identity.uniqueId), std::string::npos);
          EXPECT_EQ(request.socketIoTimeoutMilliseconds, kStreamStartSocketTimeoutMilliseconds);
          EXPECT_TRUE(extract_query_parameter(request.pathAndQuery, "appid").empty());
          EXPECT_TRUE(extract_query_parameter(request.pathAndQuery, "mode").empty());
          EXPECT_EQ(extract_query_parameter(request.pathAndQuery, "rikeyid"), "-19088744");
        },
        true,
        200,
        "<root status_code=\"200\"><sessionUrl0>rtsp://10.0.0.2:48010</sessionUrl0><appversion>7.1.0.0</appversion></root>",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    network::StreamLaunchResult result {};
    std::string errorMessage;

    ASSERT_TRUE(
      network::launch_or_resume_stream(
        test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
        test_support::kTestPorts[test_support::kPortPairing],
        identity,
        {
          101,
          640,
          480,
          30,
          AUDIO_CONFIGURATION_STEREO,
          false,
          6000,
          std::string(32U, 'a'),
          "fedcba98" + std::string(24U, 'b'),
        },
        &result,
        &errorMessage
      )
    ) << errorMessage;
    EXPECT_TRUE(result.resumedSession);
    EXPECT_TRUE(handler.all_consumed());
  }

  /** @brief A successful launch response received after cancellation does not publish a session. */
  TEST(HostPairingTest, DiscardsLaunchResponseAfterCancellation) {
    const auto identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));
    std::atomic cancelRequested {false};
    const auto serverInfo = make_server_info_xml(true, 47989U, 47990U);
    const ScopedHostPairingHttpTestHandler handler([&cancelRequested, &serverInfo](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *cancellation) {
      EXPECT_EQ(cancellation, &cancelRequested);
      response->statusCode = 200;
      if (request.pathAndQuery.find("/serverinfo?") == 0U) {
        response->body = serverInfo;
        return true;
      }

      EXPECT_EQ(request.pathAndQuery.find("/launch?"), 0U);
      EXPECT_TRUE(request.useTls);
      cancelRequested.store(true);
      response->body = "<root status_code=\"200\"><gamesession>1</gamesession><sessionUrl0>rtspenc://127.0.0.1:48010</sessionUrl0></root>";
      return true;
    });

    network::StreamLaunchResult result {};
    std::string error;
    const network::StreamLaunchConfiguration configuration {101, 640, 480, 30, AUDIO_CONFIGURATION_STEREO, false, 6000, std::string(32, '1'), std::string(32, '2')};
    EXPECT_FALSE(network::launch_or_resume_stream("127.0.0.1", 47989, identity, configuration, &result, &error, {{}, &cancelRequested}));
    EXPECT_TRUE(cancelRequested.load());
    EXPECT_EQ(error, "Pairing cancelled");
    EXPECT_TRUE(result.rtspSessionUrl.empty());
  }

  /** @brief Cancelling the authorization query stops launch before a session request is sent. */
  TEST(HostPairingTest, CancelsStreamWhileAuthorizingWithHost) {
    const auto identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));
    std::atomic cancelRequested {false};
    int requests = 0;
    const auto serverInfo = make_server_info_xml(true, 47989U, 47990U);
    const ScopedHostPairingHttpTestHandler handler([&cancelRequested, &requests, &serverInfo](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *cancellation) {
      ++requests;
      EXPECT_EQ(cancellation, &cancelRequested);
      EXPECT_EQ(request.pathAndQuery.find("/serverinfo?"), 0U);
      EXPECT_EQ(request.useTls, requests == 2);
      if (request.useTls) {
        cancelRequested.store(true);
      }
      response->statusCode = 200;
      response->body = serverInfo;
      return true;
    });

    network::StreamLaunchResult result {};
    std::string error;
    const network::StreamLaunchConfiguration configuration {101, 640, 480, 30, AUDIO_CONFIGURATION_STEREO, false, 6000, std::string(32, '1'), std::string(32, '2')};
    EXPECT_FALSE(network::launch_or_resume_stream("127.0.0.1", 47989, identity, configuration, &result, &error, {{}, &cancelRequested}));
    EXPECT_EQ(requests, 2);
    EXPECT_EQ(error, "Pairing cancelled");
    EXPECT_TRUE(result.rtspSessionUrl.empty());
  }

#ifndef OPENSSL_NO_SOCK
  /** @brief Read a close-delimited HTTP response before querying the paired host over native TLS. */
  TEST_F(HostPairingLoopbackTest, AuthorizesAfterCloseDelimitedServerInfo) {
    using namespace std::chrono_literals;
    const auto identity = network::create_pairing_identity();
    const auto tlsContext = make_loopback_tls_context(identity);
    ASSERT_NE(tlsContext, nullptr);
    const auto port = loopback_port();
    const std::string plainResponse = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" + make_server_info_xml(false, port, port);
    const std::string body = make_server_info_xml(true, port, port, "Authorized host");
    const std::string tlsResponse = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    std::thread server([this, &plainResponse, &tlsContext, &tlsResponse] {
      const auto deadline = LoopbackClock::now() + 5s;
      if (!serve_loopback_request(loopback_listener(), nullptr, deadline, "GET /serverinfo?", plainResponse)) {
        return;
      }
      serve_loopback_request(loopback_listener(), tlsContext.get(), deadline, "GET /serverinfo?", tlsResponse);
    });
    network::HostPairingServerInfo serverInfo {};
    std::string error;
    const bool queried = network::query_server_info("127.0.0.1", port, &identity, &serverInfo, &error);
    server.join();
    EXPECT_TRUE(queried) << error;
    EXPECT_TRUE(serverInfo.paired);
    EXPECT_TRUE(serverInfo.pairingStatusCurrentClient);
    EXPECT_EQ(serverInfo.hostName, "Authorized host");
  }

  /** @brief A cancellable discovery request still times out when its peer stops sending bytes. */
  TEST_F(HostPairingLoopbackTest, ReportsTimeoutWhileReadingServerInfo) {
    using namespace std::chrono_literals;
    std::atomic clientFinished {false};
    bool finishedBeforeClose = false;
    std::thread server([this, &clientFinished, &finishedBeforeClose] {
      constexpr std::string_view partialResponse = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n<root>";
      if (const auto connection = serve_loopback_request(loopback_listener(), nullptr, LoopbackClock::now() + 5s, "GET /serverinfo?", partialResponse); connection != nullptr) {
        const auto closeDeadline = LoopbackClock::now() + 8s;
        while (!clientFinished.load() && LoopbackClock::now() < closeDeadline) {
          std::this_thread::sleep_for(5ms);
        }
        finishedBeforeClose = clientFinished.load();
      }
    });
    const std::atomic cancelRequested {false};
    network::HostPairingServerInfo serverInfo {};
    std::string error;
    const bool queried = network::query_server_info("127.0.0.1", loopback_port(), nullptr, &serverInfo, &error, {}, &cancelRequested);
    clientFinished.store(true);
    server.join();
    EXPECT_TRUE(finishedBeforeClose) << error;
    EXPECT_FALSE(queried);
    EXPECT_NE(error.find("Timed out while reading the host pairing response"), std::string::npos) << error;
    EXPECT_TRUE(serverInfo.hostName.empty());
  }

  /** @brief A cancelled launch returns while the TLS peer still holds its response open. */
  TEST_F(HostPairingLoopbackTest, CancelsLaunchWhileReadingAnIncompleteTlsResponse) {
    const auto identity = network::create_pairing_identity();
    const auto tlsContext = make_loopback_tls_context(identity);
    ASSERT_NE(tlsContext, nullptr);
    const auto port = loopback_port();
    const std::string body = make_server_info_xml(true, port, port);
    const std::string serverInfo = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;

    network::StreamLaunchResult result {};
    std::string error;
    const network::StreamLaunchConfiguration configuration {101, 640, 480, 30, AUDIO_CONFIGURATION_STEREO, false, 6000, std::string(32, '1'), std::string(32, '2')};
    std::atomic cancelRequested {false};
    std::atomic clientFinished {false};
    bool finishedBeforeClose = false;
    std::thread server([this, &tlsContext, &serverInfo, &cancelRequested, &clientFinished, &finishedBeforeClose] {
      finishedBeforeClose = serve_cancellable_launch(loopback_listener(), *tlsContext, serverInfo, cancelRequested, clientFinished);
    });
    const bool started = network::launch_or_resume_stream("127.0.0.1", port, identity, configuration, &result, &error, {{}, &cancelRequested});
    clientFinished.store(true);
    server.join();
    EXPECT_TRUE(finishedBeforeClose) << error;
    EXPECT_FALSE(started);
    EXPECT_EQ(error, "Pairing cancelled");
    EXPECT_TRUE(result.rtspSessionUrl.empty());
  }
#endif

  TEST(HostPairingTest, QueryAppListMapsUnauthorizedHttpResponsesToTheUnpairedMessage) {
    ScriptedHostPairingHttpHandler handler({
      {
        {},
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U),
      },
      {
        [](const HostPairingHttpTestRequest &request) {
          EXPECT_TRUE(request.useTls);
          EXPECT_NE(request.pathAndQuery.find("/applist?uniqueid=0123456789ABCDEF"), std::string::npos);
        },
        true,
        401,
        "",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    EXPECT_FALSE(network::query_app_list(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], test_support::kTestPorts[test_support::kPortPairing], nullptr, &apps, nullptr, &errorMessage));
    EXPECT_EQ(errorMessage, kUnpairedClientErrorMessage);
    EXPECT_TRUE(handler.all_consumed());
  }

  TEST(HostPairingTest, QueryAppListMapsUnauthorizedPayloadsToTheUnpairedMessage) {
    ScriptedHostPairingHttpHandler handler({
      {
        {},
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U),
      },
      {
        {},
        true,
        200,
        R"(<root status_code="403" status_message="unauthorized"></root>)",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    std::vector<network::HostAppEntry> apps;
    std::string errorMessage;

    EXPECT_FALSE(network::query_app_list(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], test_support::kTestPorts[test_support::kPortPairing], nullptr, &apps, nullptr, &errorMessage));
    EXPECT_EQ(errorMessage, kUnpairedClientErrorMessage);
  }

  TEST(HostPairingTest, QueryAppListReturnsAppsAndResolvedServerInfoOnSuccess) {
    ScriptedHostPairingHttpHandler handler({
      {
        {},
        true,
        200,
        make_server_info_xml(true, 47989U, 47990U, "Apps Host", "apps-host"),
      },
      {
        {},
        true,
        200,
        "<root status_code=\"200\"><App><AppTitle>Steam</AppTitle><ID>101</ID></App><App><AppTitle>Desktop</AppTitle><ID>102</ID><Hidden>1</Hidden></App></root>",
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    std::vector<network::HostAppEntry> apps;
    network::HostPairingServerInfo serverInfo {};
    std::string errorMessage;

    ASSERT_TRUE(network::query_app_list(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], test_support::kTestPorts[test_support::kPortPairing], nullptr, &apps, &serverInfo, &errorMessage)) << errorMessage;
    EXPECT_TRUE(handler.all_consumed());
    ASSERT_EQ(apps.size(), 2U);
    EXPECT_EQ(apps[0].name, "Steam");
    EXPECT_EQ(apps[1].name, "Desktop");
    EXPECT_TRUE(serverInfo.pairingStatusCurrentClient);
    EXPECT_EQ(serverInfo.hostName, "Apps Host");
    EXPECT_EQ(serverInfo.uuid, "apps-host");
  }

  TEST(HostPairingTest, QueryAppAssetRejectsInvalidRequestsBeforeStartingTransport) {
    std::vector<unsigned char> assetBytes;
    std::string errorMessage;

    EXPECT_FALSE(network::query_app_asset({}, 47990U, nullptr, 77, &assetBytes, &errorMessage));
    EXPECT_EQ(errorMessage, "The app-asset request requires a valid host address, port, and app ID");
  }

  TEST(HostPairingTest, QueryAppAssetFallsBackAcrossCandidatePathsUntilOneSucceeds) {
    std::vector<std::string> requestedPaths;
    ScriptedHostPairingHttpHandler handler({
      {
        [&requestedPaths](const HostPairingHttpTestRequest &request) {
          requestedPaths.push_back(request.pathAndQuery);
          EXPECT_TRUE(request.useTls);
          EXPECT_NE(request.pathAndQuery.find("AssetIdx=0"), std::string::npos);
        },
        true,
        200,
        "<root status_code=\"200\"></root>",
      },
      {
        [&requestedPaths](const HostPairingHttpTestRequest &request) {
          requestedPaths.push_back(request.pathAndQuery);
          EXPECT_TRUE(request.useTls);
        },
        true,
        200,
        std::string("\x89PNG", 4),
      },
    });
    ScopedHostPairingHttpTestHandler guard(make_host_pairing_http_test_handler(&handler));

    std::vector<unsigned char> assetBytes;
    std::string errorMessage;

    ASSERT_TRUE(network::query_app_asset(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], 47990U, nullptr, 77, &assetBytes, &errorMessage)) << errorMessage;
    EXPECT_TRUE(handler.all_consumed());
    ASSERT_EQ(requestedPaths.size(), 2U);
    EXPECT_FALSE(assetBytes.empty());
    EXPECT_EQ(assetBytes[0], 0x89U);
  }

  TEST(HostPairingTest, QueryAppAssetAggregatesAttemptFailuresWhenNoCandidateSucceeds) {
    std::size_t callCount = 0U;
    ScopedHostPairingHttpTestHandler guard([&callCount](const HostPairingHttpTestRequest &, HostPairingHttpTestResponse *, std::string *errorMessage, const std::atomic<bool> *) {
      ++callCount;
      if (errorMessage != nullptr) {
        *errorMessage = "network down";
      }
      return false;
    });

    std::vector<unsigned char> assetBytes;
    std::string errorMessage;

    EXPECT_FALSE(network::query_app_asset(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], 47990U, nullptr, 77, &assetBytes, &errorMessage));
    EXPECT_EQ(callCount, 6U);
    EXPECT_NE(errorMessage.find("Failed to fetch app artwork for app ID 77"), std::string::npos);
    EXPECT_NE(errorMessage.find("network down"), std::string::npos);
  }

  /**
   * @brief Artwork yields to stream startup without starting or retrying a request after cancellation.
   */
  TEST(HostPairingTest, QueryAppAssetStopsTryingPathsWhenCancelled) {
    std::atomic cancelled {false};
    std::size_t callCount = 0U;
    ScopedHostPairingHttpTestHandler guard([&](const HostPairingHttpTestRequest &, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *cancelRequested) {
      EXPECT_EQ(cancelRequested, &cancelled);
      ++callCount;
      cancelled.store(true);
      response->statusCode = 200;
      response->body = std::string("\x89PNG", 4);
      return true;
    });

    std::vector<unsigned char> assetBytes;
    std::string errorMessage;
    const auto &address = test_support::kTestIpv4Addresses[test_support::kIpLivingRoom];
    EXPECT_FALSE(network::query_app_asset(address, 47990U, nullptr, 77, &assetBytes, &errorMessage, {&cancelled, {}}));
    EXPECT_EQ(callCount, 1U);
    EXPECT_TRUE(assetBytes.empty());
    EXPECT_EQ(errorMessage, "App artwork download cancelled");

    EXPECT_FALSE(network::query_app_asset(address, 47990U, nullptr, 77, &assetBytes, &errorMessage, {&cancelled, {}}));
    EXPECT_EQ(callCount, 1U);
    EXPECT_TRUE(assetBytes.empty());
    EXPECT_EQ(errorMessage, "App artwork download cancelled");
  }

  TEST(HostPairingTest, PairHostRejectsInvalidRequestsBeforeStartingTransport) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    EXPECT_EQ(network::pair_host({{}, 47989U, "1234", "Sunshine Client", identity}).message, "Pairing requires a valid host address");
    EXPECT_EQ(network::pair_host({test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], 47989U, "123", "Sunshine Client", identity}).message, "Pairing requires a four-digit PIN");
    EXPECT_EQ(network::pair_host({test_support::kTestIpv4Addresses[test_support::kIpLivingRoom], 47989U, "1234", "Sunshine Client", {}}).message, "Client pairing identity is missing or invalid");
  }

  TEST(HostPairingTest, PairHostShortCircuitsWhenTheHostAlreadyReportsTheClientAsPaired) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    std::size_t callCount = 0U;
    ScopedHostPairingHttpTestHandler guard([&callCount](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *) {
      ++callCount;
      EXPECT_FALSE(request.useTls);
      response->statusCode = 200;
      response->body = make_server_info_xml(true, 47989U, 47990U, "Already Paired Host", "already-paired-host");
      return true;
    });

    const network::HostPairingResult result = network::pair_host({
      test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
      47989U,
      "1234",
      "Sunshine Client",
      identity,
    });

    EXPECT_EQ(callCount, 1U);
    EXPECT_TRUE(result.success);
    EXPECT_TRUE(result.alreadyPaired);
    EXPECT_EQ(result.message, "The host already reports this client as paired");
  }

  /**
   * @brief Verify the default Sunshine device name and the host's rejection of the first pairing request.
   */
  TEST(HostPairingTest, PairHostPreservesThePhaseOneRejectionMessage) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    std::size_t callCount = 0U;
    ScopedHostPairingHttpTestHandler guard([&callCount](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *) {
      if (callCount++ == 0U) {
        response->statusCode = 200;
        response->body = make_server_info_xml(false, 47989U, 47990U, "Pair Host", "pair-host");
        return true;
      }

      EXPECT_NE(request.pathAndQuery.find("&devicename=Sunshine&"), std::string::npos);
      EXPECT_NE(request.pathAndQuery.find("phrase=getservercert"), std::string::npos);
      response->statusCode = 200;
      response->body = make_pair_phase_response("0");
      return true;
    });

    const network::HostPairingResult result = network::pair_host({
      test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
      47989U,
      "1234",
      {},
      identity,
    });

    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.message, "Pairing failed during phase 1 (getservercert): The host rejected the initial pairing request");
  }

  TEST(HostPairingTest, PairHostUsesExtendedTimeoutForPinEntryResponse) {
    const network::PairingIdentity identity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(identity));

    std::size_t callCount = 0U;
    ScopedHostPairingHttpTestHandler guard([&callCount](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *) {
      if (callCount++ == 0U) {
        EXPECT_EQ(request.socketIoTimeoutMilliseconds, kDefaultPairingSocketTimeoutMilliseconds);
        response->statusCode = 200;
        response->body = make_server_info_xml(false, 47989U, 47990U, "Pair Host", "pair-host");
        return true;
      }

      EXPECT_NE(request.pathAndQuery.find("phrase=getservercert"), std::string::npos);
      EXPECT_EQ(request.socketIoTimeoutMilliseconds, kPinEntrySocketTimeoutMilliseconds);
      response->statusCode = 200;
      response->body = make_pair_phase_response("0");
      return true;
    });

    const network::HostPairingResult result = network::pair_host({
      test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
      47989U,
      "1234",
      "Sunshine Client",
      identity,
    });

    EXPECT_EQ(callCount, 2U);
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.message, "Pairing failed during phase 1 (getservercert): The host rejected the initial pairing request");
  }

  TEST(HostPairingTest, PairHostFailsWhenTheChallengeResponseIsTooShort) {
    const network::PairingIdentity clientIdentity = network::create_pairing_identity();
    const network::PairingIdentity serverIdentity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(clientIdentity));
    ASSERT_TRUE(network::is_valid_pairing_identity(serverIdentity));

    const std::string pin = "1234";
    std::size_t callCount = 0U;
    std::string saltHex;
    ScopedHostPairingHttpTestHandler guard([&](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *, const std::atomic<bool> *) {
      return handle_short_challenge_pairing_request(&callCount, &saltHex, pin, serverIdentity, request, response);
    });

    const network::HostPairingResult result = network::pair_host({
      test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
      47989U,
      pin,
      "Sunshine Client",
      clientIdentity,
    });

    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.message, "Pairing failed during phase 2 (client challenge): The host returned an incomplete challenge response during pairing");
  }

  TEST(HostPairingTest, PairHostCanCompleteAScriptedHandshakeSuccessfully) {
    const network::PairingIdentity clientIdentity = network::create_pairing_identity();
    const network::PairingIdentity serverIdentity = network::create_pairing_identity();
    ASSERT_TRUE(network::is_valid_pairing_identity(clientIdentity));
    ASSERT_TRUE(network::is_valid_pairing_identity(serverIdentity));

    const std::string pin = "1234";
    std::size_t callCount = 0U;
    std::string saltHex;
    const SuccessfulPairingScriptContext scriptContext {
      &callCount,
      &saltHex,
      pin,
      clientIdentity,
      serverIdentity,
    };
    ScopedHostPairingHttpTestHandler guard([&](const HostPairingHttpTestRequest &request, HostPairingHttpTestResponse *response, std::string *errorMessage, const std::atomic<bool> *) {
      return handle_successful_pairing_request(scriptContext, request, response, errorMessage);
    });

    const network::HostPairingResult result = network::pair_host({
      test_support::kTestIpv4Addresses[test_support::kIpLivingRoom],
      47989U,
      pin,
      "Sunshine Client",
      clientIdentity,
    });

    EXPECT_EQ(callCount, 6U);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.serverCertificateFingerprint.size(), 64U);
    EXPECT_FALSE(result.alreadyPaired);
    EXPECT_EQ(result.message, "Paired successfully with " + std::string(test_support::kTestIpv4Addresses[test_support::kIpLivingRoom]));
  }

}  // namespace
