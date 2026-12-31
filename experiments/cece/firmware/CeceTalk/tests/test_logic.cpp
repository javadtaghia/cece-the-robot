// PC checks for cece_logic.h:  g++ -std=c++17 -Wall -fsanitize=address,undefined test_logic.cpp -o t && ./t
#include <cassert>
#include <cmath>
#include <cstdio>
#include "../cece_logic.h"

static std::vector<uint8_t> serverFrame(int opcode, bool fin, const std::string &body) {
  std::vector<uint8_t> f{uint8_t(opcode | (fin ? 0x80 : 0))};
  if (body.size() < 126) f.push_back(body.size());
  else if (body.size() < 65536) { f.push_back(126); f.push_back(body.size() >> 8); f.push_back(body.size()); }
  else { f.push_back(127); for (int i = 7; i >= 0; --i) f.push_back(uint64_t(body.size()) >> (8 * i)); }
  f.insert(f.end(), body.begin(), body.end());
  return f;
}

int main() {
  {  // light sound: known u-law values, three samples out for each byte, smooth steps
    LightSound d; int16_t o[12]; const uint8_t in[] = {0xFF, 0x80, 0x00, 0x7F};
    assert(d.convert(in, 4, o) == 12);
    assert(o[2] == 0 && o[5] == 32124 && o[8] == -32124 && o[11] == 0);
    assert(o[3] == 10708 && o[4] == 21416);
  }
  {  // ring: wrap, overflow, drop
    int16_t mem[7]; AudioRing r; r.attach(mem, 7);
    int16_t next = 0, expect = 0;
    for (int k = 0; k < 500; ++k) {
      int16_t in[5], out[5];
      for (int i = 0; i < 5; ++i) in[i] = next + i;
      next += r.write(in, 1 + k % 5);
      const uint32_t n = r.read(out, 1 + (k * 3) % 5);
      for (uint32_t i = 0; i < n; ++i) assert(out[i] == expect++);
    }
    r.drop(); assert(r.available() == 0 && r.space() == 7);
    int16_t a[7] = {1,2,3,4,5,6,7}, b[7];
    assert(r.write(a, 7) == 7 && r.write(a, 1) == 0 && r.read(b, 7) == 7 && !memcmp(a, b, 14));
  }
  {  // 16k -> 24k keeps pitch, removes offset, clips instead of wrapping
    MicConverter c; std::vector<int16_t> out;
    for (int block = 0; block < 100; ++block) {
      int16_t in[320], made[482];
      for (int i = 0; i < 320; ++i) in[i] = 1500 + 3000 * sin(2 * M_PI * 440 * (block * 320 + i) / 16000);
      const size_t n = c.convert(in, 320, 2, made); assert(n <= 481);
      out.insert(out.end(), made, made + n);
    }
    assert(std::abs(int(out.size()) - 48000) <= 2);
    int crossings = 0; double mean = 0; int peak = 0;
    for (size_t i = 24000; i < out.size(); ++i) { crossings += out[i - 1] < 0 && out[i] >= 0; mean += out[i]; peak = std::max(peak, std::abs(int(out[i]))); }
    assert(std::abs(crossings - 440) <= 2 && std::fabs(mean / 24000) < 100 && std::abs(peak - 6000) < 200);
    int16_t loud[320], made[482];
    for (int i = 0; i < 320; ++i) loud[i] = i % 40 < 20 ? 30000 : -30000;
    const size_t n = MicConverter().convert(loud, 320, 16, made);
    for (size_t i = 3; i < n; ++i) if (i % 60 > 5 && i % 60 < 25) assert(made[i] > 30000);
  }
  {  // WebSocket: every size class, fragments, ping between them, any chunking
    const std::string big(70000, 'b'), mid(300, 'm');
    std::vector<uint8_t> all;
    for (auto f : {serverFrame(1, true, "hi"), serverFrame(1, false, mid), serverFrame(9, true, "p"), serverFrame(0, true, "end"),
                   serverFrame(1, true, big), serverFrame(9, true, ""), serverFrame(1, true, ""), serverFrame(8, true, "xx")})
      all.insert(all.end(), f.begin(), f.end());
    for (size_t piece : {size_t(1), size_t(3), size_t(1000), all.size()}) {
      std::vector<char> mem(80000); WsReader r; r.attach(mem.data(), mem.size());
      std::vector<std::string> got; int pings = 0; bool closed = false;
      for (size_t s = 0; s < all.size() && !closed; s += piece) {
        size_t at = 0; const size_t n = std::min(piece, all.size() - s);
        for (bool more = true; more && !closed;) switch (r.feed(&all[s], n, &at)) {
          case WsReader::More: more = false; break;
          case WsReader::Message: got.emplace_back(r.buffer, r.length); r.next(); break;
          case WsReader::Ping: ++pings; break;
          case WsReader::Closed: closed = true; break;
          default: assert(false);
        }
      }
      assert(closed && pings == 2 && got.size() == 4 && got[0] == "hi" && got[1] == mid + "end" && got[2] == big && got[3].empty());
    }
    char small[100]; WsReader r; r.attach(small, 100); size_t at = 0;
    auto f = serverFrame(1, true, mid); assert(r.feed(f.data(), f.size(), &at) == WsReader::TooBig);
  }
  for (size_t n : {size_t(0), size_t(5), size_t(125), size_t(126), size_t(65535), size_t(65536)}) {  // client frames
    std::vector<uint8_t> mem(WS_HEADER_ROOM + n);
    for (size_t i = 0; i < n; ++i) mem[WS_HEADER_ROOM + i] = uint8_t(i * 7);
    size_t h; uint8_t *f = wsFrame(mem.data() + WS_HEADER_ROOM, n, 1, 0x12345678, &h);
    assert(f >= mem.data() && f + h == mem.data() + WS_HEADER_ROOM && f[0] == 0x81 && (f[1] & 0x80));
    uint64_t len = f[1] & 0x7f; size_t p = 2;
    if (len > 125) { const int e = len == 126 ? 2 : 8; len = 0; while (p < size_t(2 + e)) len = len << 8 | f[p++]; }
    assert(len == n && p + 4 == h);
    for (size_t i = 0; i < n; ++i) assert(uint8_t(f[h + i] ^ f[p + (i & 3)]) == uint8_t(i * 7));
  }
  assert(screenText("It\u2019s 21\u00b0 \u2014 caf\u00e9\u2026 \U0001F600ok") == "It's 21 deg - cafe... ok");
  {
    const auto one = [](char) { return 1; };
    const auto l = wrapText("Hello there my friend abcdefghijklmno end", 10, one);
    for (auto &s : l) assert(s.size() <= 10);
    assert(l[0] == "Hello" && l[1] == "there my" && l[2] == "friend" && l[3] == "abcdefghij" && l[4] == "klmno end");
    assert(wrapText("  ", 10, one).empty());
  }
  {  // walking stops for obstacles, silence and faults
    PathGuard g; assert(g.state(0) == PathGuard::Fault);
    uint32_t t = 1000; const auto feed = [&](Range r, float cm) { g.update(r, cm, t += 70); };
    for (int i = 0; i < 3; ++i) feed(Range::Far, 0);
    assert(g.state(t) == PathGuard::Clear);
    feed(Range::Measured, 5); assert(g.state(t) == PathGuard::Clear);    // one odd echo
    feed(Range::Measured, 20); assert(g.state(t) == PathGuard::Blocked);  // two in a row
    for (int i = 0; i < 3; ++i) feed(Range::Measured, 30);
    assert(g.state(t) == PathGuard::Clear && g.state(t, true) == PathGuard::Blocked);
    assert(g.state(t + 501) == PathGuard::Fault);
    feed(Range::NoSensor, 0); feed(Range::NoSensor, 0); assert(g.state(t) == PathGuard::Clear);
    feed(Range::OpenWire, 0); assert(g.state(t) == PathGuard::Fault);
    feed(Range::Far, 0); assert(g.state(t) == PathGuard::Clear);
  }
  {  // hand signal: needs open space first, then 0.6 s close; fires once
    HandSignal h; uint32_t t = 100; int fired = 0;
    for (int i = 0; i < 50; ++i) fired += h.update(5, t += 70);
    assert(fired == 0);
    h.update(100, t += 70);
    for (int i = 0; i < 50; ++i) fired += h.update(5, t += 70);
    assert(fired == 1);
    h.update(100, t += 70); h.update(5, t += 70); h.update(15, t += 70);
    for (int i = 0; i < 8; ++i) fired += h.update(5, t += 70);
    assert(fired == 1);
  }
  assert(walkMillis(0, 152, 152, 20) == 7080 && walkMillis(5, 152, 152, 20) == 19240 && walkMillis(99, 152, 152, 20) == 19240);
  puts("all logic checks passed");
}
