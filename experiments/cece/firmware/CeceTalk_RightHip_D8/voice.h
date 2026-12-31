#pragma once
// Cece's conversation: microphone -> voice service -> speaker and screen text.
#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_transport.h>
#include <esp_transport_ssl.h>
#include <mbedtls/base64.h>
#include "ai_service.h"
#if __has_include("secrets.h")
#include "secrets.h"  // CECE_AI_KEY; private, ignored by Git
#endif
#ifndef CECE_AI_KEY
#define CECE_AI_KEY ""
#endif

constexpr uint32_t PLAY_SAMPLES = AI_RATE * 40, MIC_SAMPLES = AI_RATE * 2;
// Measured: the service sends the first 4 to 5 s of sound quickly, then sometimes
// nothing for 7 to 10 s, then the rest about four times faster than it plays.
// Waiting for 7 s of sound (or the end of a shorter answer) puts that wait before
// Cece speaks instead of in the middle of a sentence.
constexpr uint32_t START_RESERVE = AI_RATE * 7, GAP_RESERVE = AI_RATE * 3;
// The service's voice peaks at about 45% of full scale, so double it.
constexpr int VOICE_BOOST = 2;
constexpr size_t RX_BYTES = 512 * 1024, TX_BYTES = 160 * 1024;
constexpr uint32_t QUIET_END_MS = 45000, LONGEST_MS = 25 * 60 * 1000;  // OpenRouter ends a session at 30 minutes
constexpr size_t MAX_ANSWER = 1800;

enum class Talk : uint8_t { NoKey, Idle, Connecting, Listening, Thinking, Speaking, Walking, Error };
const char *const TALK_NAMES[] = {"no key", "idle", "connecting", "listening", "thinking", "speaking", "walking", "error"};

Preferences aiPrefs;
SemaphoreHandle_t textLock;            // guards the strings below
String aiKey, aiModel, aiError;
std::string answerText;
std::atomic<uint32_t> answerQueued{0}, answerPlayed{0};  // samples of the current answer
std::atomic<int> speakerVolume{80}, micGain{4};
std::atomic<bool> handStart{true}, haveKey{false};
std::atomic<Talk> talk{Talk::NoKey};
std::atomic<bool> startRequested{false}, stopRequested{false}, interruptRequested{false};
std::atomic<bool> sessionReady{false}, audioStreaming{false}, dropPlayback{false};
std::atomic<bool> speakerReady{false};
std::atomic<uint32_t> lastPlayed{0};
// How well the sound kept up in the latest answer: times it ran out, and the
// smallest reserve in milliseconds.
std::atomic<uint32_t> soundGaps{0}, soundLowMs{0};
std::atomic<float> micLevel{0};
std::atomic<bool> lightSound{true};
String typedQuestion;                  // guarded by textLock
AudioRing playRing, micRing;
// When each piece of the latest answer's sound arrived, for finding delays.
struct Arrival { uint32_t at, soundMs, letters, readMs, workMs; };
Arrival arrivals[80];
std::atomic<int> arrivalCount{0};
char *rxMemory = nullptr;
uint8_t *txMemory = nullptr;

class Locked {
 public:
  explicit Locked(SemaphoreHandle_t lock) : lock(lock) { xSemaphoreTake(lock, portMAX_DELAY); }
  ~Locked() { xSemaphoreGive(lock); }
 private:
  SemaphoreHandle_t lock;
};

bool isSpeaking() {
  return audioStreaming || playRing.available() || millis() - lastPlayed < 400;
}

