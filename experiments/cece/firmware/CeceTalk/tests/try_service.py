"""Talk to the voice service from the PC with the settings compiled into Cece.

Uses the key in secrets.h (never printed) and costs a few cents a run.
Windows' own voice asks the questions; tool calls get made-up results.
  python tests/try_service.py [picture.jpg]
"""
import base64, json, os, re, socket, ssl, struct, subprocess, sys, tempfile, time, wave
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
KEY = re.search(r'CECE_AI_KEY "([^"]+)"', (HERE / "secrets.h").read_text()).group(1)
SOURCE = (HERE / "ai_service.h").read_text(encoding="utf-8")
ROUTER = KEY.startswith("sk-or-")
name = "OPENROUTER" if ROUTER else "OPENAI"
HOST, PATH = re.search(name + r' = \{"[^"]+", "([^"]+)", "([^"]+)"', SOURCE).groups()
MODEL = re.search(r'AI_MODELS\[\] = \{"([^"]+)"', SOURCE).group(1)
raw = re.findall(r'R"JSON\((.*?)\)JSON"', SOURCE, re.S)
session = next(r for r in raw if "session.update" in r).replace("@WEB@", raw[0] if ROUTER else "").replace(
    "@NEWS@", re.search(r'NEWS_WITH(?:OUT)?_WEB\[\] = "([^"]+)"', SOURCE[SOURCE.index("NEWS_WITH_WEB" if ROUTER else "NEWS_WITHOUT_WEB") - 15:]).group(1))
session = session.replace("@SOUND@", '{"type":"audio/pcm","rate":24000}')
json.loads(session)


