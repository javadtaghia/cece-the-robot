// Cece ultrasound-only check: tests what it can by itself and shows on the
// screen what to fix.
// Board: Seeed XIAO ESP32-S3 Sense. HC-SR04 TRIG on D0/GPIO1. ECHO reaches
// D1/GPIO2 ONLY through 2.2k, with 3.3k from D1 to GND. Sensor VCC is the
// UBEC's 5 V, so distances need battery power; the D1 wire test works on USB.
// Screen on D4/D5. No servo pulses: the servo driver's outputs are switched off.
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1327.h>
#include "driver/gpio.h"

constexpr uint8_t SERVO_ADDRESS = 0x44, SCREEN_ADDRESS = 0x3D;
constexpr int TRIG = 1, ECHO = 2, PINGS = 8;
Adafruit_SSD1327 display(128, 128, &Wire, -1, 400000, 100000);
bool screenReady = false;

bool present(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

void show(const char *big, const char *details) {
  Serial.printf("CECE_ULTRASOUND %s | %s\n", big, details);
  if (!present(SCREEN_ADDRESS)) { screenReady = false; return; }
  if (!screenReady && !(screenReady = display.begin(SCREEN_ADDRESS))) return;
  display.clearDisplay();
  display.setTextColor(SSD1327_WHITE);
  display.setTextSize(2);
  display.setCursor(0, 0);
  display.print(big);
  display.setTextSize(1);
  display.setCursor(0, 60);
  display.print(details);
  display.display();
}

// The 3.3k resistor holds D1 low against the chip's weak pull-up. If D1 stays
// high instead, D1 is not reaching that resistor, or the resistor not GND.
bool wireConnected() {
  pinMode(ECHO, INPUT_PULLUP);
  delay(5);
  int high = 0;
  for (int i = 0; i < 50; ++i) { high += digitalRead(ECHO); delay(1); }
  pinMode(ECHO, INPUT);
  return high < 40;  // a real echo can make a few of these high
}

// Header pins this test does not otherwise use. A resistor to GND found on one of
// these instead of D1 shows where the wire really is.
struct Pin { const char *name; int gpio; };
constexpr Pin FREE_PINS[] = {{"D0", 1}, {"D2", 3}, {"D8", 7}, {"D9", 8}, {"D10", 9}};

bool pulledLow(int gpio) {
  pinMode(gpio, INPUT_PULLUP);
  delay(5);
  const bool low = !digitalRead(gpio);
  pinMode(gpio, INPUT);
  return low;
}

// Voltage with only the weak pull-up on: about 200 mV through 3.3k to GND,
// about 3100 mV with nothing connected.
uint32_t pullUpMillivolts(int gpio) {
  pinMode(gpio, INPUT);
  analogReadMilliVolts(gpio);
  gpio_set_pull_mode(gpio_num_t(gpio), GPIO_PULLUP_ONLY);
  delay(5);
  const uint32_t mv = analogReadMilliVolts(gpio);
  pinMode(gpio, INPUT);
  return mv;
}

// Explains an open D1: its voltage with the weak pull-up on, whether the pin can
// still be pulled down (so it is not stuck), and any other pin that is held low.
void describeOpenWire(char *out, size_t size) {
  pinMode(ECHO, INPUT_PULLDOWN);
  delay(5);
  const bool stuck = digitalRead(ECHO);
  const uint32_t mv = pullUpMillivolts(ECHO), trigMv = pullUpMillivolts(TRIG);
  int used = snprintf(out, size, "D1 is %lu mV.\nNeeds under 800 mV.\nPin %s\nD0 is %lu mV\nHeld low:", (unsigned long)mv,
                      stuck ? "STUCK HIGH" : "itself is OK", (unsigned long)trigMv);
  for (const Pin &pin : FREE_PINS)
    if (pulledLow(pin.gpio)) used += snprintf(out + used, size - used, " %s", pin.name);
  pinMode(TRIG, OUTPUT);
  digitalWrite(TRIG, LOW);
}

void trigger() {
  digitalWrite(TRIG, HIGH); delayMicroseconds(20); digitalWrite(TRIG, LOW);
}

// Counts answers the chip reads as a clean HIGH, and times the last one.
int digitalPings(float &cm) {
  int answered = 0;
  pinMode(ECHO, INPUT);
  for (int i = 0; i < PINGS; ++i) {
    const uint32_t start = millis();
    trigger();
    uint32_t t = micros();
    while (!digitalRead(ECHO) && micros() - t < 30000) {}
    if (digitalRead(ECHO)) {
      ++answered;
      t = micros();
      while (digitalRead(ECHO) && micros() - t < 30000) {}
      cm = (micros() - t) / 58.0f;
    }
    while (millis() - start < 80) delay(1);
  }
  return answered;
}

// Highest voltage seen on D1 after a ping: finds echoes too weak to count.
uint32_t peakMillivolts() {
  uint32_t peak = 0;
  for (int i = 0; i < PINGS; ++i) {
    const uint32_t start = millis();
    analogReadMilliVolts(ECHO);  // prepare the pin before the pulse
    trigger();
    while (millis() - start < 40) peak = max(peak, uint32_t(analogReadMilliVolts(ECHO)));
    delay(40);
  }
  pinMode(ECHO, INPUT);
  return peak;
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG, OUTPUT); digitalWrite(TRIG, LOW);
  Wire.begin(5, 6, 100000);
  Wire.setTimeOut(25);
  if (present(SERVO_ADDRESS)) {  // PCA9685 ALL_LED_OFF_H, full-off bit
    Wire.beginTransmission(SERVO_ADDRESS); Wire.write(0xFD); Wire.write(0x10); Wire.endTransmission();
  }
}

void loop() {
  char details[120];
  if (!wireConnected()) {
    describeOpenWire(details, sizeof(details));
    show("FIX D1\nWIRE", details);
    delay(1500);
    return;
  }
  float cm = 0;
  const int answered = digitalPings(cm);
  if (answered) {
    char big[16];
    if (cm > 400) strcpy(big, "WORKS\nfar");
    else snprintf(big, sizeof(big), "WORKS\n%.0f cm", cm);
    snprintf(details, sizeof(details), "Answered %d of %d", answered, PINGS);
    show(big, details);
    return;
  }
  const uint32_t peak = peakMillivolts();
  if (peak > 500) {
    snprintf(details, sizeof(details), "Sensor answers, but D1\nonly gets %lu mV.\nIt needs about 3000.", (unsigned long)peak);
    show("ECHO TOO\nWEAK", details);
    delay(3000);
    return;
  }
  // Hold TRIG high long enough for a multimeter to check its wire.
  snprintf(details, sizeof(details), "D1 wire OK, peak %lu mV\nTRIG is now held high:\n3.3V at sensor TRIG?\n5V at sensor VCC?\n(USB alone gives no 5V)", (unsigned long)peak);
  digitalWrite(TRIG, HIGH);
  show("SENSOR\nSILENT", details);
  delay(8000);
  digitalWrite(TRIG, LOW);
  delay(60);
}
