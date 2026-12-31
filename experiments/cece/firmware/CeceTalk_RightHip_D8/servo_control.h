#pragma once
#include <Wire.h>
#include "walk_profile.h"

// Core Electronics CE09181: socket labels 1..4 map to chip channels 3..0.
constexpr uint8_t SERVO_ADDRESS=0x44;
constexpr uint8_t SERVO_CHANNELS[4]={3,2,1,0};
constexpr uint8_t SERVO_PRESCALE=121;
constexpr float SERVO_PWM_HZ=25000000.0f/(4096.0f*(SERVO_PRESCALE+1));
volatile bool servoControllerReady=false;
volatile uint8_t servoActiveSocket=0;
QueueHandle_t servoCommands=nullptr;
String servoControlToken;
enum ServoAction { Stop, Test, Scan, Walk, Heartbeat, Position, PreviewZero, SaveZero };
// Read back from Cece's board on 2026-12-25: feet L/R, hips L/R (us). A zero saved
// on the board always wins over these.
int CENTER_US[4] = {1710, 1610, 1500, 1800};
constexpr int MIN_ZERO = 1280, MAX_ZERO = 1720;
constexpr uint8_t RIGHT_HIP = 3; // Zero-based index for socket 4.
constexpr int maxCenterUs(uint8_t joint) {
  // Reserve 75 us for the right hip's full 15 degree gait excursion.
  return joint == RIGHT_HIP ? 1825 : MAX_ZERO;
}
int jointPulse(uint8_t joint, float nominalOffsetUs) {
  float scale = joint == RIGHT_HIP ? 0.5f : 1.0f;
  return constrain(CENTER_US[joint] + int(lroundf(nominalOffsetUs * scale)), 1100, 1900);
}
volatile bool calibrating = false;
int previewUs = 1500;
uint32_t calibrationOwner = 0;
const char *const centerKeys[] = {"footL_v7", "footR", "hipL", "hipR_v8"};
Preferences jointSettings;
bool settingsReady = false;
struct ServoCommand { ServoAction action; uint8_t socket; int offset; uint32_t owner, sent; };
volatile bool servoWalking = false;
bool servoTaskReady = false;
void motorTask(void *);
uint32_t servoStarted=0, servoLastUpdate=0;