class Socket:
    def __init__(self):
        self.s = ssl.create_default_context().wrap_socket(socket.create_connection((HOST, 443), 15), server_hostname=HOST)
        self.s.sendall((f"GET {PATH}{MODEL} HTTP/1.1\r\nHost: {HOST}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: {base64.b64encode(os.urandom(16)).decode()}\r\n"
                        f"Authorization: Bearer {KEY}\r\n\r\n").encode())
        self.data = b""
        while b"\r\n\r\n" not in self.data:
            self.data += self.s.recv(4096)
        head, self.data = self.data.split(b"\r\n\r\n", 1)
        print("handshake:", head.split(b"\r\n")[0].decode(), f"({len(head) + 4} header bytes)")
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise SystemExit(self.data[:600].decode(errors="replace"))
        self.parts = b""

    def send(self, text, opcode=1):
        body = text.encode() if isinstance(text, str) else text
        n, mask = len(body), os.urandom(4)
        size = bytes([128 | n]) if n < 126 else b"\xfe" + struct.pack(">H", n) if n < 65536 else b"\xff" + struct.pack(">Q", n)
        key = (mask * (n // 4 + 1))[:n]
        self.s.sendall(bytes([128 | opcode]) + size + mask + (int.from_bytes(body, "big") ^ int.from_bytes(key, "big")).to_bytes(n, "big"))

    def event(self, wait):
        """One event, or None after `wait` seconds."""
        self.s.settimeout(wait)
        while True:
            if len(self.data) >= 2:
                n, at = self.data[1] & 127, 2
                if n > 125:
                    at = 4 if n == 126 else 10
                    n = int.from_bytes(self.data[2:at], "big") if len(self.data) >= at else 1 << 60
                if len(self.data) >= at + n:
                    first, body = self.data[0], self.data[at:at + n]
                    self.data = self.data[at + n:]
                    if first & 15 == 8:
                        raise SystemExit(f"closed by service: {body!r}")
                    if first & 15 == 9:
                        self.send(body, 10)
                    elif first & 15 < 3:
                        self.parts += body
                        if first & 128:
                            whole, self.parts = self.parts, b""
                            self.largest = max(getattr(self, "largest", 0), len(whole))
                            return json.loads(whole)
                    continue
            try:
                got = self.s.recv(65536)
            except (TimeoutError, ssl.SSLWantReadError):
                return None
            if not got:
                raise SystemExit("connection lost")
            self.data += got


def spoken(text):
    path = Path(tempfile.mkdtemp()) / "q.wav"
    subprocess.run(["powershell", "-NoProfile", "-Command",
        "Add-Type -AssemblyName System.Speech; $v=New-Object System.Speech.Synthesis.SpeechSynthesizer;"
        "$f=New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(24000,'Sixteen','Mono');"
        f"$v.SetOutputToWaveFile('{path}',$f); $v.Speak('{text}'); $v.Dispose()"], check=True)
    with wave.open(str(path)) as w:
        return w.readframes(w.getnframes())


picture = Path(sys.argv[1]).read_bytes() if len(sys.argv) > 1 else None
ws = Socket()
ws.send(session)
while (e := ws.event(15)) and e["type"] != "session.updated":
    print(" ", e["type"], e.get("error", ""))
if not e:
    raise SystemExit("no session.updated")
print("session accepted; tools:", [t.get("name") or t["type"] for t in e["session"].get("tools", [])])

cost = 0

def ask(question):
    global cost
    print("\nQ:", question)
    pcm = spoken(question) + bytes(48000 * 2)
    start, sent, said, audio, first, done_at = time.time(), 0, "", 0, None, None
    speaking = pending = False
    while time.time() - start < 60:
        # Microphone at real-time speed, silent while Cece speaks, like the firmware.
        while not speaking and sent < (time.time() - start) * 48000:
            chunk = pcm[sent:sent + 4800] or bytes(4800)
            ws.send(json.dumps({"type": "input_audio_buffer.append", "audio": base64.b64encode(chunk).decode()}))
            sent += 4800
        e = ws.event(0.05)
        if not e:
            if done_at and time.time() - done_at > 1.5:
                break
            continue
        kind = e["type"]
        if kind == "response.output_audio.delta":
            first = first or time.time()
            speaking, audio = True, audio + len(e["delta"]) * 3 // 4
        elif kind == "response.output_audio_transcript.delta":
            said += e["delta"]
        elif kind == "error" or kind.startswith("openrouter.tool"):
            print("  ", kind, json.dumps(e.get("error") or e.get("name") or "")[:300])
        elif kind == "openrouter.session.cost":
            cost = e.get("cost_dollars", cost)
        elif kind == "response.created":
            done_at = None
        elif kind == "response.done":
            r = e["response"]
            speaking, again = False, False
            done_at = None if r["status"] == "cancelled" else time.time()
            if r["status"] != "completed":
                print("   response", r["status"], json.dumps(r.get("status_details"))[:300])
            for item in r["output"]:
                if item["type"] != "function_call":
                    continue
                print("   tool:", item["name"], item["arguments"])
                if item["name"] == "end_conversation":
                    continue
                if item["name"].startswith("openrouter"):
                    done_at = None  # the service continues by itself
                    continue
                result = {"look": "The picture follows. If none arrives, the camera failed.", "get_distance": "nothing detected ahead",
                          "walk_forward": "finished the walk; nearest thing ahead is 60 cm away"}.get(item["name"])
                if not result:
                    continue
                ws.send(json.dumps({"type": "conversation.item.create", "item": {"type": "function_call_output", "call_id": item["call_id"], "output": result}}))
                if picture and item["name"] != "get_distance":
                    ws.send(json.dumps({"type": "conversation.item.create", "item": {"type": "message", "role": "user", "content": [
                        {"type": "input_text", "text": "Camera picture, taken now."},
                        {"type": "input_image", "image_url": "data:image/jpeg;base64," + base64.b64encode(picture).decode()}]}}))
                again = True
            if again:
                ws.send('{"type":"response.create"}')
                done_at = None
    print("A:", said.strip())
    if first:
        print(f"   {audio / 48000:.1f} s of speech; first sound {first - start - (len(pcm) / 48000 - 2):.1f} s after the question ended")

for q in ["Hello Cece. How far away is the moon?", "What is the weather in Sydney today?", "What can you see in front of you?",
          "Please walk forward a little bit.", "Thank you, goodbye Cece."]:
    ask(q)
print("\nlargest message:", ws.largest, "bytes; cost so far: $%s" % cost)