// Owns the amplifier. It writes silence between answers.
void speakerTask(void *) {
  static I2SClass speaker(I2S_NUM_1);
  speaker.setPins(4, 44, 43);  // D3 BCLK, D7 LRC, D6 DIN on the amplifier.
  speakerReady = speaker.begin(I2S_MODE_STD, AI_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  if (!speakerReady) { Serial.println("SPEAKER_INIT_ERROR"); vTaskDelete(nullptr); }
  int16_t mono[128], stereo[256];
  bool playing = false;
  uint32_t reserve = START_RESERVE;
  for (;;) {
    if (dropPlayback) { playRing.drop(); playing = false; dropPlayback = false; }
    const uint32_t ready = playRing.available();
    // Collect some sound before starting, so late Wi-Fi data does not leave a
    // gap. After a gap, collect more before going on.
    if (!audioStreaming && !ready) reserve = START_RESERVE;
    if (!playing) playing = ready >= reserve || (ready && !audioStreaming);
    else if (audioStreaming) {
      soundLowMs = min(soundLowMs.load(), ready * 1000 / AI_RATE);
      if (!ready) { ++soundGaps; reserve = GAP_RESERVE; }
    }
    const uint32_t n = playing ? playRing.read(mono, 128) : 0;
    if (n) { lastPlayed = millis(); answerPlayed += n; } else playing = false;
    const int volume = speakerVolume;
    for (uint32_t i = 0; i < 128; ++i)
      stereo[2 * i] = stereo[2 * i + 1] = i < n ? constrain(int32_t(mono[i]) * VOICE_BOOST * volume / 100, -32767, 32767) : 0;
    if (speaker.write((const uint8_t *)stereo, sizeof(stereo)) != sizeof(stereo)) delay(5);
  }
}

// Plays a tone through the same path as Cece's voice.
void queueTone(float hz, int ms) {
  int16_t block[120];
  const int total = AI_RATE * ms / 1000;
  for (int at = 0; at < total; at += 120) {
    for (int i = 0; i < 120; ++i) {
      const int n = at + i;
      const float fade = min(1.0f, min(n, total - n) / 240.0f);
      block[i] = 8000 * max(0.0f, fade) * sinf(2 * PI * hz * n / AI_RATE);
    }
    playRing.write(block, 120);
  }
}

// Holds the microphone only during a conversation; the phone page's Listen
// button uses it at other times.
void micTask(void *) {
  static int16_t in[320], out[482];
  MicConverter converter;
  for (;;) {
    if (!sessionReady || !micReady) { micLevel = 0; delay(20); continue; }
    const size_t got = microphone.readBytes((char *)in, sizeof(in)) / 2;
    if (!got) { delay(5); continue; }
    const size_t n = converter.convert(in, got, micGain, out);
    float energy = 0;
    for (size_t i = 0; i < n; ++i) energy += float(out[i]) * out[i];
    micLevel = n ? sqrtf(energy / n) : 0;
    if (!isSpeaking()) micRing.write(out, n);  // Cece must not hear itself
  }
}

class Conversation {
 public:
  void run() {
    String key, model;
    { Locked l(textLock); key = aiKey; model = aiModel; aiError = ""; answerText.clear(); }
    answerQueued = answerPlayed = 0;
    talk = Talk::Connecting;
    const char *problem = nullptr;
    if (WiFi.status() != WL_CONNECTED) problem = "No home Wi-Fi. Connect Cece on the phone page.";
    else if (!micReady) problem = "The microphone is not working.";
    else if (!speakerReady) problem = "The speaker output did not start.";
    else if (xSemaphoreTake(micLock, pdMS_TO_TICKS(500)) != pdTRUE) problem = "Tap Stop listening on the phone page first.";
    if (problem) { fail(problem); return; }
    Serial.printf("TALK connecting model=%s internal_free=%u largest=%u\n", model.c_str(),
                  heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    if (connect(key, model)) loop();
    // Leave nothing moving or half said.
    sessionReady = false;
    audioStreaming = false;
    if (voiceWalk.state != Walk_::None) {
      voiceWalk.cancel = true;
      const uint32_t since = millis();
      while (voiceWalk.state != Walk_::Finished && millis() - since < 2000) delay(10);
      voiceWalk.state = Walk_::None;
    }
    if (transport) { esp_transport_close(transport); esp_transport_destroy(transport); transport = nullptr; }
    delay(30);  // let the microphone task finish its last read
    xSemaphoreGive(micLock);
    if (failed) { dropPlayback = true; talk = Talk::Error; } else talk = Talk::Idle;
  }

 private:
  esp_transport_handle_t transport = nullptr;
  WsReader reader;
  bool failed = false, open = false, responseActive = false, wantResponse = false, userSpeaking = false;
  bool newTurn = true, ignoreAudio = false, endAfterSpeech = false, searching = false;
  uint32_t lastActivity = 0;
  String walkCall;
  bool light = false;
  LightSound lightDecoder;
  uint32_t readMs = 0, workMs = 0, soundSamples = 0;
  int walkCycles = 1;

  void fail(const char *why) {
    Serial.printf("TALK_ERROR %s\n", why);
    Locked l(textLock);
    aiError = screenText(why).c_str();
    if (aiError.length() > 160) aiError.remove(160);
    failed = true; open = false;
    talk = Talk::Error;
  }

  char *tx() { return (char *)txMemory + WS_HEADER_ROOM; }
  static constexpr size_t TX_ROOM = TX_BYTES - WS_HEADER_ROOM;

  bool writeAll(const uint8_t *data, size_t length) {
    while (length) {
      const int n = esp_transport_write(transport, (const char *)data, length, 5000);
      if (n <= 0) { fail("Lost the connection to the voice service."); return false; }
      data += n; length -= n;
    }
    return true;
  }
  bool sendFrame(size_t length, uint8_t opcode = 1) {
    if (!open) return false;
    size_t header;
    const uint8_t *frame = wsFrame(txMemory + WS_HEADER_ROOM, length, opcode, esp_random(), &header);
    return writeAll(frame, header + length);
  }
  bool sendText(const char *text) {
    const size_t n = strlen(text);
    memcpy(tx(), text, n);
    return sendFrame(n);
  }

  bool connect(const String &key, const String &model) {
    const AiService &service = serviceFor(key.c_str());
    failed = open = responseActive = wantResponse = userSpeaking = ignoreAudio = endAfterSpeech = searching = false;
    newTurn = true;
    walkCall = "";
    transport = esp_transport_ssl_init();
    if (!transport) { fail("Not enough memory to connect."); return false; }
    esp_transport_ssl_crt_bundle_attach(transport, esp_crt_bundle_attach);
    if (esp_transport_connect(transport, service.host, 443, 15000) < 0) { fail("Cannot reach the voice service. Check the internet connection."); return false; }
    uint8_t nonce[16]; esp_fill_random(nonce, sizeof(nonce));
    unsigned char nonceText[32]; size_t used = 0;
    mbedtls_base64_encode(nonceText, sizeof(nonceText), &used, nonce, sizeof(nonce));
    String request = String("GET ") + service.path + model + " HTTP/1.1\r\nHost: " + service.host +
      "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " +
      (const char *)nonceText + "\r\nAuthorization: Bearer " + key + "\r\n\r\n";
    if (!writeAll((const uint8_t *)request.c_str(), request.length())) return false;
    // The reply headers are about 1 kB because of cookies. rxMemory is free for now.
    size_t got = 0;
    char *end = nullptr;
    const uint32_t since = millis();
    while (!end) {
      if (got >= 8192 || millis() - since > 10000) { fail("The voice service did not answer."); return false; }
      const int n = esp_transport_read(transport, rxMemory + got, 8192 - got, 1000);
      if (n < 0) { fail("The voice service closed the connection."); return false; }
      got += n;
      rxMemory[got] = 0;
      end = strstr(rxMemory, "\r\n\r\n");
    }
    const int status = strncmp(rxMemory, "HTTP/1.1 ", 9) ? 0 : atoi(rxMemory + 9);
    if (status != 101) {
      fail(status == 401 ? "The API key was not accepted. Check it on the phone page." :
           status == 402 ? "The voice account has no credit left." :
           status == 403 ? "This key has no access to live voice." :
           status == 429 ? "The voice service is too busy. Try again soon." : "The voice service refused the connection.");
      Serial.printf("TALK_HTTP_STATUS %d\n", status);
      return false;
    }
    const size_t rest = got - (end + 4 - rxMemory);
    uint8_t *early = (uint8_t *)malloc(rest + 1);
    if (!early) { fail("Not enough memory to connect."); return false; }
    memcpy(early, end + 4, rest);
    reader.attach(rxMemory, RX_BYTES);
    String session(AI_SESSION);
    light = lightSound;
    session.replace("@SOUND@", light ? SOUND_LIGHT : SOUND_FULL);
    session.replace("@WEB@", service.webTool);
    session.replace("@NEWS@", *service.webTool ? NEWS_WITH_WEB : NEWS_WITHOUT_WEB);
    open = true;
    const bool ok = take(early, rest) && sendText(session.c_str());
    free(early);
    return ok;
  }

  bool take(const uint8_t *data, size_t count) {
    size_t at = 0;
    while (open) {
      switch (reader.feed(data, count, &at)) {
        case WsReader::More: return true;
        case WsReader::Message: handle(); reader.next(); break;
        case WsReader::Ping: memcpy(tx(), reader.controlData, reader.controlLength); sendFrame(reader.controlLength, 10); break;
        case WsReader::Closed: open = false; if (!sessionReady && !failed) fail("The voice service ended the call."); break;
        default: fail("The voice service sent something unexpected.");
      }
    }
    return false;
  }

  void loop() {
    static uint8_t chunk[4096];
    const uint32_t began = millis();
    lastActivity = began;
    while (open) {
      voiceAlive = millis();
      for (int i = 0; i < 16 && open; ++i) {
        const uint32_t before = millis();
        const int n = esp_transport_read(transport, (char *)chunk, sizeof(chunk), i ? 0 : 10);
        readMs += millis() - before;
        if (n < 0) { fail("Lost the connection to the voice service."); break; }
        if (!n || !take(chunk, n)) break;
      }
      if (!open) break;
      if (!sessionReady) {
        if (millis() - began > 10000) fail("The voice service did not start.");
        if (stopRequested.exchange(false)) break;
        continue;
      }
      if (stopRequested.exchange(false)) { dropPlayback = true; break; }
      if (interruptRequested.exchange(false) && isSpeaking()) interrupt();
      sendTypedQuestion();
      sendMicrophone();
      serviceWalk();
      if (wantResponse && !responseActive && !userSpeaking) {
        wantResponse = false;
        responseActive = true;
        sendText("{\"type\":\"response.create\"}");
      }
      const bool walking = voiceWalk.state != Walk_::None, speaking = isSpeaking();
      if (walking || speaking || responseActive || searching || userSpeaking || walkCall.length()) lastActivity = millis();
      talk = walking ? Talk::Walking : speaking ? Talk::Speaking : responseActive || searching ? Talk::Thinking : Talk::Listening;
      if (endAfterSpeech && !speaking && !responseActive) break;
      if (millis() - lastActivity > QUIET_END_MS || millis() - began > LONGEST_MS) break;
    }
  }

  void interrupt() {
    if (responseActive) { ignoreAudio = true; sendText("{\"type\":\"response.cancel\"}"); }
    audioStreaming = false;
    dropPlayback = true;
  }

  void sendTypedQuestion() {
    if (responseActive || isSpeaking()) return;
    String question;
    { Locked l(textLock); question = typedQuestion; typedQuestion = ""; }
    if (!question.length()) return;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "conversation.item.create");
    cJSON *item = cJSON_AddObjectToObject(root, "item");
    cJSON_AddStringToObject(item, "type", "message");
    cJSON_AddStringToObject(item, "role", "user");
    cJSON *part = cJSON_CreateObject();
    cJSON_AddStringToObject(part, "type", "input_text");
    cJSON_AddStringToObject(part, "text", question.c_str());
    cJSON_AddItemToArray(cJSON_AddArrayToObject(item, "content"), part);
    if (cJSON_PrintPreallocated(root, tx(), 4096, false) && sendFrame(strlen(tx()))) { newTurn = true; wantResponse = true; }
    cJSON_Delete(root);
  }

  void sendMicrophone() {
    static int16_t samples[2400];
    if (micRing.available() < 2400) return;
    const uint32_t n = micRing.read(samples, 2400);  // 100 ms
    if (isSpeaking()) return;
    int used = snprintf(tx(), 64, "{\"type\":\"input_audio_buffer.append\",\"audio\":\"");
    used += appendBase64(used, (const uint8_t *)samples, n * 2);
    memcpy(tx() + used, "\"}", 2);
    sendFrame(used + 2);
  }
  size_t appendBase64(size_t at, const uint8_t *data, size_t length) {
    size_t written = 0;
    if (mbedtls_base64_encode((unsigned char *)tx() + at, TX_ROOM - at - 16, &written, data, length)) return 0;
    return written;
  }

  void sendToolResult(const char *callId, const char *result) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "conversation.item.create");
    cJSON *item = cJSON_AddObjectToObject(root, "item");
    cJSON_AddStringToObject(item, "type", "function_call_output");
    cJSON_AddStringToObject(item, "call_id", callId);
    cJSON_AddStringToObject(item, "output", result);
    if (cJSON_PrintPreallocated(root, tx(), 4096, false)) sendFrame(strlen(tx()));
    cJSON_Delete(root);
  }

  bool sendPicture() {
    if (!cameraReady || xSemaphoreTake(cameraLock, pdMS_TO_TICKS(1000)) != pdTRUE) return false;
    camera_fb_t *frame = esp_camera_fb_get();
    size_t used = snprintf(tx(), 256, "{\"type\":\"conversation.item.create\",\"item\":{\"type\":\"message\",\"role\":\"user\",\"content\":[{\"type\":\"input_text\",\"text\":\"Camera picture, taken now.\"},{\"type\":\"input_image\",\"image_url\":\"data:image/jpeg;base64,");
    const size_t picture = frame ? appendBase64(used, frame->buf, frame->len) : 0;
    if (frame) esp_camera_fb_return(frame);
    xSemaphoreGive(cameraLock);
    if (!picture) return false;
    used += picture;
    memcpy(tx() + used, "\"}]}}", 5);
    return sendFrame(used + 5);
  }

  void describeDistance(char *out, size_t size) {
    const PathGuard::State state = pathState();
    if (state == PathGuard::Fault) snprintf(out, size, "the distance sensor is not answering");
    else if (pathDistance() >= PathGuard::FAR_CM) snprintf(out, size, "nothing detected ahead");
    else snprintf(out, size, "nearest thing ahead is %.0f cm away", pathDistance());
  }

  void callTool(const char *name, const char *callId, const char *arguments) {
    if (!strncmp(name, "openrouter", 10)) return;  // the service runs these itself
    Serial.printf("TALK_TOOL %s %s\n", name, arguments);
    char distance[64], result[96];
    if (!strcmp(name, "look")) {
      // The picture must follow its tool result, so test the camera first.
      sendToolResult(callId, cameraReady ? "The picture follows. If none arrives, the camera failed." : "The camera is not working.");
      if (cameraReady) sendPicture();
      wantResponse = true;
    } else if (!strcmp(name, "get_distance")) {
      describeDistance(distance, sizeof(distance));
      sendToolResult(callId, distance);
      wantResponse = true;
    } else if (!strcmp(name, "walk_forward")) {
      if (walkCall.length() || voiceWalk.state != Walk_::None) { sendToolResult(callId, "refused: already walking"); wantResponse = true; return; }
      cJSON *args = cJSON_Parse(arguments);
      const cJSON *cycles = cJSON_GetObjectItem(args, "step_cycles");
      walkCycles = cJSON_IsNumber(cycles) ? constrain(cycles->valueint, 1, 5) : 1;
      cJSON_Delete(args);
      walkCall = callId;  // starts once Cece has finished speaking
    } else if (!strcmp(name, "end_conversation")) {
      endAfterSpeech = true;
    } else {
      snprintf(result, sizeof(result), "unknown tool");
      sendToolResult(callId, result);
      wantResponse = true;
    }
  }

  void serviceWalk() {
    const Walk_ state = voiceWalk.state;
    if (state == Walk_::None) {
      if (!walkCall.length() || isSpeaking()) return;
      voiceWalk.cycles = walkCycles;
      voiceWalk.cancel = userSpeaking;
      voiceWalk.state = Walk_::Requested;
    } else if (state == Walk_::Finished) {
      char distance[64], result[256];
      describeDistance(distance, sizeof(distance));
      snprintf(result, sizeof(result), "%s; %s", (const char *)voiceWalk.result, distance);
      Serial.printf("TALK_WALK %s\n", result);
      const bool interrupted = voiceWalk.cancel;
      voiceWalk.state = Walk_::None;
      sendToolResult(walkCall.c_str(), result);
      walkCall = "";
      // If the person spoke, their words bring the next answer.
      if (!interrupted) { sendPicture(); wantResponse = true; }
    }
  }

  static const char *text(const cJSON *object, const char *name) {
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItem(object, name));
    return value ? value : "";
  }

  void handle() {
    cJSON *event = cJSON_ParseWithLength(reader.buffer, reader.length);
    if (!event) { fail("The voice service sent something unreadable."); return; }
    const char *type = text(event, "type");
    if (!strcmp(type, "response.output_audio.delta")) playDelta(text(event, "delta"));
    else if (!strcmp(type, "response.output_audio_transcript.delta")) addText(text(event, "delta"));
    else if (!strcmp(type, "session.updated")) {
      if (!sessionReady) {
        micRing.drop();
        queueTone(660, 90); queueTone(990, 120);  // "your turn"
        sessionReady = true;
        Serial.println("TALK ready");
      }
    } else if (!strcmp(type, "input_audio_buffer.speech_started")) {
      userSpeaking = true; newTurn = true;
      if (walkCall.length()) voiceWalk.cancel = true;
    } else if (!strcmp(type, "input_audio_buffer.speech_stopped")) userSpeaking = false;
    else if (!strcmp(type, "response.created")) { responseActive = true; wantResponse = ignoreAudio = searching = false; arrivalCount = 0; soundSamples = readMs = workMs = 0; lightDecoder.reset(); }
    // OpenRouter runs its own web search and then continues the answer.
    else if (!strcmp(type, "openrouter.tool_call.started")) searching = true;
    else if (!strcmp(type, "openrouter.tool_call.cancelled")) searching = false;
    else if (!strcmp(type, "response.done")) finishResponse(cJSON_GetObjectItem(event, "response"));
    else if (!strcmp(type, "error")) {
      const cJSON *error = cJSON_GetObjectItem(event, "error");
      const char *code = text(error, "code"), *message = text(error, "message");
      Serial.printf("TALK_SERVICE_ERROR %s\n", code);
      // "session_option_ignored" only means a tuning setting had no effect.
      if (!explain(code) && !sessionReady && strcmp(code, "session_option_ignored")) fail(message);
    }
    cJSON_Delete(event);
  }

  // Account problems end the conversation with a plain message.
  bool explain(const char *code) {
    if (!strcmp(code, "invalid_api_key")) fail("The API key was not accepted. Check it on the phone page.");
    else if (!strcmp(code, "insufficient_quota") || !strcmp(code, "budget_exhausted")) fail("The voice account has no credit left.");
    else if (!strcmp(code, "model_not_found")) fail("This API key cannot use the chosen voice model.");
    else return false;
    return true;
  }

  void playDelta(const char *base64) {
    if (ignoreAudio) return;
    if (!audioStreaming) {
      audioStreaming = true;
      userSpeaking = false;
      sendText("{\"type\":\"input_audio_buffer.clear\"}");
    }
    const size_t length = strlen(base64);
    const uint32_t workStart = millis();
    static int16_t samples[1536];
    static int16_t wide[9216];
    for (size_t at = 0; at < length && open; at += 4096) {  // 4096 letters = 3072 bytes
      size_t bytes = 0;
      if (mbedtls_base64_decode((unsigned char *)samples, sizeof(samples), &bytes,
                                (const unsigned char *)base64 + at, min(size_t(4096), length - at))) return;
      const int16_t *sound = light ? wide : samples;
      uint32_t n = light ? lightDecoder.convert((const uint8_t *)samples, bytes, wide) : bytes / 2, done = 0;
      while (done < n && !stopRequested && !interruptRequested) {
        done += playRing.write(sound + done, n - done);
        voiceAlive = millis();
        if (done < n) delay(20);  // the queue holds 40 s; wait for room
      }
      answerQueued += done;
      soundSamples += done;
    }
    workMs += millis() - workStart;
    const int k = arrivalCount;
    if (k < 80) { arrivals[k] = {millis(), soundSamples / (AI_RATE / 1000), length, readMs, workMs}; arrivalCount = k + 1; }
  }

  void addText(const char *delta) {
    if (ignoreAudio) return;
    Locked l(textLock);
    if (newTurn || answerText.size() > MAX_ANSWER) {
      answerText.clear();
      answerQueued = playRing.available();
      answerPlayed = 0;
      soundGaps = 0; soundLowMs = 9999;
      newTurn = false;
    }
    answerText += screenText(delta);
  }

  void finishResponse(const cJSON *response) {
    responseActive = audioStreaming = false;
    const char *status = text(response, "status");
    if (!strcmp(status, "failed")) {
      const cJSON *error = cJSON_GetObjectItem(cJSON_GetObjectItem(response, "status_details"), "error");
      Serial.printf("TALK_RESPONSE_FAILED %s\n", text(error, "code"));
      if (!explain(text(error, "code"))) fail("The voice service could not answer. Try again.");
      return;
    }
    if (!strcmp(status, "cancelled")) { dropPlayback = true; return; }
    if (strcmp(status, "completed")) return;
    { Locked l(textLock); if (!answerText.empty()) answerText += ' '; }
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItem(response, "output"))
      if (!strcmp(text(item, "type"), "function_call"))
        callTool(text(item, "name"), text(item, "call_id"), text(item, "arguments"));
    const cJSON *usage = cJSON_GetObjectItem(response, "usage");
    Serial.printf("TALK_USAGE sound_gaps=%u low_ms=%u in=%d out=%d\n", soundGaps.load(), soundLowMs.load(), (int)cJSON_GetNumberValue(cJSON_GetObjectItem(usage, "input_tokens")),
                  (int)cJSON_GetNumberValue(cJSON_GetObjectItem(usage, "output_tokens")));
  }
};

