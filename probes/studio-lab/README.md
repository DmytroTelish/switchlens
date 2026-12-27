# Studio Lab

Standalone foreground diagnostics alongside Studio Switch 0.2.1 on Horizon
23.x. Install only `switch/StudioLab/StudioLab.nro`. This app creates its own
numbered text log in that directory. Save progress and close games first.
Use a wireless controller and leave volume at a comfortable level.

1. Start unplugged with automatic switching enabled. Press Y for quiet left
   then right test pulses. Note which speakers actually play them.
2. Connect the display and allow 15 seconds. Press Y again. X tests an
   independently listed USB AudioOut only if there is exactly one. The app
   never claims USB interfaces, changes volume or sets a global audio route.
3. With no manual trial running, sleep briefly and wake with the cable still
   connected. If it wakes into handheld immediately, stay there. Do not
   reconnect. Leave it plugged in for 15 seconds. Press Y, then X if available.
   The test requires the selected power offer and request to agree with
   the charging manager. It never writes the contract to the port.
4. Only if offered, press A once to try external video for 30 seconds on an
   existing input contract. The service must be waiting for a physical
   replug after wake. No power setting or role requests. Y can test audio
   while viewing. Avoid HOME and sleep during this trial. B cancels it.
   Missing USB-PD evidence keeps video locked. A low power limit can be
   insufficient to charge under load. This short test cannot prove net gain.
5. Wait for recovery, unplug, wait a few seconds, then press +. If screens
   stay dark, unplug and reboot. Report where pulses were heard and return
   the SD for review. A released audio buffer proves no sound by itself.

Host tests run with `cc -std=c11 check.c lab.c ../studio-link/link_test.c -lm -o /tmp/check-lab && /tmp/check-lab`.
Use devkitA64 with libnx for the NRO. The workflow pins the toolchain.
