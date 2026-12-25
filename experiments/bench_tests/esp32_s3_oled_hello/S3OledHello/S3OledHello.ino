// Cece OLED hello test. Board: Seeed XIAO ESP32-S3 / Sense, USB powered.
// Adafruit 4741 (SSD1327, 128x128) on D4/GPIO5 SDA and D5/GPIO6 SCL.
// Sends no servo pulses: it only switches the servo driver's outputs off.
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1327.h>

constexpr char WORD_TO_SHOW[] = "hello";
constexpr uint8_t SERVO_ADDRESS = 0x44;
Adafruit_SSD1327 display(128, 128, &Wire, -1, 100000, 100000);
uint8_t screenAddress = 0;
bool drawn = false;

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

void showHello() {
  screenAddress = present(0x3D) ? 0x3D : (present(0x3C) ? 0x3C : 0);
  if (!screenAddress || !display.begin(screenAddress)) return;
  display.clearDisplay();
  display.setTextColor(SSD1327_WHITE);
  // Largest size that fits one line: each character is 6x8 px times the size.
  const int letters = strlen(WORD_TO_SHOW);
  const int size = constrain(128 / (6 * letters), 1, 4);
  display.setTextSize(size);
  display.setTextWrap(false);
  display.setCursor((128 - 6 * size * letters) / 2, (128 - 8 * size) / 2);
  display.print(WORD_TO_SHOW);
  display.display();
  drawn = present(screenAddress);
}

void setup() {
  Serial.begin(115200);
  Wire.begin(5, 6, 100000);
  Wire.setTimeOut(25);
  releaseServos();
}

void loop() {
  if (!drawn) showHello();         // keeps retrying until a screen answers
  Serial.print("CECE_OLED_HELLO I2C:");
  for (uint8_t a = 8; a < 120; ++a) if (present(a)) Serial.printf(" 0x%02X", a);
  Serial.printf(" | screen=0x%02X word=%s %s\n", screenAddress, WORD_TO_SHOW, drawn ? "SENT" : "NOT_SENT");
  delay(2000);
}
