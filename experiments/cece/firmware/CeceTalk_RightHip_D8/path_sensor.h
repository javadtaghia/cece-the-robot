#pragma once
// HC-SR04 on D0/GPIO1 (TRIG) and, through the 2.2k / 3.3k divider, D1/GPIO2
// (ECHO). This task also supervises walking: it stops the legs when something
// is close ahead, whatever the internet or the voice service is doing.
#include <driver/gpio.h>
#include "cece_logic.h"

constexpr int TRIG = 1, ECHO = 2;
PathGuard pathGuard;
HandSignal handSignal;
SemaphoreHandle_t guardLock;
volatile uint32_t echoRise = 0, echoFall = 0;
volatile uint8_t rangeKind = uint8_t(Range::NoSensor);
std::atomic<bool> obstacleStop{true};       // applies to walks started on the phone page
std::atomic<bool> voiceWalkAllowed{false};  // off after every restart
std::atomic<bool> handSeen{false};
std::atomic<uint32_t> voiceAlive{0};        // millis() of the voice task's last pass
const char *volatile lastStop = "";

// One walk requested by the voice task. This task moves it from Requested to
// Finished; the voice task returns it to None.
enum class Walk_ : uint8_t { None, Requested, Running, Stopping, Finished };
struct VoiceWalk {
  std::atomic<Walk_> state{Walk_::None};
  std::atomic<bool> cancel{false};
  int cycles = 1;
  const char *volatile result = "";
} voiceWalk;

void ARDUINO_ISR_ATTR echoChanged() {
  if (gpio_get_level(gpio_num_t(ECHO))) echoRise = micros(); else echoFall = micros();
}

// The 3.3k resistor holds D1 low against the chip's weak pull-up. If D1 floats
// high instead, D1 does not reach that resistor.
bool echoWireOpen() {
  gpio_set_pull_mode(gpio_num_t(ECHO), GPIO_PULLUP_ONLY);
  delay(3);
  const bool open = gpio_get_level(gpio_num_t(ECHO));
  gpio_set_pull_mode(gpio_num_t(ECHO), GPIO_PULLDOWN_ONLY);
  delay(2);
  return open;
}

Range measureRange(float &cm) {
  static uint32_t highSince = 0;
  if (gpio_get_level(gpio_num_t(ECHO))) {  // still timing the previous pulse
    if (!highSince) highSince = millis() | 1;
    return millis() - highSince > 400 ? Range::StuckHigh : Range::Far;
  }
  highSince = 0;
  echoRise = 0; echoFall = 0;
  digitalWrite(TRIG, HIGH); delayMicroseconds(12); digitalWrite(TRIG, LOW);
  const uint32_t sent = millis();
  while (!echoRise) {
    if (millis() - sent > 6) return echoWireOpen() ? Range::OpenWire : Range::NoSensor;
    delay(1);
  }
  while (!echoFall) {
    if (millis() - sent > 30) return Range::Far;  // beyond about 4 m
    delay(1);
  }
  cm = (echoFall - echoRise) / 58.0f;
  return Range::Measured;
}

PathGuard::State pathState(bool starting = false) {
  xSemaphoreTake(guardLock, portMAX_DELAY);
  const PathGuard::State state = pathGuard.state(millis(), starting);
  xSemaphoreGive(guardLock);
  return state;
}
float pathDistance() {
  xSemaphoreTake(guardLock, portMAX_DELAY);
  const float cm = pathGuard.distance();
  xSemaphoreGive(guardLock);
  return cm;
}

void superviseWalking() {
  static uint32_t owner = 0, started = 0, duration = 0, lastBeat = 0;
  const uint32_t now = millis();
  const Walk_ state = voiceWalk.state.load();
  const auto finish = [](const char *why) { voiceWalk.result = why; voiceWalk.state = Walk_::Finished; };
  if (state == Walk_::Requested) {
    const PathGuard::State path = pathState(true);
    if (voiceWalk.cancel) finish("not started: the person spoke");
    else if (!voiceWalkAllowed) finish("refused: walking by voice is switched off. The person can tick 'Allow walking by voice' on Cece's phone page");
    else if (path == PathGuard::Fault) finish("refused: the distance sensor is not answering, so walking is not safe");
    else if (path == PathGuard::Blocked) finish("refused: something is too close ahead");
    else if (!servoControllerReady || servoWalking || servoActiveSocket) finish("refused: the leg controller is busy or not connected");
    else {
      owner = esp_random() | 1;
      duration = walkMillis(voiceWalk.cycles, STARTUP_FRAMES, CYCLE_FRAMES, FRAME_MS);
      if (!queueMotion(Walk, owner)) { finish("refused: the leg controller is busy"); return; }
      started = lastBeat = now;
      lastStop = "";
      voiceWalk.state = Walk_::Running;
    }
  } else if (state == Walk_::Running) {
    const PathGuard::State path = pathState();
    const char *why = nullptr;
    if (voiceWalk.cancel) why = "stopped: the person spoke or ended the conversation";
    else if (path == PathGuard::Blocked) why = "stopped: something is close ahead";
    else if (path == PathGuard::Fault) why = "stopped: the distance sensor stopped answering";
    else if (!voiceWalkAllowed) why = "stopped: walking by voice was switched off";
    else if (now - voiceAlive > 1500) why = "stopped: the voice connection stalled";
    else if (now - started > 300 && !servoWalking) { finish("stopped from the phone page, or the leg controller failed"); return; }
    else if (servoWalking && now - servoStarted >= duration) why = "finished the walk";
    if (why) {
      queueStop();
      voiceWalk.result = why; lastStop = why;
      voiceWalk.state = Walk_::Stopping;
    } else if (now - lastBeat > 500) { queueMotion(Heartbeat, owner); lastBeat = now; }
  } else if (state == Walk_::Stopping) {
    if (servoWalking) queueStop(); else voiceWalk.state = Walk_::Finished;
  } else if (servoWalking && obstacleStop && pathState() == PathGuard::Blocked) {
    queueStop();  // a walk started on the phone page
    lastStop = "stopped: something is close ahead";
  }
}

void sensorTask(void *) {
  for (;;) {
    const uint32_t began = millis();
    float cm = PathGuard::FAR_CM;
    const Range range = measureRange(cm);
    rangeKind = uint8_t(range);
    xSemaphoreTake(guardLock, portMAX_DELAY);
    pathGuard.update(range, cm, millis());
    const bool usable = pathGuard.state(millis()) != PathGuard::Fault;
    const float distance = pathGuard.distance();
    xSemaphoreGive(guardLock);
    if (usable && !servoWalking && handSignal.update(distance, millis())) handSeen = true;
    // Check the walk several times between measurements.
    do { superviseWalking(); delay(15); } while (millis() - began < 65);
  }
}

void setupPathSensor() {
  guardLock = xSemaphoreCreateMutex();
  pinMode(TRIG, OUTPUT); digitalWrite(TRIG, LOW);
  pinMode(ECHO, INPUT_PULLDOWN);
  attachInterrupt(ECHO, echoChanged, CHANGE);
  xTaskCreatePinnedToCore(sensorTask, "cece-path", 4096, nullptr, 3, nullptr, 1);
}
