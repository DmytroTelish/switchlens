# Studio Switch

**0.2.7 service trial with the 0.2.6 control app.** Discovery starts as
soon as the OS services are ready. A display connected before boot can
leave the Switch in USB device mode. In that state it cannot identify the
display. Unplug for three seconds, then reconnect at HOME. The service
never requests a USB role change. Hekate and the boot logo remain outside
the service's control.

The service still requires automatic switching enabled, automatic policy,
handheld mode, no dock, one matching USB device, an idle DisplayPort link
and stable host and power readings for two seconds. It negotiates pin C
and checks the ready signal before requesting TV. It accepts the observed
5 V source or a verified input contract. It never forces the power role.
An already active, unowned link is left alone. If the first connection
fails or you disable and re-enable switching, disconnect and reconnect.

On 0.2.6 the last command result stayed at 0x20 even with no cable
inserted. The [BM92T status fields](https://github.com/CTCaer/switch-l4t-kernel-4.9/blob/2d0059fd3167a8df756de2aa0489d4aa70a9fc15/drivers/misc/bm92txx.c#L77-L99)
distinguish that previous abort from a current fault or busy controller.
0.2.7 permits this specific result only after at least 750 ms with
status 0020 on an empty port, followed by a fresh match on the observed
5 V host connection. Both preflight reads must still agree. After Enter,
the result must clear before the service can configure the link. This
exception never applies to a connected boot or to a powered wake retry.

The first check runs as soon as required service calls return successfully.
When a dependency is unavailable the service retries that step at 250 ms
intervals, up to 80 attempts. The power listener is registered only once.
Battery initialization gets four attempts, and a failure prevents use of
input-powered video. Clock and wake queries are optional diagnostics.
These retry limits do not set timeouts on synchronous system calls.

## Sleep and wake

The service records power transitions and attempts to retain a TV selection
it already owns during one powered reconnect. It only resumes after the OS
reports Awake. It leaves the lock screen, sleep settings and audio alone.
The original 0.2.0 version froze on HOME. Keep that version disabled.

If the system still reports our TV mode, the display is freshly identified,
the connector orientation matches, power input is verified and the link
needs renegotiation, keep TV selected while rebuilding the link. Allow at
most ten seconds of polling after the first awake sample. A changed or stale
sample or a failed handshake takes the normal recovery path. Synchronous
service calls can extend recovery. If the direct path cannot start, the
earlier guarded retry through automatic mode is still available.

On 0.2.4 a second wake reported 1080p and HPD high while both screens
stayed black. The service now treats an already powered pin C link with
that signal (`808A` or `818A`) as a candidate for **one link restart**.
The old command state is discarded. The service requires the same power
role, PDO, RDO and orientation and a freshly identified Studio Display.
It tracks the new USB handle, observes the link for at least 250 ms and
checks again immediately before the stop. A change of device, power,
mode or ownership, a new sleep or a gap over 500 ms aborts the attempt.

With TV selected, the service stops DP once and waits up to one second
for a fresh insert-only status (`4000`, HPD low). Only then can the usual
powered reconnect begin, including two seconds of stability, fresh
capability reads, pin C configuration and a new ready signal. A wake that
already presents `4000` skips the stop. On a detected failure, the service
requests Auto if it still owns TV and waits for a replug. HPD can stay low
after re-entry. Even a new high signal cannot establish that the panel lit.

## Install and recovery

Save your work. For this service-only update from 0.2.6, replace only
`atmosphere/contents/4200000000534450/exefs.nsp` from the verified
`StudioSwitch.zip` in the direct TV wake workflow. Keep the installed
control app, logs, boot flag and enable preference. Never run the AR
service, another TV override or Studio Link/Picture at the same time.
This service does not emulate controllers. Use detached Joy-Cons or a wireless
controller. Leave the display connected during startup if you like.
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

1. Connect the powered display before launching Atmosphère. Stay on HOME
   with a wireless controller. If still handheld after ten seconds at HOME,
   unplug for three seconds and reconnect once. Allow ten seconds for TV.
   If it stays handheld, skip sleep and go to step 4. If both screens stay
   dark, unplug and stop. Leave sleep settings unchanged. Only try the
   optional sleep checks with a stable picture.
2. Tap POWER once. Leave the cable attached and wait about ten seconds
   without touching the console or controller. If both screens are still
   off, wake the console with POWER. Allow 15 seconds for video to return.
   The lock screen is expected. If the display stays dark, unplug and stop.
3. If TV returns and is stable, unlock and hold HOME, then choose Sleep Mode
   to test a second sleep with the same cable attached. Leave it alone for
   the same interval. Wake manually only if needed. Allow 15 seconds.
   Note whether you saw a picture on the external display each time.
4. Unplug, wait ten seconds and remount in Hekate. Preserve events.csv
   and wake.csv together, plus their earlier files if present. The log
   cannot see whether a physical screen lit up or detect user intent.

## Wake trace

The service writes a bounded CSV in the StudioSwitch folder. The previous
generation is wake-previous.csv. It rotates near 256 KiB. The power listener
only stores events in a fixed RAM queue and acknowledges the system. The
awake main thread flushes after the handshake. An abrupt reset can lose
unflushed events. A dropped record means the sequence is incomplete.

Look for `boot_027` at service entry, `services` when initialization finishes
and `first_port` on the first port reading. Use the tick differences to
measure setup time. The first USB match can arrive on a later poll.
Within a boot sort by generation and then system ticks
in milliseconds. Event-specific integer fields a to d are
decimal. The result field rc is hexadecimal. Ignore payloads of failed
queries. Zero is success, 7FFFFFFF is a skipped request. The notifications
and main loop use separate queues. A request and its readback are separate
evidence.

| Event | a | b | c | d |
|---|---|---|---|---|
| boot_027 | reserved | reserved | reserved | reserved |
| services | startup step (10 ready) | retries | clock init result | wake service init result |
| first_port | enabled | controller status | DP status | USB match |
| power_words | reported PDO | reported RDO | controller status | DP status |
| sink_psm | battery service USB role | charger type | voltage limit in mV | input limit in mA |
| sink_offer | cached offer count | first 5 V offer | data role swap flag | reserved |
| replug | prior state | new state | controller status | USB match |
| psc | state | raw flags | receive through acknowledgment in ms | reserved |
| ac_wake | 0 off, 1 on, 2 unknown | reserved | reserved | reserved |
| awake_gap | steady seconds between awake samples | tick gap in ms | same clock source | reserved |
| wake_raw | unclassified result word | reserved | reserved | reserved |
| readback | OMM policy | mode | cradle | policy owned |
| port | controller status | DP status | USB data role | power role |
| contract | verified input | mV | mA limit | charger type |
| wake_pd | prior link PDO | prior link RDO | sampled PDO | sampled RDO |
| display | matching device | device count | transient USB ID | interface count |
| dp_action | LinkAction number | pin | holding TV | LinkPhase number |
| dp_restart | post-wake USB ID | triggering status | triggering DP status | restart state |
| policy_request, policy_result | requested policy | stage | ownership | reserved |
| stage | from | to | ownership | holding TV |
| dropped | queue number | lost events | reserved | reserved |

For `replug`, 0 has no baseline, 1 is timing an empty port, 2 confirms
it, 3 is waiting for host or identity and 4 has matched the display.
The service consumes the baseline at the first attempt. It collects up
to six sink diagnostics per boot on the five-second health timer. An offer
read requires independent confirmation of USB PD input. A cached offer
cannot prove partner identity or establish that a role change would work.

For a retained link, check the `dp_restart` result, then look for a new
`port` sample with DP 16384, the six `dp_action` operations and finally
DP 32906 or 33162 before stage 3. A zero restart result confirms only
that the stop write succeeded. A skipped write has result 7FFFFFFF.

PSC states 2 and 3 prepare for sleep, 4 and 1 prepare to wake, 0 is Awake,
and 5 prepares for shutdown. The AC flag is bit 1 of the
[read-only settings query](https://switchbrew.org/wiki/Settings_services#SleepFlag).
The extra service accesses read the standard steady clock and
[the last wake result](https://switchbrew.org/wiki/OMM_services#spsm).
The historical [command layout](https://github.com/reswitched/SwIPC/blob/2a39037055f9c9b4ac7052c04e83430f8bf498df/ipcdefs/auto.id#L7584-L7590)
suggests a single word. Its meaning on this firmware is unverified. The
service never acts on it. Compare matching clock sources only. 4294967295
marks an unknown gap. The interval includes the 2.5-second settle delay
and is only a bracket around sleep. It is independent of the power direction
samples, which are taken while awake.

TV policy is 2 and automatic is 0. Mode 1 is TV and mode 0 is handheld.
Power 1 means receiving and 2 means supplying. The service accepts only
the observed ready signals 0x808A and 0x818A, including on the final check
before requesting TV. Compare readbacks with the service requests and the chronological
events.csv samples. The two clocks cannot prove the exact time spent in
deep sleep. No clock IDs or audio samples are logged.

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
