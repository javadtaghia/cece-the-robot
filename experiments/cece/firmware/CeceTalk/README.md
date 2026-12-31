# CeceTalk: Cece's main program with voice

**This is the normal version:** all four leg motors plug into the driver board.
[`CeceTalk_RightHip_D8`](../CeceTalk_RightHip_D8) is the same program with the right
hip's signal on D8, for a driver board whose socket 4 is broken.

Built on the walking program `S3MediaServo` V9 (phone page, walking, leg
calibration), which stays unchanged in `experiments/bench_tests`. Adds:

- **Questions and answers.** The microphone goes to a live voice model over
  Wi-Fi. The answer is spoken, and its words scroll on the screen.
- **Seeing.** The model can ask for a camera picture (`look`).
- **Walking by voice.** The model can ask for 1 to 5 step cycles straight
  ahead. Cece cannot turn or go backward; no such gait exists yet.
- **Obstacle stop.** Runs on the ESP32, not in the cloud. Walking stops at
  25 cm. A voice walk also needs a working distance sensor, a live connection,
  and "Allow walking by voice" ticked on the phone page, which is off after
  every restart. Any speech stops a voice walk.

## Starting a conversation

Tap **Start talking** on the phone page, or hold a hand within 10 cm of the
distance sensor for about a second. Speak after the two rising beeps. Cece does
not listen while it talks. A hand near the sensor also cuts an answer short.
The conversation ends 45 seconds after the last words, or when you say goodbye.

## Voice service

`ai_service.h` holds the address, model, instructions and tools. The key picks
the service: `sk-or-` keys use OpenRouter (web search included), other `sk-`
keys use OpenAI directly. OpenRouter's live voice service is an alpha and may
change. On 31 December 2026 it refused the `reasoning` and `truncation`
settings, so they are left out.

The key goes in `secrets.h`, which Git ignores:

    #define CECE_AI_KEY "sk-..."
    #define CECE_UPDATE_KEY "any long random text"

The second line is what lets `update_wifi.py` load a program over Wi-Fi.

A changed key there replaces the saved one at the next upload. A key can also
be saved on the phone page. **A compiled program contains the key, so never
commit or share a build.** Sound from a conversation, and pictures Cece takes in
it, go to the voice service.

## Build

Board XIAO_ESP32S3, USB CDC On Boot enabled, PSRAM OPI, ESP32 core 3.3.12.
Libraries: Adafruit SSD1327, Adafruit GFX, Adafruit BusIO. Wiring is schematic
revision 1.5. Uploading keeps the leg calibration and Wi-Fi saved on the board.
Home Wi-Fi: run `python connect_wifi.py` with Cece on USB, or use the phone page.
Never have USB and the battery on together; see `ALL_PARTS_TEST.txt`.

Later updates can go over Wi-Fi with `update_wifi.py`, on battery. When loading by
USB after that, also write `boot_app0.bin` at 0xE000, or the board keeps starting
the program from the Wi-Fi slot.

## Checks

- `tests/test_logic.cpp`: audio, WebSocket, text and walking-safety logic, on a PC.
- `tests/try_service.py [picture.jpg]`: a real conversation with the service
  from the PC, using the same settings. Costs roughly 15 US cents.

**On the board, 31 December 2026, USB power only:** screen, camera, microphone
and leg driver answered, saved calibration was kept, and a conversation with
the service started in about 8 seconds with 78 kB of internal memory free.
Still to check on battery: speaker, distance sensor, obstacle stop and walking;
microphone boost; and whether servo noise is taken for speech.

## Sound, network and right hip (31 December 2026)

- **Pauses in the voice.** Full-quality sound arrived too slowly (13 s of speech took
  21 s), and the voice service often sends 4 to 5 s of speech and then nothing for 7 to
  10 s. Cece now asks for G.711 sound, which needs one sixth of the data, and collects
  7 s before it speaks (or the whole answer, if shorter). `/timing` lists when each
  piece of the latest answer arrived; `sound_gaps` in `/status` counts pauses.
- **Address.** The page is at `http://cece.local/` on the same Wi-Fi, whatever number
  the network gives Cece. Without Wi-Fi, Cece tries the saved network every 10 seconds.
- **Right hip.** It uses socket 4 on the driver board in this version.
- After a single-joint command the page shows the pulse read back from the driver. It
  proves the command arrived, not that the motor moved.
