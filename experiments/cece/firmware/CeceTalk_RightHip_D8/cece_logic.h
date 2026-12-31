#pragma once
// Plain C++ parts of Cece's talking firmware. No Arduino code here, so
// tests/test_logic.cpp can check them on a PC.
#include <atomic>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>

// One writer task, one reader task. The counters only grow, so the reader can
// also drop everything queued so far without locking.
class AudioRing {
 public:
  void attach(int16_t *memory, uint32_t samples) { data = memory; capacity = samples; }
  uint32_t available() const { return written.load() - read_.load(); }
  uint32_t space() const { return capacity - available(); }
  uint32_t write(const int16_t *in, uint32_t count) {
    if (count > space()) count = space();
    uint32_t at = position;
    for (uint32_t i = 0; i < count; ++i) { data[at] = in[i]; if (++at == capacity) at = 0; }
    position = at;
    written.fetch_add(count);
    return count;
  }
  uint32_t read(int16_t *out, uint32_t count) {
    if (count > available()) count = available();
    uint32_t at = readPosition;
    for (uint32_t i = 0; i < count; ++i) { out[i] = data[at]; if (++at == capacity) at = 0; }
    readPosition = at;
    read_.fetch_add(count);
    return count;
  }
  void drop() {  // reader side only
    const uint32_t count = available();
    readPosition = (readPosition + count) % capacity;
    read_.fetch_add(count);
  }
 private:
  int16_t *data = nullptr;
  uint32_t capacity = 0, position = 0, readPosition = 0;
  std::atomic<uint32_t> written{0}, read_{0};
};

// 16 kHz microphone -> 24 kHz voice service: removes the microphone's constant
// offset, applies gain, then interpolates three samples from every two.
class MicConverter {
 public:
  // out needs room for count * 3 / 2 + 1 samples.
  size_t convert(const int16_t *in, size_t count, float gain, int16_t *out) {
    size_t made = 0;
    for (size_t i = 0; i < count; ++i) {
      offset += (in[i] - offset) * 0.005f;
      float v = (in[i] - offset) * gain;
      v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
      for (; phase < 3; phase += 2) out[made++] = int16_t(previous + (v - previous) * phase / 3.0f);
      phase -= 3;
      previous = v;
    }
    return made;
  }
 private:
  float offset = 0, previous = 0;
  int phase = 0;
};

// G.711 u-law at 8 kHz -> 24 kHz, three samples for each byte.
class LightSound {
 public:
  void reset() { previous = 0; }
  size_t convert(const uint8_t *in, size_t count, int16_t *out) {
    for (size_t i = 0; i < count; ++i) {
      const uint8_t u = ~in[i];
      const int size = ((((u & 15) << 3) + 132) << ((u >> 4) & 7)) - 132;
      const int v = u & 0x80 ? -size : size;
      *out++ = int16_t(previous + (v - previous) / 3);
      *out++ = int16_t(previous + (v - previous) * 2 / 3);
      *out++ = int16_t(v);
      previous = v;
    }
    return count * 3;
  }
 private:
  int previous = 0;
};

// Reads the frames a WebSocket server sends, in pieces of any size.
class WsReader {
 public:
  enum Result { More, Message, Ping, Closed, TooBig, Bad };
  void attach(char *memory, size_t size) { buffer = memory; capacity = size; reset(); }
  void reset() { headerUsed = 0; inPayload = false; length = 0; controlLength = 0; }
  // Consumes input from *at on. Stops after each complete message or ping.
  // Take the message (buffer, length) before calling again, then call next().
  Result feed(const uint8_t *in, size_t count, size_t *at) {
    while (*at < count || (inPayload && !remaining)) {
      if (!inPayload) {
        header[headerUsed++] = in[(*at)++];
        if (headerUsed < 2) continue;
        if (header[1] & 0x80) return Bad;  // a server must not mask
        const uint8_t size = header[1] & 0x7f;
        const size_t needed = size == 126 ? 4 : size == 127 ? 10 : 2;
        if (headerUsed < needed) continue;
        remaining = size;
        if (needed > 2) { remaining = 0; for (size_t i = 2; i < needed; ++i) remaining = remaining << 8 | header[i]; }
        opcode = header[0] & 0x0f;
        fin = header[0] & 0x80;
        control = opcode & 0x08;
        headerUsed = 0;
        if (control && (remaining > 125 || !fin)) return Bad;
        if (!control && opcode > 2) return Bad;
        // Keep one spare byte so the message can be ended with a zero.
        if (!control && length + remaining >= capacity) return TooBig;
        if (control) controlLength = 0;
        inPayload = true;
      }
      size_t n = count - *at;
      if (n > remaining) n = size_t(remaining);
      if (control) { memcpy(controlData + controlLength, in + *at, n); controlLength += n; }
      else { memcpy(buffer + length, in + *at, n); length += n; }
      *at += n;
      remaining -= n;
      if (remaining) continue;
      inPayload = false;
      if (control) {
        if (opcode == 8) return Closed;
        if (opcode == 9) return Ping;
      } else if (fin) { buffer[length] = 0; return Message; }
    }
    return More;
  }
  void next() { length = 0; }
  char *buffer = nullptr;
  size_t length = 0;
  uint8_t controlData[125];
  size_t controlLength = 0;
 private:
  size_t capacity = 0, headerUsed = 0;
  uint8_t header[10], opcode = 0;
  uint64_t remaining = 0;
  bool inPayload = false, fin = false, control = false;
};