void voiceTask(void *) {
  static Conversation conversation;
  uint32_t errorSince = 0;
  for (;;) {
    voiceAlive = millis();
    stopRequested = interruptRequested = false;
    if (startRequested.exchange(false) && haveKey) {
      conversation.run();
      startRequested = false;
      errorSince = millis();
    }
    // Show an error for a while, then go back to the resting face.
    if (talk != Talk::Error || millis() - errorSince > 12000) talk = haveKey ? Talk::Idle : Talk::NoKey;
    delay(50);
  }
}

void setupVoice() {
  textLock = xSemaphoreCreateMutex();
  aiPrefs.begin("cece-ai", false);
  // A new key in secrets.h replaces the saved one once. After that a key saved on
  // the phone page is kept until secrets.h changes again.
  if (sizeof(CECE_AI_KEY) > 1 && aiPrefs.getString("seed", "") != CECE_AI_KEY &&
      aiPrefs.putString("key", CECE_AI_KEY) && aiPrefs.putString("seed", CECE_AI_KEY))
    Serial.println("VOICE_KEY updated from secrets.h");
  aiKey = aiPrefs.getString("key", "");
  aiModel = aiPrefs.getString("model", AI_MODELS[0]);
  speakerVolume = constrain(aiPrefs.getInt("volume", 80), 0, 100);
  micGain = constrain(aiPrefs.getInt("gain", 4), 1, 16);
  handStart = aiPrefs.getBool("hand", true);
  lightSound = aiPrefs.getBool("light", true);  // full quality needs more data than Cece's Wi-Fi delivered
  haveKey = aiKey.length() > 0;
  int16_t *play = (int16_t *)heap_caps_malloc(PLAY_SAMPLES * 2, MALLOC_CAP_SPIRAM);
  int16_t *mic = (int16_t *)heap_caps_malloc(MIC_SAMPLES * 2, MALLOC_CAP_SPIRAM);
  rxMemory = (char *)heap_caps_malloc(RX_BYTES, MALLOC_CAP_SPIRAM);
  txMemory = (uint8_t *)heap_caps_malloc(TX_BYTES, MALLOC_CAP_SPIRAM);
  if (!textLock || !play || !mic || !rxMemory || !txMemory) {
    haveKey = false;
    Serial.println("VOICE_MEMORY_ERROR: enable OPI PSRAM in Tools");
    return;
  }
  playRing.attach(play, PLAY_SAMPLES);
  micRing.attach(mic, MIC_SAMPLES);
  xTaskCreatePinnedToCore(speakerTask, "cece-speaker", 4096, nullptr, 5, nullptr, 0);
  xTaskCreatePinnedToCore(micTask, "cece-mic", 4096, nullptr, 4, nullptr, 0);
  xTaskCreatePinnedToCore(voiceTask, "cece-voice", 12288, nullptr, 2, nullptr, 1);
}

