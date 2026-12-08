#include "WaniKaniClient.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"

namespace {

struct Sink {
  uint8_t* out;
  size_t capacity;
  size_t len;
};

esp_err_t onHttpEvent(esp_http_client_event_t* event) {
  if (event->event_id == HTTP_EVENT_ON_DATA && event->user_data) {
    auto* sink = static_cast<Sink*>(event->user_data);
    const size_t n = std::min(sink->capacity - sink->len, static_cast<size_t>(event->data_len));
    memcpy(sink->out + sink->len, event->data, n);
    sink->len += n;
  }
  return ESP_OK;
}

}  // namespace

bool loadWaniKaniConfig(WaniKaniConfig& out, std::string& error) {
  std::string raw;
  if (!Storage.exists(WANIKANI_CONFIG_PATH) || !Storage.readFileToString("WK", WANIKANI_CONFIG_PATH, 2048, raw)) {
    error = "Missing /.crosspoint/wanikani.json";
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, raw) != DeserializationError::Ok) {
    error = "wanikani.json is not valid JSON";
    return false;
  }
  out.server = doc["server"] | "";
  out.key = doc["key"] | "";
  out.landscapeCcw = std::string(doc["landscape"] | "cw") == "ccw";
  while (!out.server.empty() && out.server.back() == '/') out.server.pop_back();
  if (out.server.empty() || out.key.empty()) {
    error = "wanikani.json needs \"server\" and \"key\"";
    return false;
  }
  return true;
}

WaniKaniClient::~WaniKaniClient() { close(); }

void WaniKaniClient::close() {
  if (handle) {
    esp_http_client_cleanup(static_cast<esp_http_client_handle_t>(handle));
    handle = nullptr;
  }
}

esp_err_t WaniKaniClient::post(const char* path, const void* body, const size_t bodyLen, const char* contentType,
                               uint8_t* out, const size_t capacity, size_t& outLen) {
  outLen = 0;
  const std::string url = cfg.server + path;
  Sink sink = {out, capacity, 0};
  esp_err_t result = ESP_FAIL;
  int status = 0;

  // Reuse the open connection. If it went stale, open a fresh one once.
  for (int attempt = 0; attempt < 2; attempt++) {
    if (!handle) {
      esp_http_client_config_t config = {};
      config.url = url.c_str();
      config.method = HTTP_METHOD_POST;
      config.timeout_ms = 30000;  // starting a session with many reviews is slow
      config.buffer_size = 4096;
      config.crt_bundle_attach = esp_crt_bundle_attach;
      config.keep_alive_enable = true;
      config.event_handler = onHttpEvent;
      config.user_agent = "CrossPoint-WaniKani/1.0";
      handle = esp_http_client_init(&config);
      if (!handle) return ESP_ERR_NO_MEM;
    }
    auto client = static_cast<esp_http_client_handle_t>(handle);
    sink.len = 0;
    esp_http_client_set_url(client, url.c_str());
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", contentType);
    esp_http_client_set_header(client, "X-Sticky-Key", cfg.key.c_str());
    esp_http_client_set_user_data(client, &sink);
    esp_http_client_set_post_field(client, static_cast<const char*>(body), static_cast<int>(bodyLen));
    result = esp_http_client_perform(client);
    if (result == ESP_OK) {
      status = esp_http_client_get_status_code(client);
      break;
    }
    LOG_ERR("WK", "Request failed (%s), reconnecting", esp_err_to_name(result));
    close();
  }
  if (result != ESP_OK) return result;
  if (status != 200) {
    LOG_ERR("WK", "HTTP %d from %s", status, url.c_str());
    return status == 401 ? ESP_ERR_INVALID_ARG : ESP_FAIL;
  }
  outLen = sink.len;
  return ESP_OK;
}
