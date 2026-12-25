// Cece OLED greeting: "Merry Christmas Hannah" dancing to Jingle Bells.
// Board: Seeed XIAO ESP32-S3 / Sense, USB powered. Adafruit 4741 (SSD1327)
// on D4/GPIO5 SDA and D5/GPIO6 SCL. DFRobot DFR0954 amplifier on D3/GPIO4 BCLK,
// D7/GPIO44 LRC, D6/GPIO43 DIN; its 5 V comes from the UBEC, not from USB.
// The melody (J. Pierpont, 1857) is public domain. Only the screen moves: no
// servo pulses are sent; the servo driver's outputs are switched off at boot.
#include <Arduino.h>
#include <Wire.h>
#include <ESP_I2S.h>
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

// Tune: MIDI note number (0 = rest) and length in half-beats.
struct Note { uint8_t midi, halves; };
constexpr Note SONG[] = {
  {76,2},{76,2},{76,4}, {76,2},{76,2},{76,4}, {76,2},{79,2},{72,3},{74,1}, {76,8},
  {77,2},{77,2},{77,3},{77,1}, {77,2},{76,2},{76,2},{76,1},{76,1}, {76,2},{74,2},{74,2},{76,2}, {74,4},{79,4},
  {76,2},{76,2},{76,4}, {76,2},{76,2},{76,4}, {76,2},{79,2},{72,3},{74,1}, {76,8},
  {77,2},{77,2},{77,3},{77,1}, {77,2},{76,2},{76,2},{76,1},{76,1}, {79,2},{79,2},{77,2},{74,2}, {72,8},
  {0,20}};
constexpr uint32_t SAMPLE_RATE = 16000;
constexpr int HALF_BEAT = SAMPLE_RATE * 3 / 20;  // 150 ms, 200 beats per minute
constexpr float VOLUME = 16384;                  // 50% of full scale (32767)
I2SClass speaker(I2S_NUM_1);
const char *volatile songState = "STARTING";

void songTask(void *) {
  speaker.setPins(4, 44, 43);
  if (!speaker.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    songState = "I2S_FAILED";
    vTaskDelete(nullptr);
  }
  int16_t block[256];
  for (;;) for (const Note &note : SONG) {
    const int total = note.halves * HALF_BEAT;
    const float step = note.midi ? 2 * PI * 440.0f * powf(2, (note.midi - 69) / 12.0f) / SAMPLE_RATE : 0;
    float phase = 0;
    songState = note.midi ? "SENDING" : "PAUSE";
    for (int done = 0; done < total;) {
      const int n = min(128, total - done);
      for (int i = 0; i < n; ++i) {
        const int at = done + i;
        // 5 ms attack, bell-like decay, then a 10 ms fade so notes never click.
        float level = min(1.0f, at / 80.0f) * expf(-2.5f * at / SAMPLE_RATE) * min(1.0f, (total - at) / 160.0f);
        const int16_t v = note.midi ? VOLUME * level * (0.8f * sinf(phase) + 0.2f * sinf(2 * phase)) : 0;
        block[2 * i] = block[2 * i + 1] = v;
        phase += step;
        if (phase > 2 * PI) phase -= 2 * PI;
      }
      if (speaker.write((const uint8_t *)block, n * 4) != size_t(n * 4)) songState = "WRITE_ERROR";
      done += n;
    }
  }
}

void setup() {
  Serial.begin(115200);
  Wire.begin(5, 6, 100000);
  Wire.setTimeOut(25);
  releaseServos();
  xTaskCreatePinnedToCore(songTask, "cece-song", 4096, nullptr, 3, nullptr, 0);
}

void loop() {
  if (!ready) startScreen();
  if (ready) dance();
  const uint32_t now = millis();
  if (now - lastReport >= 2000) {
    const bool answering = present(SCREEN_ADDRESS);
    Serial.printf("CECE_CHRISTMAS screen=%s frames_per_second=%.1f song=%s\n",
                  answering ? "OK" : "NOT_FOUND", frames * 1000.0f / (now - lastReport), songState);
    if (!answering) ready = false;  // start again if the cable is reseated
    frames = 0;
    lastReport = now;
  }
  delay(5);
}
