"""Load a compiled program onto Cece over Wi-Fi, without USB.
  python update_wifi.py <Cece's address> <CeceTalk.ino.bin>
Both must be on your own private network: the program contains the voice key."""
import hashlib, re, sys, time, urllib.error, urllib.request, json
from pathlib import Path

address, program = sys.argv[1], Path(sys.argv[2]).read_bytes()
key = re.search(r'CECE_UPDATE_KEY "([^"]+)"', (Path(__file__).parent / "secrets.h").read_text()).group(1)
request = urllib.request.Request(f"http://{address}/update", data=program, headers={
    "X-Cece-Update": key, "X-Cece-MD5": hashlib.md5(program).hexdigest(), "Content-Type": "application/octet-stream"})
try:
    print(urllib.request.urlopen(request, timeout=120).read().decode())
except urllib.error.HTTPError as error:
    sys.exit(f"Refused: {error.read().decode()}")
for _ in range(30):
    time.sleep(2)
    try:
        s = json.load(urllib.request.urlopen(f"http://{address}/status", timeout=3))
        print("Cece is back:", {k: s[k] for k in ("centers", "talk", "screen", "camera", "microphone")})
        break
    except OSError:
        pass
else:
    sys.exit("Cece has not come back on this address yet.")