bool servoRegister(uint8_t reg,uint8_t value) {
  Wire.beginTransmission(SERVO_ADDRESS);Wire.write(reg);Wire.write(value);
  return Wire.endTransmission()==0;
}
bool servoOutput(uint8_t channel,uint16_t counts,bool off) {
  Wire.beginTransmission(SERVO_ADDRESS);Wire.write(0x06+4*channel);
  Wire.write(0);Wire.write(0);Wire.write(counts&0xff);Wire.write(off?0x10:((counts>>8)&0x0f));
  return Wire.endTransmission()==0;
}
// -1: the right hip would be on the driver board's socket 4, like the other joints.
// 7 (this version): its signal comes from D8 (GPIO7), because socket 4 is broken.
constexpr int RIGHT_HIP_PIN = 7;
constexpr uint8_t RIGHT_HIP_LEDC = 4;  // timer 2; the camera clock uses timer 0
constexpr float RIGHT_HIP_COUNTS_PER_US = 50.0f * 16384 / 1000000;
bool rightHipDirect = false;
void setupRightHip() {
  if (RIGHT_HIP_PIN < 0) return;
  pinMode(RIGHT_HIP_PIN, OUTPUT); digitalWrite(RIGHT_HIP_PIN, LOW);  // no pulse until asked to move
  rightHipDirect = ledcAttachChannel(RIGHT_HIP_PIN, 50, 14, RIGHT_HIP_LEDC) && ledcWrite(RIGHT_HIP_PIN, 0);
  Serial.printf("RIGHT_HIP D8 %s\n", rightHipDirect ? "READY" : "FAIL");
}
bool servoDisableOutputs() {
  bool ok=true;
  if (rightHipDirect) ok = ledcWrite(RIGHT_HIP_PIN, 0);
  // Set the per-channel FULL_OFF bits. No centering pulse is sent at startup.
  for(uint8_t channel=0;channel<16;channel++) ok=servoOutput(channel,0,true)&&ok;
  servoActiveSocket=0;
  return ok;
}
bool configureServoController() {
  Wire.beginTransmission(SERVO_ADDRESS);
  if(Wire.endTransmission()!=0) return false;
  // Auto increment and sleep while programming the PWM clock.
  if(!servoRegister(0x00,0x30)) return false;
  if(!servoDisableOutputs()) return false;
  if(!servoRegister(0xFE,SERVO_PRESCALE) || !servoRegister(0x01,0x04)) return false;
  if(!servoRegister(0x00,0x20)) return false;
  delay(5);
  return servoRegister(0x00,0xA0);
}
void setupServoControl() {
  settingsReady = jointSettings.begin("cece-joints", false);
  if (settingsReady) {
    // Socket 1 was level at V6's +10 command. Derive its new default
    // from that firmware's saved center until the user saves a new trim.
    int previousLeft = jointSettings.getInt("footL", -1); // Only migrate a stored V6 trim.
    if (previousLeft >= MIN_ZERO && previousLeft <= MAX_ZERO)
      CENTER_US[0] = constrain(previousLeft + 100, MIN_ZERO, MAX_ZERO);
    for (int j = 0; j < 4; ++j) {
      int saved = jointSettings.getInt(centerKeys[j], CENTER_US[j]);
      if (saved >= MIN_ZERO && saved <= maxCenterUs(j)) CENTER_US[j] = saved;
    }
  }
  uint8_t bytes[16];esp_fill_random(bytes,sizeof(bytes));char token[33];
  for(size_t i=0;i<16;i++) snprintf(token+i*2,3,"%02x",bytes[i]);
  servoControlToken=token;
  servoCommands=xQueueCreate(8,sizeof(ServoCommand));
  setupRightHip();
  Wire.begin(5,6,100000);Wire.setTimeOut(25);
  servoControllerReady=servoCommands && configureServoController();
  servoTaskReady = servoCommands && xTaskCreate(motorTask,"cece-motion",4096,nullptr,2,nullptr)==pdPASS;
  servoControllerReady = servoControllerReady && servoTaskReady;
  Serial.printf("SERVO_DRIVER address=0x44 found=%s outputs=%s\n",servoControllerReady?"YES":"NO",servoControllerReady?"OFF":"NOT_CONFIRMED");
}
// Motion state and I2C writes belong to the motor task. The HTTP task queues requests.
constexpr uint32_t WALK_TIMEOUT_MS = 3000;
// Model-positive rotation relative to the raw manual control on this assembly.
constexpr int WALK_SIGN[4] = {1, 1, -1, -1};
int lastPulseUs[4] = {CENTER_US[0], CENTER_US[1], CENTER_US[2], CENTER_US[3]};
int startPulseUs[4];
int easePulse(int from, int to, uint32_t elapsed, uint32_t duration) {
  if (elapsed >= duration) return to;
  float x = elapsed / float(duration);
  return from + lroundf((to - from) * x * x * (3.0f - 2.0f * x));
}
const int16_t *walkFrame(uint32_t frame) {
  if (frame < STARTUP_FRAMES) return STARTUP_CDEG[frame];
  return CYCLE_CDEG[(frame - STARTUP_FRAMES) % CYCLE_FRAMES];
}
// Gait columns are left hip, right hip, left foot, right foot.
// Physical sockets 1..4 are left foot, right foot, left hip, right hip.
constexpr uint8_t GAIT_COLUMN_BY_SOCKET[4] = {2, 3, 0, 1};
int walkPulse(uint8_t socketIndex, uint32_t elapsed) {
  // Hold center for one second, then follow the phased weight transfer and hip swing.
  if (elapsed < 1000) return easePulse(startPulseUs[socketIndex], CENTER_US[socketIndex], elapsed, 800);
  uint32_t t = elapsed - 1000;
  const uint8_t column = GAIT_COLUMN_BY_SOCKET[socketIndex];
  int a = walkFrame(t / FRAME_MS)[column], b = walkFrame(t / FRAME_MS + 1)[column];
  float offsetUs = (a + (b - a) * ((t % FRAME_MS) / float(FRAME_MS))) / 10.0f;
  return jointPulse(socketIndex, WALK_SIGN[socketIndex] * offsetUs);
}
uint32_t lastHeartbeat = 0, walkOwner = 0;
int manualOffset = 0;
bool testing = false;

