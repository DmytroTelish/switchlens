# Studio Switch

**0.2.1 is a diagnostic video build. Save progress before any test.**
0.2.0 showed a game at 1080p but HOME became unresponsive. Unplugging
restored the handheld screen without clearing the freeze. Disable 0.2.0.
The cause is unknown. This isolation build drops all audio-service calls
and permission. It does not attempt to route game sound to USB.

## Install and recovery

Save your work. Use only `StudioSwitch.zip` from the Studio Switch workflow.
The four files go at the SD root with their paths preserved. Never run the
AR service, another TV override or Studio Link/Picture at the same time.
This service does not emulate controllers. Use detached Joy-Cons or a wireless
controller. The first version requires one unplugged second after startup,
wake or a failed attempt. Allow about 20 seconds after boot before plugging in.

- To disable automatic switching, open Studio Switch and press A. Recheck
  the status. The preference persists across reboots. Plus closes the app.
- If startup fails, expose the SD card via Hekate USB Tools, remove
  `atmosphere/contents/4200000000534450/flags/boot2.flag`, eject and reboot.
  This prevents the service from launching. Removing only
  `switch/StudioSwitch/enabled.flag` disables automatic engagement.
- If the screens stay dark, unplug first. Reboot if handheld does not return.
  Do not use sleep as a substitute for unplugging. A USB fault or change of
  partner may prevent an explicit DP exit. Unplug before another attempt.

## Field test

1. Boot unplugged. Check the control app, disable and enable switching. A
   connection to a Mac or charger must leave handheld mode unchanged.
2. With a game open and a wireless controller connected, move the computer
   end of the monitor cable to the Switch. Allow 15 seconds. Check the picture
   and play a sound. Indicate where you hear it. Keep headphone volume low.
3. Unplug, confirm handheld returns, then reconnect. Check sleep and wake
   separately. Expect to replug after waking. Save game progress first.
4. For an extended test, start with a partially charged battery. Play for
   30 continuous minutes, noting any interruptions. Disconnect, wait ten
   seconds, and inspect the current or last TV session in Studio Switch.
   Read `switch/StudioSwitch/events.csv` and, if rotated, `earlier.csv` to
   check the session. Record the audible output separately.

The service requires an unambiguous 05ac:1114 USB match and DP assignment C.
It never takes ownership of a USB interface. Audio follows the native system
driver. When TV is the active route it can request USB if an audio streaming
interface was found, or the internal speakers if selected. It never changes
volume. The requested target may be unavailable. A USB audio interface is
not proof of sound. Wired headphones and Bluetooth take precedence.

The Switch can be a data host while supplying or receiving power. The service
can retain an existing compatible input contract but cannot create one. It
never forces charger settings or role changes. A positive charging result
requires an input contract, the charging flag and an increasing battery
reading. A source connection is running on battery. Compare several new
attachments if the power roles differ. Input limits are not consumption.

## Development

Run `cc -std=c11 studio/check.c studio/engine.c probes/studio-link/link_test.c -o /tmp/studio-check && /tmp/studio-check`.
Use `python3 studio/build.py` with devkitA64 and libnx. The workflow pins the
build environment. The archive is under `build/studio-switch`. Keep console
logs out of the repository. The service uses the Studio Link handshake,
[Horizon OMM](https://switchbrew.org/wiki/OMM_services#omm) and
[USB port manager](https://switchbrew.org/wiki/USB_services#usb:pm).
