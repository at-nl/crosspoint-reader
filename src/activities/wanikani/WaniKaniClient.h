#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "esp_err.h"

// Fork-only: talks to the self-hosted WaniKani server (see WaniKaniActivity.h).
//
// Settings live on the SD card in /.crosspoint/wanikani.json:
//   {
//     "server": "https://sticky.example.com/wanikani",
//     "key": "<same value as STICKY_KEY on the server>",
//     "landscape": "cw"   // or "ccw" if the screen shows upside down
//   }
struct WaniKaniConfig {
  std::string server;
  std::string key;
  bool landscapeCcw = false;
};

constexpr char WANIKANI_CONFIG_PATH[] = "/.crosspoint/wanikani.json";

// Reads and checks the config file. On failure `error` says what is wrong.
bool loadWaniKaniConfig(WaniKaniConfig& out, std::string& error);

// HTTPS POSTs with the device key. Keeps one connection open between calls,
// so only the first request pays for the TLS handshake. Certificates are
// checked against ESP-IDF's built-in CA bundle.
class WaniKaniClient {
 public:
  WaniKaniClient() = default;
  ~WaniKaniClient();
  WaniKaniClient(const WaniKaniClient&) = delete;
  WaniKaniClient& operator=(const WaniKaniClient&) = delete;

  void configure(const WaniKaniConfig& config) { cfg = config; }

  // POSTs `body` to <server><path>. The reply goes into `out` (at most
  // `capacity` bytes). Returns ESP_OK and sets `outLen` on HTTP 200,
  // ESP_ERR_INVALID_ARG on HTTP 401 (wrong key), ESP_FAIL otherwise.
  esp_err_t post(const char* path, const void* body, size_t bodyLen, const char* contentType, uint8_t* out,
                 size_t capacity, size_t& outLen);

  // Closes the kept-open connection.
  void close();

 private:
  WaniKaniConfig cfg;
  void* handle = nullptr;  // esp_http_client_handle_t
};
