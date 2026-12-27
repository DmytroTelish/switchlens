# Studio Switch

**0.2.2 is an experimental powered wake build. Save progress before testing.**
The initial 0.2.0 service showed a picture but froze on HOME. Disable that
version. The cause remains unknown. 0.2.1 removed the audio service and
permission, and passed HOME and game resume. 0.2.2 keeps audio control out
of the boot service. Game sound through the display is still unresolved.

## Install and recovery

Save your work. Use only `StudioSwitch.zip` from the powered video workflow.
The four files go at the SD root with their paths preserved. Never run the
AR service, another TV override or Studio Link/Picture at the same time.
This service does not emulate controllers. Use detached Joy-Cons or a wireless
controller. Boot unplugged and allow 30 seconds before connecting.
After a failed attempt, disconnect for at least three seconds before retrying.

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

1. Start from HOME with a wireless controller and no game open. Confirm
   handheld controls, then open Studio Lab 0.2.0 and connect the display.
   While the picture is stable, A inspects formats. Wait for release.
   Y tests the system audio output. Note where you hear the pulses.
2. Tap POWER once. The console may wake immediately in handheld mode.
   Otherwise wake it manually after a few seconds. Keep the cable connected.
   Only after an owned TV session and sleep can the service retry once
   on a freshly matched display with a verified power input. Allow about
   25 seconds. If the checks fail it stays handheld until disconnected.
3. Record power direction and picture. If ready, repeat A and Y. Exit
   with +. If stable, check HOME and resume from a saved game and compare
   battery readings over at least five minutes. Unplug, then check handheld.
   Stop on a stall. Longer continuous gameplay remains unverified.
4. Check the service log for mode, power and session length. The raw
   charging bit can be set on battery. Audio fields marked 7FFFFFFF were
   not queried. See [Studio Lab](../probes/studio-formats/README.md).

The service requires an unambiguous 05ac:1114 USB match and DP assignment C.
It never takes ownership of a USB interface.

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
