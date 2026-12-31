# CeceTalk_RightHip_D8: right hip signal on D8

The same program as [`CeceTalk`](../CeceTalk), for a leg driver board whose socket 4
is broken. Use `CeceTalk` when all four motors plug into the driver board.
Everything in the `CeceTalk` README also applies here.

## Wiring

| Right hip motor wire | Goes to |
| --- | --- |
| Signal (usually orange) | D8 on the ESP32 (GPIO7) |
| Power (usually red) | The motor 5 V supply, never the ESP32's 3.3 V pin |
| Ground (usually brown) | Ground shared by the motor supply and the ESP32 |

The other three motors stay on driver sockets 1 to 3. Change wiring with the battery
and USB both disconnected.

## Differences from CeceTalk

- `RIGHT_HIP_PIN = 7` in `servo_control.h` (`-1` in the normal version).
- The version name and the right hip's label on the page say D8.

A change to one version has to be made in the other too.

## State on 31 December 2026

An earlier build of this D8 program ran on the board and read the D8 signal back
correctly. **No motor has been tested on D8.** Set the right hip's centre again after
connecting or replacing its motor.
