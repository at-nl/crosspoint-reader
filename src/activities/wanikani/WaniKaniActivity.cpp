#include "WaniKaniActivity.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <cstdio>
#include <cstring>

#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "fontIds.h"

namespace {

// Must match ANSWER_BOX and the keyboard in the server's sticky.js.
constexpr int BOX_X = 16, BOX_Y = 234, BOX_W = 768, BOX_H = 46;
constexpr int KB_TOP = 288, ROW_H = 48;

// Which key of the server-drawn keyboard is at x, y (800x480 logical).
// 0 = none, '\b' = backspace, '\n' = Enter, otherwise the character.
char keyAt(const int x, const int y) {
  if (y < KB_TOP || y >= KB_TOP + 4 * ROW_H || x < 0 || x >= 800) return 0;
  const int row = (y - KB_TOP) / ROW_H;
  if (row == 0) return "qwertyuiop"[x / 80];
  if (row == 1) return (x >= 40 && x < 760) ? "asdfghjkl"[(x - 40) / 80] : 0;
  if (row == 2) {
    if (x >= 680) return '\b';
    return x >= 120 ? "zxcvbnm"[(x - 120) / 80] : 0;
  }
  if (x < 120) return '-';
  return x < 560 ? ' ' : '\n';
}

uint8_t reverseBits(uint8_t b) {
  b = static_cast<uint8_t>((b & 0xF0) >> 4 | (b & 0x0F) << 4);
  b = static_cast<uint8_t>((b & 0xCC) >> 2 | (b & 0x33) << 2);
  return static_cast<uint8_t>((b & 0xAA) >> 1 | (b & 0x55) << 1);
}

}  // namespace

void WaniKaniActivity::onEnter() {
  Activity::onEnter();
  frame = static_cast<uint8_t*>(heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM));
  reply = static_cast<uint8_t*>(heap_caps_malloc(REPLY_CAPACITY, MALLOC_CAP_SPIRAM));
  if (!frame || !reply) {
    showMessage("Out of memory", "");
    return;
  }

  std::string error;
  if (!loadWaniKaniConfig(config, error)) {
    showMessage("WaniKani setup needed", error);
    return;
  }
  client.configure(config);

  if (WiFi.status() == WL_CONNECTED) {
    queueRequest("");  // empty input = "show the current screen"
  } else {
    tearDownWifiOnExit = true;
    launchWifiSelection();
  }
  requestUpdate();
}

void WaniKaniActivity::onExit() {
  Activity::onExit();
  client.close();
  // Other screens expect the default orientation.
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  heap_caps_free(frame);
  heap_caps_free(reply);
  frame = nullptr;
  reply = nullptr;
  if (tearDownWifiOnExit && WiFi.getMode() != WIFI_MODE_NULL) {
    // Same as other Wi-Fi screens: disconnect, then restart to give the heap back.
    WiFi.disconnect(false);
    delay(30);
    silentRestart();
  }
}

void WaniKaniActivity::launchWifiSelection() {
  showMessage("Connecting to Wi-Fi", "");
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             finish();
                             return;
                           }
                           queueRequest("");
                         });
}

void WaniKaniActivity::showMessage(const char* title, const std::string& detail) {
  RenderLock lock(*this);
  state = State::Message;
  messageTitle = title;
  messageDetail = detail;
  fullRefreshNext = true;
}

void WaniKaniActivity::queueRequest(std::string body) {
  pendingBody = std::move(body);
  requestPending = true;
}

void WaniKaniActivity::enterLandscape() {
  renderer.setOrientation(config.landscapeCcw ? GfxRenderer::Orientation::LandscapeCounterClockwise
                                              : GfxRenderer::Orientation::LandscapeClockwise);
}

// Sends pendingBody to the server and takes the screen it returns.
void WaniKaniActivity::runRequest() {
  requestPending = false;
  size_t len = 0;
  const esp_err_t r =
      client.post("/input", pendingBody.data(), pendingBody.size(), "text/plain", reply, REPLY_CAPACITY, len);
  pendingBody.clear();

  if (r != ESP_OK || len < HEADER_BYTES + FRAME_BYTES || len != HEADER_BYTES + FRAME_BYTES + reply[4]) {
    LOG_ERR("WK", "Bad reply: err=%d len=%u", static_cast<int>(r), static_cast<unsigned>(len));
    showMessage("Can't reach the server",
                r == ESP_ERR_INVALID_ARG ? "Wrong key in wanikani.json" : "Press OK to try again");
    requestUpdate();
    return;
  }

  {
    RenderLock lock(*this);
    if (state != State::Frame) {
      enterLandscape();
      fullRefreshNext = true;
    }
    state = State::Frame;
    if (reply[1] == 1) fullRefreshNext = true;
    typing = reply[2] == 1;
    answer.assign(reinterpret_cast<const char*>(reply + HEADER_BYTES + FRAME_BYTES), reply[4]);
    memcpy(frame, reply + HEADER_BYTES, FRAME_BYTES);
  }
  requestUpdate();
}

