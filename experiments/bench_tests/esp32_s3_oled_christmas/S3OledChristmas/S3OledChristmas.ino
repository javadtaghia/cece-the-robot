// Cece OLED greeting: "Merry Christmas Hannah" with dancing letters.
// Board: Seeed XIAO ESP32-S3 / Sense, USB powered. Adafruit 4741 (SSD1327)
// on D4/GPIO5 SDA and D5/GPIO6 SCL. Only the screen moves: this sends no
// servo pulses, it just switches the servo driver's outputs off at boot.
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1327.h>

constexpr uint8_t SERVO_ADDRESS = 0x44, SCREEN_ADDRESS = 0x3D;
constexpr int BOUNCE = 6;  // pixels each letter travels up and down
struct Line { const char *text; int size, y; };
// Each row keeps BOUNCE pixels clear above and below, so rows never overlap.
constexpr Line LINES[] = {{"Merry", 3, 10}, {"Christmas", 2, 54}, {"Hannah", 3, 90}};
constexpr int ROWS = 3, MAX_LETTERS = 9;

Adafruit_SSD1327 display(128, 128, &Wire, -1, 400000, 100000);
int lastOffset[ROWS][MAX_LETTERS];
bool ready = false;
uint32_t frames = 0, lastReport = 0;

bool present(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

void releaseServos() {
  if (!present(SERVO_ADDRESS)) return;
  Wire.beginTransmission(SERVO_ADDRESS);
  Wire.write(0xFD);  // PCA9685 ALL_LED_OFF_H
  Wire.write(0x10);  // full-off bit: no PWM on any channel
  Wire.endTransmission();
}

void startScreen() {
  if (!present(SCREEN_ADDRESS) || !display.begin(SCREEN_ADDRESS)) return;
  display.clearDisplay();
  display.display();
  for (auto &row : lastOffset) for (int &offset : row) offset = 99;
  ready = true;
}

// Redraw and send only letters that moved; the screen holds everything else.
void dance() {
  const float t = millis() / 1000.0f;
  for (int r = 0; r < ROWS; ++r) {
    const Line &line = LINES[r];
    const int w = 6 * line.size, h = 8 * line.size, n = strlen(line.text);
    const int left = (128 - w * n) / 2;
    for (int i = 0; i < n; ++i) {
      const int offset = lroundf(BOUNCE * sinf(t * 5.0f + i * 0.8f + r * 1.5f));
      if (offset == lastOffset[r][i]) continue;
      lastOffset[r][i] = offset;
      const int x = left + i * w;
      display.fillRect(x, line.y - BOUNCE, w, h + 2 * BOUNCE, SSD1327_BLACK);
      display.drawChar(x, line.y + offset, line.text[i], SSD1327_WHITE, SSD1327_WHITE, line.size);
      display.display();
    }
  }
  ++frames;
}

void setup() {
  Serial.begin(115200);
  Wire.begin(5, 6, 100000);
  Wire.setTimeOut(25);
  releaseServos();
}

void loop() {
  if (!ready) startScreen();
  if (ready) dance();
  const uint32_t now = millis();
  if (now - lastReport >= 2000) {
    const bool answering = present(SCREEN_ADDRESS);
    Serial.printf("CECE_CHRISTMAS screen=%s frames_per_second=%.1f\n",
                  answering ? "OK" : "NOT_FOUND", frames * 1000.0f / (now - lastReport));
    if (!answering) ready = false;  // start again if the cable is reseated
    frames = 0;
    lastReport = now;
  }
  delay(5);
}
