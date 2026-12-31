# Cece body R5: regulator on top of the battery

> **NOT READY TO PRINT.** A circuit board is being designed to replace most of the wiring, and it will change the inside of this body. These STLs are for review only.

![Cece body R5 with the regulator above the battery](Cece_Body_R5_Regulator.png)

Open `Cece_Body_R5_Assembly.FCStd` in FreeCAD to look around. The earlier body versions R2 to R4 are kept on the project computer, not in this repository.

Made 31 December 2026. sabz asked for the regulator to sit on top of the battery. R5 adds `Cece_Power_Tray_R5`, which carries the regulator and the ring just above the battery. It drops into notches on the battery rails without screws; three pegs under the shelf hold it down. The battery slides out underneath, so the tray does not press on it. The shelf now carries only the driver, amplifier, small-parts board and capacitor. R5 includes all of R4 and R3.

From R4, sabz reported that the battery has cables at both ends, adding 5 mm each (62 mm in all). R4 moves the battery 2 mm back, holds it by its corners only, and leaves 5.7 mm at the front and 7 mm at the back for cables. The front cable can fold back over the battery and out of the taller left side of the door opening. A low fence keeps the front cable off the back of the screen. R4 includes all of R3; R2 and R3 are preserved.

From R3:
- **Power switch:** no grooves. The board tips in from inside the body, a lip between the pin rows holds the bottom, and a finger on the lift-out shelf holds the top.
- **Amplifier and small-parts board:** flat on raised trays with pins up (R2 had them upright, pins towards the speaker).
- **Capacitor:** moved on top of the shelf at the front, clear of the switch plugs. The shelf also has a notch for the sensor plugs.

**Status: CAD only. Not printed or physically fitted.** Plugs are reserved spaces for 2.54 mm headers with 14 mm jumper plugs and wire bend room; the switch, amplifier and small-parts pins are assumed to point away from their mounting face. Cables are not modelled as wires and strength is not tested. See `body_r5_checks.json`.

**Open:** behind the ESP32 upper pin row, the R16 holder leaves only about 6 mm, so 14 mm straight plugs do not fit there. Soldered wires or a changed holder are needed. The holder is unchanged.

- Ring with wire: space 17.6 x 22 x 11 mm. Capacitor: 12 x 23 x 11 mm. Both are estimates (`RING`, `CAP` in `build_body_r5.py`).
- The screen plug must reach no more than 11.5 mm behind the front wall.
- Motor nose/leg (0.3 mm) and ESP camera/head overlaps in the report are the same with the earlier parts.
- M2 screws in 1.7 mm pilots; other boards use narrow cable ties.
- Rebuild: `python build_body_r5.py <STLs exported from the no_led_mouth assembly>`, then `check_body_r5.py <same> <R16 STLs>`.