void stopMotion() {
  calibrating = false;
  calibrationOwner = 0;
  if (!servoDisableOutputs()) {
    servoControllerReady = false;
    Serial.println("SERVO_STOP_I2C_ERROR: disconnect servo power");
  }
  servoWalking = false;
  walkOwner = 0;
  servoActiveSocket = 0;
}
// The last single-servo pulse, read back from the controller chip. This proves the
// command reached the chip; it cannot show that the servo itself moved.
volatile uint8_t confirmedSocket = 0;
volatile int confirmedUs = 0;
void confirmPulse(uint8_t socketIndex) {
  if (RIGHT_HIP_PIN >= 0 && socketIndex == RIGHT_HIP) {
    confirmedUs = lroundf(ledcRead(RIGHT_HIP_PIN) / RIGHT_HIP_COUNTS_PER_US);
    confirmedSocket = socketIndex + 1;
    return;
  }
  Wire.beginTransmission(SERVO_ADDRESS); Wire.write(0x08 + 4 * SERVO_CHANNELS[socketIndex]);
  if (Wire.endTransmission(false) || Wire.requestFrom(SERVO_ADDRESS, uint8_t(2)) != 2) return;
  const int low = Wire.read(), high = Wire.read();
  if (high & 0x10) return;  // output off
  confirmedUs = lroundf(((high << 8) | low) * 1000000.0f / (SERVO_PWM_HZ * 4096.0f));
  confirmedSocket = socketIndex + 1;
}
bool writePulse(uint8_t socketIndex, int us) {
  uint16_t ticks = lroundf(us * SERVO_PWM_HZ * 4096.0f / 1000000.0f);
  const bool direct = RIGHT_HIP_PIN >= 0 && socketIndex == RIGHT_HIP;
  if (direct ? rightHipDirect && ledcWrite(RIGHT_HIP_PIN, lroundf(us * RIGHT_HIP_COUNTS_PER_US))
             : servoOutput(SERVO_CHANNELS[socketIndex], ticks, false)) {
    lastPulseUs[socketIndex] = us;
    return true;
  }
  stopMotion();
  servoControllerReady = false;
  return false;
}
void serviceServoControl() {
  uint32_t now = millis();
  if (servoWalking && now - lastHeartbeat >= WALK_TIMEOUT_MS) stopMotion();
  ServoCommand c;
  while (xQueueReceive(servoCommands, &c, 0) == pdPASS) {
    now = millis();
    if (c.action == Stop) { stopMotion(); continue; }
    if (c.action == Heartbeat) {
      if (servoWalking && c.owner == walkOwner) lastHeartbeat = now;
      continue;
    }
    if (c.action == PreviewZero || c.action == SaveZero) {
      if (!settingsReady || !servoControllerReady || servoWalking || now - c.sent >= WALK_TIMEOUT_MS) continue;
      const uint8_t j = c.socket - 1;
      if (servoActiveSocket && (!calibrating || servoActiveSocket != c.socket || calibrationOwner != c.owner)) continue;
      if (c.action == SaveZero) {
        if (calibrating && previewUs == c.offset && lastPulseUs[j] == previewUs &&
            jointSettings.putInt(centerKeys[j], previewUs) == sizeof(int32_t)) {
          CENTER_US[j] = previewUs;
          stopMotion();
        }
        continue;
      }
      startPulseUs[j] = lastPulseUs[j];
      servoStarted = now;
      previewUs = c.offset;
      calibrating = true;
      calibrationOwner = c.owner;
      servoActiveSocket = c.socket;
      continue;
    }
    if (servoWalking || servoActiveSocket) continue;
    if (c.action == Scan) { servoControllerReady = configureServoController(); continue; }
    if (!servoControllerReady || now - c.sent >= WALK_TIMEOUT_MS) continue;
    servoStarted = now;
    for (uint8_t j = 0; j < 4; ++j) startPulseUs[j] = lastPulseUs[j];
    servoLastUpdate = now - 20;
    if (c.action == Walk) {
      walkOwner = c.owner;
      lastHeartbeat = now;
      servoWalking = true;
    } else {
      servoActiveSocket = c.socket;
      manualOffset = c.offset;
      testing = c.action == Test;
    }
  }
  if (now - servoLastUpdate < 20) return;
  servoLastUpdate = now;
  uint32_t elapsed = now - servoStarted;
  if (servoWalking) {
    for (uint8_t j = 0; j < 4; ++j)
      if (!writePulse(j, walkPulse(j, elapsed))) break;
  } else if (servoActiveSocket) {
    if (calibrating) {
      if (elapsed >= 12000) { stopMotion(); return; }
      uint8_t j = servoActiveSocket - 1;
      if (writePulse(j, easePulse(startPulseUs[j], previewUs, elapsed, 800))) confirmPulse(j);
      return;
    }
    if (elapsed >= 1900) { stopMotion(); return; }
    int offset = manualOffset;
    if (testing) {
      offset = 0;
      if (elapsed >= 400 && elapsed < 700) offset = -int((elapsed - 400) / 3);
      else if (elapsed >= 700 && elapsed < 1300) offset = -100 + int((elapsed - 700) / 3);
      else if (elapsed >= 1300 && elapsed < 1600) offset = 100 - int((elapsed - 1300) / 3);
    }
    uint8_t j = servoActiveSocket - 1;
    int target = jointPulse(j, offset);
    if (!testing) target = easePulse(startPulseUs[j], target, elapsed, 800);
    else if (elapsed < 400) target = easePulse(startPulseUs[j], CENTER_US[j], elapsed, 400);
    if (writePulse(j, target)) confirmPulse(j);
  }
}
void motorTask(void *) {
  for (;;) {
    serviceServoControl();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
bool queueStop() {
  if (!servoTaskReady) return false;
  ServoCommand stop = {Stop};
  xQueueReset(servoCommands);
  return xQueueSendToFront(servoCommands, &stop, 0) == pdPASS;
}

bool queueMotion(ServoAction action, uint32_t owner) {
  if (!servoTaskReady) return false;
  ServoCommand command = {action};
  command.owner = owner;
  command.sent = millis();
  return xQueueSend(servoCommands, &command, 0) == pdPASS;
}
bool pathBlocked();  // path_sensor.h: something is close ahead and the stop is switched on

esp_err_t servoHandler(httpd_req_t *req) {
  char token[40]={};
  if(httpd_req_get_hdr_value_str(req,"X-Cece-Control",token,sizeof(token))!=ESP_OK || servoControlToken!=token) {
    httpd_resp_set_status(req,"403 Forbidden");
    return httpd_resp_send(req,"Refresh Cece's page before using motor controls.",HTTPD_RESP_USE_STRLEN);
  }
  if(req->content_len<=0 || req->content_len>96) return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid servo command.");
  char body[97]={};size_t used=0;
  while(used<req->content_len) {
    int n=httpd_req_recv(req,body+used,req->content_len-used);
    if(n<=0) return httpd_resp_send_err(req,HTTPD_408_REQ_TIMEOUT,"Command timed out.");used+=n;
  }
  String data(body);String action=formField(data,"action");ServoCommand command={};
  command.sent = millis();
  if (action == "stop") {
    if (!queueStop()) return unavailable(req,"Motion task unavailable.");
  } else {
    if (!servoTaskReady) return unavailable(req,"Motion task unavailable.");
    bool calibration = action == "previewZero" || action == "saveZero";
    if (action == "heartbeat" || action == "walk" || calibration) {
      String owner = formField(data,"owner");
      if (owner.length() != 8 || owner == "00000000" || strspn(owner.c_str(),"0123456789abcdef") != 8)
        return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid walk session.");
      command.owner = strtoul(owner.c_str(), nullptr, 16);
    }
    if (action == "heartbeat") command.action = Heartbeat;
    else {
      if (servoWalking || (servoActiveSocket && !(calibration && calibrating))) return unavailable(req,"Motion active. Press Stop first.");
      if (action == "scan") command.action = Scan;
      else {
        if (!servoControllerReady) return unavailable(req,"Servo driver unavailable. Check wiring and rescan.");
        if (formField(data,"confirmed") != "1")
          return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Confirm servo supply and clearance first.");
        if (calibration) {
          String joint = formField(data,"socket"), value = formField(data,"pulse");
          if (joint.length()!=1 || joint[0]<'1' || joint[0]>'4' || value.length()!=4 ||
              strspn(value.c_str(),"0123456789")!=4 || value.toInt()<MIN_ZERO || value.toInt()>maxCenterUs(joint[0]-'1'))
            return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid joint or center pulse.");
          command.socket = joint[0]-'0';
          command.offset = value.toInt();
          if (!settingsReady) return unavailable(req,"Calibration storage unavailable.");
          if (calibrating && (servoActiveSocket != command.socket || calibrationOwner != command.owner))
            return unavailable(req,"Another joint or page is active. Press Stop first.");
          if (action == "saveZero" && (!calibrating || previewUs != command.offset || millis()-servoStarted<850))
            return unavailable(req,"Preview this position and let it settle before saving.");
          command.action = action == "previewZero" ? PreviewZero : SaveZero;
        } else if (action == "walk") {
          if (pathBlocked()) return unavailable(req,"Something is close in front of Cece.");
          command.action = Walk;
        }
        else if (action == "test" || action == "position") {
          String socket = formField(data,"socket");
          if (socket.length()!=1 || socket[0]<'1' || socket[0]>'4')
            return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Choose socket 1 to 4.");
          command.socket = socket[0]-'0';
          command.action = action == "test" ? Test : Position;
          if (command.action == Position) {
            String offset = formField(data,"offset");
            if (offset!="0" && offset!="-100" && offset!="100")
              return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid manual pulse offset.");
            command.offset = offset.toInt();
          }
        } else return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Unknown action.");
      }
    }
    if (xQueueSend(servoCommands,&command,0)!=pdPASS) return unavailable(req,"Motion queue busy.");
  }
  httpd_resp_set_type(req,"application/json");
  return httpd_resp_send(req,"{\"accepted\":true}",HTTPD_RESP_USE_STRLEN);
}
