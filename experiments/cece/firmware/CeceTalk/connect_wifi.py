"""Save your home Wi-Fi on Cece over the USB cable. Needs a 2.4 GHz network.
The password goes only to Cece; it is not shown, stored on the PC or printed."""
import getpass, re, subprocess, sys, time
import serial
from serial.tools import list_ports

port = next((p.device for p in list_ports.comports() if p.vid == 0x303A), None)
if not port:
    sys.exit("Cece is not visible on USB. Check the cable.")
try:
    shown = subprocess.run(["netsh", "wlan", "show", "interfaces"], capture_output=True, text=True).stdout
    current = re.search(r"^\s*SSID\s*:\s*(.+?)\s*$", shown, re.M)
except OSError:
    current = None
default = current.group(1) if current else ""
name = input(f"Wi-Fi name{f' [{default}]' if default else ''}: ").strip() or default
password = getpass.getpass("Wi-Fi password (nothing appears while you type): ")
if not 1 <= len(name.encode()) <= 32 or len(password.encode()) > 63 or 0 < len(password.encode()) < 8 or "\t" in name + password:
    sys.exit("The name must be 1-32 characters and the password 8-63 (or empty for an open network).")
link = serial.Serial(port, 115200, timeout=0.3)
time.sleep(0.5)
link.reset_input_buffer()
link.write(b"w" + name.encode() + b"\t" + password.encode() + b"\n")
end = time.time() + 40
print("Sent. Waiting for Cece to connect...")
while time.time() < end:
    line = link.readline().decode(errors="replace").strip()
    if "WIFI_SETUP_INVALID" in line:
        sys.exit("Cece did not accept those details. Run this again.")
    if line.startswith("PHONE_URL"):
        print("Connected. Cece's page is", line.split()[1])
        sys.exit(0)
sys.exit("Cece could not connect. Check the password, and that this is a 2.4 GHz network, then run this again.")
