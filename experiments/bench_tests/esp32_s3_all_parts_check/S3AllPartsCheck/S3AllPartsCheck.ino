// Cece all-parts check: ultrasound, screen, speaker, microphone and camera
// running together, with every result shown on the screen. No Wi-Fi, no walking:
// the servo driver's outputs are switched off at boot and no pulses are sent.
// Board: Seeed XIAO ESP32-S3 Sense, OPI PSRAM (its own camera and microphone).
// Screen (SSD1327): D4/GPIO5 SDA, D5/GPIO6 SCL. Amplifier: D3/GPIO4 BCLK,
// D7/GPIO44 LRC, D6/GPIO43 DIN. HC-SR04: D0/GPIO1 TRIG; ECHO reaches D1/GPIO2
// ONLY through the 2.2k / 3.3k divider. The amplifier and HC-SR04 need the
// UBEC's 5 V, so they work on battery and not on USB alone.
#include <Arduino.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1327.h>
#include "esp_camera.h"

constexpr uint8_t SERVO_ADDRESS = 0x44, SCREEN_ADDRESS = 0x3D;
constexpr int TRIG = 1, ECHO = 2;
constexpr uint32_t SAMPLE_RATE = 16000;
constexpr float VOLUME = 16384;  // 50% of full scale, the level confirmed on Cece
constexpr int CAM_W = 160, CAM_H = 120, VIEW_W = 128, VIEW_H = 96;

enum Range { OPEN_WIRE, NO_SENSOR, FAR, MEASURED };

Adafruit_SSD1327 display(128, 128, &Wire, -1, 400000, 100000);
I2SClass microphone(I2S_NUM_0), speaker(I2S_NUM_1);
bool screenReady = false, cameraReady = false;
volatile bool micReady = false, speakerReady = false;
volatile float beepHz = 500, playingHz = 500, micLevel = 0;  // next and current pitch
volatile uint32_t beepStarted = 0, beepHeard = 0;  // millis()
int cameraDark = 0, cameraBright = 0;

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

void startCamera() {
  if (!psramFound()) return;
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0; c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = 15; c.pin_d1 = 17; c.pin_d2 = 18; c.pin_d3 = 16;
  c.pin_d4 = 14; c.pin_d5 = 12; c.pin_d6 = 11; c.pin_d7 = 48;
  c.pin_xclk = 10; c.pin_pclk = 13; c.pin_vsync = 38; c.pin_href = 47;
  c.pin_sccb_sda = 40; c.pin_sccb_scl = 39;
  c.pin_pwdn = -1; c.pin_reset = -1; c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_GRAYSCALE; c.frame_size = FRAMESIZE_QQVGA;
  c.fb_count = 2; c.fb_location = CAMERA_FB_IN_PSRAM; c.grab_mode = CAMERA_GRAB_LATEST;
  if (esp_camera_init(&c) != ESP_OK) return;
  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor && sensor->id.PID == OV3660_PID) {
    sensor->set_vflip(sensor, 1);
    sensor->set_brightness(sensor, 1);
  }
  cameraReady = true;
}

// One 200 ms beep a second. Its pitch rises as something gets closer.
void speakerTask(void *) {
  speaker.setPins(4, 44, 43);
  speakerReady = speaker.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  if (!speakerReady) vTaskDelete(nullptr);
  constexpr int BLOCK = 128, ON = 25 * BLOCK, PERIOD = 125 * BLOCK;
  int16_t block[2 * BLOCK];
  float phase = 0, hz = 500;
  for (int at = 0;; at = (at + BLOCK) % PERIOD) {
    if (at == 0) { playingHz = hz = beepHz; phase = 0; beepStarted = millis(); }
    for (int i = 0; i < BLOCK; ++i) {
      const int n = at + i;
      const float fade = n < ON ? min(1.0f, min(n, ON - n) / 160.0f) : 0;
      block[2 * i] = block[2 * i + 1] = VOLUME * fade * sinf(phase);
      phase += 2 * PI * hz / SAMPLE_RATE;
      if (phase > 2 * PI) phase -= 2 * PI;
    }
    if (speaker.write((const uint8_t *)block, sizeof(block)) != sizeof(block)) speakerReady = false;
  }
}

