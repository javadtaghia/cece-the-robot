#pragma once
// SSD1327 128 x 128 screen at 0x3D, on the same I2C pins as the servo driver.
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1327.h>

constexpr uint8_t SCREEN_ADDRESS = 0x3D;
constexpr int LETTER_WIDTH = 6, LINE_HEIGHT = 10, LINES = 11;  // built-in small font, 21 letters a line
Adafruit_SSD1327 screen(128, 128, &Wire, -1, 400000, 100000);
std::atomic<bool> screenReady{false};

int letterWidth(char) { return LETTER_WIDTH; }

void drawLines(const std::vector<std::string> &lines, size_t first, int top) {
  for (size_t i = first; i < lines.size() && i < first + LINES; ++i) {
    screen.setCursor(0, top + int(i - first) * LINE_HEIGHT);
    screen.print(lines[i].c_str());
  }
}

void drawFace(Talk state, uint32_t frame) {
  const bool blink = state == Talk::Idle && frame % 12 == 0;
  for (int x : {40, 88}) {
    if (blink) screen.fillRect(x - 12, 46, 24, 4, SSD1327_WHITE);
    else {
      const int radius = state == Talk::Listening ? 16 : 13;
      screen.fillCircle(x, 48, radius, SSD1327_WHITE);
      const int side = state == Talk::Thinking ? (frame % 2 ? 6 : -6) : 0;
      screen.fillCircle(x + side, state == Talk::Thinking ? 42 : 48, 6, SSD1327_BLACK);
    }
  }
  for (int d = -20; d <= 20; ++d) screen.fillCircle(64 + d, 88 - d * d / 50, 1, SSD1327_WHITE);  // smile
}

void drawScreen(uint32_t frame) {
  const Talk state = talk;
  std::string body;
  String error;
  { Locked l(textLock); body = answerText; error = aiError; }
  screen.clearDisplay();
  screen.setTextColor(SSD1327_WHITE);
  screen.setTextWrap(false);
  const char *title = state == Talk::NoKey ? "No voice key saved" : state == Talk::Idle ? (handStart ? "Hold a hand near me" : "Start on phone page") :
    state == Talk::Connecting ? "One moment..." : state == Talk::Listening ? "I'm listening" :
    state == Talk::Thinking ? "Thinking..." : state == Talk::Speaking ? "Cece" : state == Talk::Walking ? "Walking" : "Problem";
  screen.setCursor(0, 0);
  screen.print(title);
  if (state == Talk::Walking || servoWalking) {
    const float cm = pathDistance();
    if (cm < PathGuard::FAR_CM) { screen.setCursor(80, 0); screen.printf("%4.0f cm", cm); }
  }
  if (state == Talk::Error) body = error.c_str();
  // The last answer stays up while Cece listens for the next question.
  const bool showText = !body.empty() && state != Talk::Idle && state != Talk::NoKey && state != Talk::Connecting && state != Talk::Thinking;
  if (showText) {
    const std::vector<std::string> lines = wrapText(body, 128, letterWidth);
    size_t first = 0;
    if (state != Talk::Error && lines.size() > size_t(LINES)) {
      // Keep the line being spoken in view. Words arrive ahead of the sound.
      const float queued = answerQueued, done = queued > 0 ? min(1.0f, answerPlayed / queued) : 1;
      const int spoken = int(done * lines.size());
      first = constrain(spoken - LINES / 2, 0, int(lines.size()) - LINES);
    }
    drawLines(lines, first, 18);
  } else drawFace(state, frame);
  screen.display();
}

void screenTask(void *) {
  uint32_t frame = 0;
  for (;; ++frame) {
    Wire.beginTransmission(SCREEN_ADDRESS);
    const bool answering = Wire.endTransmission() == 0;
    if (!answering) screenReady = false;
    else if (!screenReady) screenReady = screen.begin(SCREEN_ADDRESS, false);
    if (screenReady) drawScreen(frame);
    // The legs share these wires, so redraw rarely while they move.
    delay(servoWalking || servoActiveSocket ? 1000 : 300);
  }
}
void setupScreen() { xTaskCreatePinnedToCore(screenTask, "cece-screen", 8192, nullptr, 1, nullptr, 1); }
