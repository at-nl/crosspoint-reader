#pragma once

#include <cstdint>
#include <string>

#include "WaniKaniClient.h"
#include "activities/Activity.h"

// Fork-only: WaniKani reviews from a self-hosted server.
//
// The server draws every screen as an 800x480 1-bit picture. This screen shows
// it, and sends taps and buttons back as short text lines. While a question is
// showing, typed letters are drawn here (no network per key) and only the
// finished answer is sent when Enter is pressed.
//
// Reply from POST <server>/input:
//   byte 0: sound   (unused here for now)
//   byte 1: refresh 1 = clean refresh
//   byte 2: typing  1 = question showing; the keyboard is handled here
//   byte 3: reading 1 = reading question
//   byte 4: n       length of text for the answer box at the end
//   then 48000 bytes: 800x480, 1 bit per pixel, MSB first, 1 = white
//   then n bytes of text.
class WaniKaniActivity final : public Activity {
 public:
  explicit WaniKaniActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("WaniKani", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return true; }
  bool skipLoopDelay() override { return requestPending; }

 private:
  static constexpr size_t FRAME_BYTES = 800 * 480 / 8;
  static constexpr size_t HEADER_BYTES = 5;
  static constexpr size_t MAX_PREFILL = 64;
  static constexpr size_t REPLY_CAPACITY = HEADER_BYTES + FRAME_BYTES + MAX_PREFILL;
  static constexpr size_t MAX_ANSWER = 40;

  enum class State { Message, Frame };

  WaniKaniConfig config;
  WaniKaniClient client;
  State state = State::Message;
  std::string messageTitle;
  std::string messageDetail;

  uint8_t* frame = nullptr;  // last screen from the server
  uint8_t* reply = nullptr;  // receive buffer
  bool typing = false;
  bool fullRefreshNext = true;
  std::string answer;

  bool requestPending = false;
  std::string pendingBody;
  bool tearDownWifiOnExit = false;

  void showMessage(const char* title, const std::string& detail);
  void launchWifiSelection();
  void queueRequest(std::string body);
  void runRequest();
  void handleTypingInput();
  void handleScreenInput();
  void enterLandscape();
  void blitFrame() const;
  void drawAnswer() const;
};