// Measures loudness, and whether the sound is mostly Cece's own beep pitch.
void microphoneTask(void *) {
  microphone.setPinsPdmRx(42, 41);
  microphone.setTimeout(200);
  micReady = microphone.begin(I2S_MODE_PDM_RX, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
  if (!micReady) vTaskDelete(nullptr);
  constexpr int N = 512;
  static int16_t s[N];
  for (;;) {
    micReady = microphone.readBytes((char *)s, sizeof(s)) == sizeof(s);
    if (!micReady) { micLevel = 0; delay(100); continue; }
    float mean = 0, energy = 0, re = 0, im = 0;
    for (int16_t v : s) mean += v;
    mean /= N;
    const uint32_t age = millis() - beepStarted;
    const float hz = playingHz;
    for (int i = 0; i < N; ++i) {
      const float v = s[i] - mean, a = 2 * PI * hz * i / SAMPLE_RATE;
      energy += v * v; re += v * cosf(a); im += v * sinf(a);
    }
    const float rms = sqrtf(energy / N);
    const float share = energy > 0 ? 2 * (re * re + im * im) / (N * energy) : 0;
    micLevel = rms;
    if (speakerReady && age < 500 && rms > 60 && share > 0.4f) beepHeard = millis();
  }
}

// The 3.3k resistor holds D1 low against the chip's weak pull-up. If D1 floats
// high instead, D1 is not reaching that resistor, or the resistor not GND.
bool echoWireOpen() {
  pinMode(ECHO, INPUT_PULLUP);
  delay(3);
  const bool open = digitalRead(ECHO);
  pinMode(ECHO, INPUT_PULLDOWN);
  delay(1);
  return open;
}

Range measure(float &cm) {
  if (digitalRead(ECHO)) return FAR;  // still timing the previous pulse
  digitalWrite(TRIG, HIGH); delayMicroseconds(12); digitalWrite(TRIG, LOW);
  uint32_t t = micros();
  while (!digitalRead(ECHO)) if (micros() - t > 5000) return echoWireOpen() ? OPEN_WIRE : NO_SENSOR;
  t = micros();
  while (digitalRead(ECHO)) if (micros() - t > 24000) return FAR;  // beyond ~4 m
  cm = (micros() - t) / 58.0f;
  return MEASURED;
}

void drawCamera() {
  camera_fb_t *frame = cameraReady ? esp_camera_fb_get() : nullptr;
  if (!frame || frame->len < size_t(CAM_W * CAM_H)) {
    if (frame) esp_camera_fb_return(frame);
    cameraDark = cameraBright = 0;
    display.fillRect(0, 0, VIEW_W, VIEW_H, SSD1327_BLACK);
    display.setCursor(34, 44);
    display.print("NO CAMERA");
    return;
  }
  // Stretch the picture's own darkest..brightest range over the 16 greys.
  int low = 255, high = 0;
  for (size_t i = 0; i < size_t(CAM_W * CAM_H); i += 7) {
    low = min(low, int(frame->buf[i])); high = max(high, int(frame->buf[i]));
  }
  cameraDark = low; cameraBright = high;
  const int span = max(16, high - low);
  for (int y = 0; y < VIEW_H; ++y) for (int x = 0; x < VIEW_W; ++x) {
    const int v = frame->buf[(y * CAM_H / VIEW_H) * CAM_W + x * CAM_W / VIEW_W];
    display.drawPixel(x, y, constrain((v - low) * 15 / span, 0, 15));
  }
  esp_camera_fb_return(frame);
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG, OUTPUT); digitalWrite(TRIG, LOW);
  pinMode(ECHO, INPUT_PULLDOWN);
  Wire.begin(5, 6, 100000);
  Wire.setTimeOut(25);
  releaseServos();
  startCamera();
  xTaskCreatePinnedToCore(speakerTask, "cece-beep", 4096, nullptr, 3, nullptr, 0);
  xTaskCreatePinnedToCore(microphoneTask, "cece-mic", 4096, nullptr, 2, nullptr, 0);
}

void loop() {
  static uint32_t lastReport = 0, frames = 0;
  if (!screenReady) screenReady = present(SCREEN_ADDRESS) && display.begin(SCREEN_ADDRESS);

  float cm = 0;
  const Range range = measure(cm);
  // 5 cm or closer = 2000 Hz, 100 cm or further = 500 Hz.
  beepHz = range == MEASURED ? 2000 - (constrain(cm, 5.0f, 100.0f) - 5) * 1500 / 95 : 500;

  char distance[22];
  if (range == MEASURED) snprintf(distance, sizeof(distance), "DIST %.0f cm", cm);
  else strcpy(distance, range == FAR ? "DIST far" : range == OPEN_WIRE ? "DIST FIX D1 WIRE" : "DIST NO SENSOR");
  const bool heard = beepHeard && millis() - beepHeard < 2500;
  const char *beep = !speakerReady ? "BEEP FAILED" : heard ? "BEEP heard by mic" : "BEEP not heard";

  if (screenReady) {
    display.setTextColor(SSD1327_WHITE);
    drawCamera();
    display.fillRect(0, VIEW_H, 128, 128 - VIEW_H, SSD1327_BLACK);
    display.setCursor(0, 98); display.print(distance);
    display.setCursor(0, 108); display.print(micReady ? "MIC" : "NO MIC");
    if (micReady) {  // loudness bar: quiet room near the left, loud clap fills it
      const int bar = constrain(int(100 * log10f(max(1.0f, micLevel / 30)) / 2.5f), 1, 100);
      display.fillRect(26, 108, bar, 7, SSD1327_WHITE);
    }
    display.setCursor(0, 118); display.print(beep);
    display.display();
    ++frames;
  }

  const uint32_t now = millis();
  if (now - lastReport >= 2000) {
    const bool answering = present(SCREEN_ADDRESS);
    Serial.printf("CECE_ALL_PARTS screen=%s fps=%.1f camera=%s dark=%d bright=%d %s mic=%s level=%.0f %s\n",
                  answering ? "OK" : "NOT_FOUND", frames * 1000.0f / (now - lastReport),
                  cameraBright ? "OK" : "FAIL", cameraDark, cameraBright, distance,
                  micReady ? "OK" : "FAIL", float(micLevel), beep);
    if (!answering) screenReady = false;  // start again if the cable is reseated
    frames = 0; lastReport = now;
  }
  delay(20);
}