// GET /timing: arrival time, sound so far, letters, time reading, time working.
esp_err_t timingHandler(httpd_req_t *req) {
  String out = "ms,sound_ms,letters,read_ms,work_ms\n";
  for (int i = 0; i < arrivalCount && i < 80; ++i) {
    char line[80];
    const Arrival &a = arrivals[i];
    snprintf(line, sizeof(line), "%u,%u,%u,%u,%u\n", a.at - arrivals[0].at, a.soundMs, a.letters, a.readMs, a.workMs);
    out += line;
  }
  httpd_resp_set_type(req, "text/plain");
  return httpd_resp_send(req, out.c_str(), out.length());
}

// Phone page: POST /ai, protected by the same page token as the servo commands.
esp_err_t aiHandler(httpd_req_t *req) {
  char token[40] = {};
  if (httpd_req_get_hdr_value_str(req, "X-Cece-Control", token, sizeof(token)) != ESP_OK || servoControlToken != token)
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Refresh Cece's page.");
  if (req->content_len <= 0 || req->content_len > 700) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request.");
  char raw[701];
  size_t used = 0;
  while (used < req->content_len) {
    const int n = httpd_req_recv(req, raw + used, req->content_len - used);
    if (n <= 0) return httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "Request timed out.");
    used += n;
  }
  raw[used] = 0;
  const String body(raw), action = formField(body, "action"), value = formField(body, "value");
  memset(raw, 0, sizeof(raw));
  const int number = value.toInt();
  if (action == "ask") {
    if (!haveKey) return unavailable(req, "Save an API key first.");
    if (!value.length()) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Type a question.");
    { Locked l(textLock); typedQuestion = value; }
    if (talk == Talk::Idle || talk == Talk::Error) startRequested = true;
  } else if (action == "light") { lightSound = number == 1; aiPrefs.putBool("light", number == 1); }
  else if (action == "start") {
    if (!haveKey) return unavailable(req, "Save an API key first.");
    startRequested = true;
  } else if (action == "stop") { startRequested = false; stopRequested = true; voiceWalk.cancel = true; }
  else if (action == "key") {
    // Only letters, digits, - and _ can be in a key; anything else could change the request.
    bool good = value.length() == 0 || (value.startsWith("sk-") && value.length() >= 20 && value.length() <= 400);
    for (char c : value) good = good && (isalnum((unsigned char)c) || c == '-' || c == '_');
    if (!good) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "That does not look like an OpenRouter or OpenAI key (they start with sk-).");
    if (value.length()) { if (aiPrefs.putString("key", value) != value.length()) return unavailable(req, "The key could not be saved."); }
    else aiPrefs.remove("key");
    Locked l(textLock);
    aiKey = value;
    haveKey = value.length() > 0 && txMemory;
  } else if (action == "model") {
    bool known = false;
    for (const char *model : AI_MODELS) known = known || value == model;
    if (!known) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Unknown model.");
    aiPrefs.putString("model", value);
    Locked l(textLock);
    aiModel = value;
  } else if (action == "volume" && number >= 0 && number <= 100) { speakerVolume = number; aiPrefs.putInt("volume", number); }
  else if (action == "gain" && number >= 1 && number <= 16) { micGain = number; aiPrefs.putInt("gain", number); }
  else if (action == "hand") { handStart = number == 1; aiPrefs.putBool("hand", number == 1); }
  else if (action == "voiceWalk") voiceWalkAllowed = number == 1;
  else if (action == "obstacle") obstacleStop = number == 1;
  else return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Unknown request.");
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_sendstr(req, "{\"accepted\":true}");
}
