// Cece speaker check: loud beeps, with the results shown on the OLED so it
// can be read while running on battery. Board: Seeed XIAO ESP32-S3 / Sense.
// DFRobot DFR0954: D3/GPIO4 BCLK, D7/GPIO44 LRC, D6/GPIO43 DIN.
// OLED on D4/D5 at 0x3D. Sends no servo pulses.
#include <Arduino.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1327.h>
#include "driver/gpio.h"

constexpr uint32_t SAMPLE_RATE = 16000;
constexpr float LEVEL = 8000;  // about 25% of full scale
constexpr int PINS[] = {4, 44, 43};
const char *const PIN_NAMES[] = {"D3 BCLK", "D7 LRC ", "D6 DIN "};
Adafruit_SSD1327 display(128, 128, &Wire, -1, 400000, 100000);
I2SClass speaker(I2S_NUM_1);
volatile bool started = false, beeping = false;
volatile uint32_t samplesSent = 0, writeErrors = 0;

void beepTask(void *) {
  speaker.setPins(PINS[0], PINS[1], PINS[2]);
  started = speaker.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  if (!started) vTaskDelete(nullptr);
  for (int pin : PINS) gpio_input_enable(gpio_num_t(pin));  // lets the pins be read back
  int16_t block[256];
  constexpr uint32_t PERIOD = SAMPLE_RATE * 3 / 2, ON = SAMPLE_RATE;  // 1 s on, 0.5 s off
  for (uint32_t n = 0;;) {
    for (int i = 0; i < 128; ++i, ++n) {
      const uint32_t at = n % PERIOD;
      const float fade = at < ON ? min(1.0f, min(at, ON - at) / 160.0f) : 0;
      const float hz = (n / PERIOD) % 2 ? 1500 : 1000;
      block[2 * i] = block[2 * i + 1] = LEVEL * fade * sinf(2 * PI * hz * (at % SAMPLE_RATE) / SAMPLE_RATE);
    }
    beeping = n % PERIOD < ON;
    if (speaker.write((const uint8_t *)block, sizeof(block)) == sizeof(block)) samplesSent += 128;
    else ++writeErrors;
  }
}

bool present(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

// A working signal is seen both high and low. Stuck means a short or no output.
bool toggles(int pin) {
  int high = 0;
  for (int i = 0; i < 4000; ++i) high += gpio_get_level(gpio_num_t(pin));
  return high > 0 && high < 4000;
}

void setup() {
  Serial.begin(115200);
  Wire.begin(5, 6, 100000);
  Wire.setTimeOut(25);
  if (present(0x44)) {  // servo driver: switch every output off
    Wire.beginTransmission(0x44); Wire.write(0xFD); Wire.write(0x10); Wire.endTransmission();
  }
  if (present(0x3D)) display.begin(0x3D);
  xTaskCreatePinnedToCore(beepTask, "cece-beep", 4096, nullptr, 3, nullptr, 0);
}

void loop() {
  static uint32_t before = 0, beforeMs = 0;
  delay(1500);
  const uint32_t now = millis(), sent = samplesSent;
  const uint32_t rate = (sent - before) * 1000ULL / (now - beforeMs);
  before = sent; beforeMs = now;
  for (int i = 0; i < 400 && !beeping; ++i) delay(2);  // DIN is quiet between beeps
  delay(100);
  char text[200];
  int used = snprintf(text, sizeof(text), "SPEAKER CHECK\n\nI2S start %s\nRate %lu\nErrors %lu\n\n",
                      started ? "OK" : "FAILED", (unsigned long)rate, (unsigned long)writeErrors);
  for (int i = 0; i < 3; ++i)
    used += snprintf(text + used, sizeof(text) - used, "%s %s\n", PIN_NAMES[i],
                     started && toggles(PINS[i]) ? "OK" : "STUCK");
  Serial.println(text);
  if (!present(0x3D)) return;
  display.clearDisplay();
  display.setTextColor(SSD1327_WHITE);
  display.setCursor(0, 0);
  display.print(text);
  display.display();
}
