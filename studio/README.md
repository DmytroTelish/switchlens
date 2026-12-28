# Studio Switch

**0.2.8 service trial with the 0.2.6 control app.** Discovery starts as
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
Since 0.2.7 the service permits this specific result only after at least 750 ms with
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

On 0.2.4 a second wake reported 1080p and a ready signal while both
screens stayed black. On 0.2.7 the service stopped the retained link.
The controller then reported busy followed by a fresh rejection during
[DisplayPort discovery](https://github.com/CTCaer/switch-l4t-kernel-4.9/blob/2d0059fd3167a8df756de2aa0489d4aa70a9fc15/drivers/misc/bm92txx.c#L228-L233).
The logs cannot identify which component caused that rejection.

In 0.2.8 a retained, powered pin C link with a known ready signal
(`808A` or `818A`) qualifies for **one video refresh per eligible wake**.
The service checks the same power contract and orientation, one freshly
identified Studio Display, and its own TV selection for 250 ms. It
requests Auto once and waits up to five seconds for a handheld readback.
Auto gives up ownership. After handheld stays confirmed for another 250 ms,
the service requests TV once and checks the result. A brief handheld
picture is expected. Both requests get independent checks of the enable
flag, USB device, power, link and current mode immediately before dispatch.

The service sends no DisplayPort commands during this refresh. A change
of partner, power, ownership, a new sleep, a missing ready signal or a
gap over 500 ms during either stability check cancels it. A synchronous
mode call can take longer. No TV request follows without a fresh handheld
check. Allow up to twelve seconds from the TV request for confirmation.
If recovery is needed the usual Auto cleanup applies only to an owned TV
request. Only a person watching the panel can confirm a picture.

## Install and recovery

Save your work. For this service-only update from 0.2.7, replace only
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

1. Boot unplugged, stay on HOME with a wireless controller and connect
   the powered display. No startup countdown is required. Leave all
   system settings unchanged. If still handheld after 15 seconds, skip
   the sleep checks. If both screens remain black, unplug and stop.
2. After the picture settles, tap POWER once and keep the cable attached.
   Leave it alone for ten seconds. Wake manually only if still asleep.
   Allow up to 15 seconds after waking for video. Unlock when prompted.
3. If TV returns and is stable, hold HOME and choose Sleep Mode. Repeat
   the same wake check with the cable still attached. Note whether a
   handheld picture appeared briefly and whether the display lit up.
   If TV fails to return, unplug and stop.
4. Unplug, wait ten seconds and remount in Hekate. Preserve events.csv
   and wake.csv together, plus their earlier files if present. The log
   cannot see the picture or identify the button used.

## Wake trace

The service writes a bounded CSV in the StudioSwitch folder. The previous
generation is wake-previous.csv. It rotates near 256 KiB. The power listener
only stores events in a fixed RAM queue and acknowledges the system. The
awake main thread flushes after the handshake. An abrupt reset can lose
unflushed events. A dropped record means the sequence is incomplete.

Look for `boot_028` at service entry, `services` when initialization finishes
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
| boot_028 | reserved | reserved | reserved | reserved |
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
| refresh | prior phase | next phase | controller status | DP status |
| policy_request, policy_result | requested policy | stage | ownership | refresh phase |
| stage | from | to | ownership | holding TV |
| dropped | queue number | lost events | reserved | reserved |

For `replug`, 0 has no baseline, 1 is timing an empty port, 2 confirms
it, 3 is waiting for host or identity and 4 has matched the display.
The service consumes the baseline at the first attempt. It collects up
to six sink diagnostics per boot on the five-second health timer. An offer
read requires independent confirmation of USB PD input. A cached offer
cannot prove partner identity or establish that a role change would work.

For a retained powered link, refresh phases are 0 inactive, 1 checking TV,
2 waiting for handheld, 3 confirming handheld and 4 waiting for TV.
Look for an Auto request in phase 1, a handheld readback, a TV request
in phase 3 and a new owned TV readback followed by stage 3. Check both
policy results. There should be no `dp_action` or `dp_restart` on that
path. A wake with insert-only status (`4000`) still uses the six link
operations while holding TV.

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