void WaniKaniActivity::loop() {
  if (requestPending) {
    runRequest();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    activityManager.goHome(HomeMenuItem::WANIKANI);
    return;
  }

  if (state == State::Message) {
    int x = 0, y = 0;
    const bool retry = mappedInput.wasReleased(MappedInputManager::Button::Confirm) || mappedInput.wasScreenTapped(x, y);
    if (retry && frame && !config.server.empty()) {
      if (WiFi.status() == WL_CONNECTED) {
        showMessage("Loading...", "");
        requestUpdate();
        queueRequest("");
      } else {
        launchWifiSelection();
      }
    }
    return;
  }

  if (typing) {
    handleTypingInput();
  } else {
    handleScreenInput();
  }
}

// A question is showing: keys change the answer locally; Enter sends it.
void WaniKaniActivity::handleTypingInput() {
  char key = 0;
  int x = 0, y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    key = keyAt(x, y);
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    key = '\n';
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
             mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    key = '\b';
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Down) ||
             mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    RenderLock lock(*this);
    answer.clear();
    requestUpdate();
    return;
  }
  if (key == 0) return;

  if (key == '\n') {
    if (!answer.empty()) queueRequest("answer " + answer + "\n");
    return;
  }
  {
    RenderLock lock(*this);
    if (key == '\b') {
      if (!answer.empty()) answer.pop_back();
    } else if (answer.size() < MAX_ANSWER) {
      answer += key;
    }
  }
  requestUpdate();
}

// Any other screen: forward the tap or button to the server.
void WaniKaniActivity::handleScreenInput() {
  char line[32];
  int x = 0, y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    snprintf(line, sizeof(line), "tap %d %d\n", x, y);
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    snprintf(line, sizeof(line), "btn ok\n");
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Up)) {
    snprintf(line, sizeof(line), "btn up\n");
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    snprintf(line, sizeof(line), "btn down\n");
  } else {
    return;
  }
  queueRequest(line);
}

// Server frames are 800x480 in the panel's native layout and bit format, so
// LandscapeCounterClockwise is a straight copy and LandscapeClockwise (rotated
// 180 degrees) is a reversed copy with each byte's bits reversed.
void WaniKaniActivity::blitFrame() const {
  uint8_t* fb = renderer.getFrameBuffer();
  if (renderer.getOrientation() == GfxRenderer::Orientation::LandscapeCounterClockwise) {
    memcpy(fb, frame, FRAME_BYTES);
    return;
  }
  for (size_t i = 0; i < FRAME_BYTES; i++) fb[i] = reverseBits(frame[FRAME_BYTES - 1 - i]);
}

// Typed letters, drawn over the server's empty answer box.
void WaniKaniActivity::drawAnswer() const {
  if (answer.empty()) return;
  renderer.fillRect(BOX_X + 4, BOX_Y + 4, BOX_W - 8, BOX_H - 8, false);
  const char* text = answer.c_str();
  // Keep the end of a long answer visible.
  while (*text && renderer.getTextWidth(UI_12_FONT_ID, text) > BOX_W - 24) text++;
  const int width = renderer.getTextWidth(UI_12_FONT_ID, text);
  const int lineHeight = renderer.getLineHeight(UI_12_FONT_ID);
  renderer.drawText(UI_12_FONT_ID, BOX_X + (BOX_W - width) / 2, BOX_Y + (BOX_H - lineHeight) / 2, text);
}

void WaniKaniActivity::render(RenderLock&&) {
  const auto refresh = fullRefreshNext ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH;
  fullRefreshNext = false;

  if (state == State::Frame && frame) {
    blitFrame();
    if (typing) drawAnswer();
    renderer.displayBuffer(refresh);
    return;
  }

  renderer.clearScreen();
  const int midY = renderer.getScreenHeight() / 2;
  renderer.drawCenteredText(UI_12_FONT_ID, midY - 30, messageTitle.c_str(), true, EpdFontFamily::BOLD);
  if (!messageDetail.empty()) renderer.drawCenteredText(UI_10_FONT_ID, midY + 10, messageDetail.c_str());
  renderer.displayBuffer(refresh);
}