constexpr size_t WS_HEADER_ROOM = 14;
// Masks the payload in place and writes the header just before it.
// Returns where the finished frame starts; its size is header + length.
inline uint8_t *wsFrame(uint8_t *payload, size_t length, uint8_t opcode, uint32_t mask, size_t *headerSize) {
  uint8_t key[4];
  memcpy(key, &mask, 4);
  for (size_t i = 0; i < length; ++i) payload[i] ^= key[i & 3];
  const size_t extra = length < 126 ? 0 : length < 65536 ? 2 : 8;
  *headerSize = 2 + extra + 4;
  uint8_t *start = payload - *headerSize;
  start[0] = 0x80 | opcode;
  start[1] = 0x80 | (extra == 0 ? uint8_t(length) : extra == 2 ? 126 : 127);
  for (size_t i = 0; i < extra; ++i) start[1 + extra - i] = uint8_t(uint64_t(length) >> (8 * i));
  memcpy(start + 2 + extra, key, 4);
  return start;
}

// The screen font has plain ASCII letters only.
inline std::string screenText(const char *utf8) {
  static const char *const LATIN =  // U+00C0..U+00FF
      "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
  std::string out;
  for (const uint8_t *p = (const uint8_t *)utf8; *p;) {
    uint32_t c = *p++;
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (more) c &= 0x3f >> more;
    while (more-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
    if (c == '\n' || c == '\t' || c == 0xa0) out += ' ';
    else if (c >= 32 && c < 127) out += char(c);
    else if (c == 0x2018 || c == 0x2019) out += '\'';
    else if (c == 0x201c || c == 0x201d) out += '"';
    else if (c >= 0x2010 && c <= 0x2015) out += '-';
    else if (c == 0x2026) out += "...";
    else if (c == 0xb0) out += " deg";
    else if (c == 0xd7) out += 'x';
    else if (c >= 0xc0 && c <= 0xff) out += LATIN[c - 0xc0];
  }
  return out;
}

// Breaks text into lines no wider than maxWidth. A word that is too long for
// one line is split.
template <typename Width>
std::vector<std::string> wrapText(const std::string &text, int maxWidth, Width charWidth) {
  std::vector<std::string> lines;
  std::string line, word;
  int lineWidth = 0, wordWidth = 0;
  const auto endLine = [&] { if (!line.empty()) lines.push_back(line); line.clear(); lineWidth = 0; };
  const auto endWord = [&] {
    if (word.empty()) return;
    const int gap = line.empty() ? 0 : charWidth(' ');
    if (!line.empty() && lineWidth + gap + wordWidth > maxWidth) endLine();
    if (!line.empty()) { line += ' '; lineWidth += gap; }
    line += word; lineWidth += wordWidth;
    word.clear(); wordWidth = 0;
  };
  for (char c : text) {
    if (c == ' ') { endWord(); continue; }
    const int w = charWidth(c);
    if (wordWidth + w > maxWidth) { endWord(); endLine(); }
    word += c; wordWidth += w;
  }
  endWord();
  endLine();
  return lines;
}

enum class Range : uint8_t { OpenWire, NoSensor, StuckHigh, Far, Measured };

// Decides from the distance readings whether the way ahead is clear.
class PathGuard {
 public:
  static constexpr float STOP_CM = 25, START_CM = 35, FAR_CM = 400;
  enum State { Clear, Blocked, Fault };
  void update(Range range, float cm, uint32_t now) {
    lastUpdate = now;
    if (range != Range::Far && range != Range::Measured) {
      if (faults < 3) ++faults;
      return;
    }
    faults = 0;
    recent[at] = range == Range::Far ? FAR_CM : cm;
    at = (at + 1) % 3;
    if (count < 3) ++count;
  }
  float distance() const {  // middle of the last three, so one odd echo is ignored
    const float a = recent[0], b = recent[1], c = recent[2];
    const float low = a < b ? a : b, high = a < b ? b : a;
    return c < low ? low : c > high ? high : c;
  }
  State state(uint32_t now, bool starting = false) const {
    if (count < 3 || faults >= 3 || now - lastUpdate > 500) return Fault;
    return distance() <= (starting ? START_CM : STOP_CM) ? Blocked : Clear;
  }
 private:
  float recent[3] = {0, 0, 0};
  int at = 0, count = 0, faults = 0;
  uint32_t lastUpdate = 0;
};

// A hand held close to the distance sensor starts a conversation, or stops
// Cece talking. Something must first be away from the sensor, so standing in
// front of a wall does not set it off.
class HandSignal {
 public:
  bool update(float cm, uint32_t now) {
    if (cm >= 20) { armed = true; since = 0; return false; }
    if (cm > 10 || !armed) { since = 0; return false; }
    if (!since) { since = now ? now : 1; return false; }
    if (now - since < 600) return false;
    armed = false; since = 0;
    return true;
  }
 private:
  bool armed = false;
  uint32_t since = 0;
};

// Walking ends only where the gait has both feet flat: 1 s settling, the
// start-up phase, then whole cycles.
inline uint32_t walkMillis(int cycles, uint32_t startupFrames, uint32_t cycleFrames, uint32_t frameMs) {
  cycles = cycles < 1 ? 1 : cycles > 5 ? 5 : cycles;
  return 1000 + (startupFrames + cycles * cycleFrames) * frameMs;
}
