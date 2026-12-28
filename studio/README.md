# Studio Switch

**0.2.11 service trial with the 0.2.6 control app.** Discovery starts as
soon as the OS services are ready. A display connected before boot can
leave the Switch in USB device mode. In that state it cannot identify the
display. A manual sleep and wake can give the OS a chance to negotiate input power. The service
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
input-powered video. Clock and wake queries are optional. An unknown wake result disables the new boot recovery attempt.
These retry limits do not set timeouts on synchronous system calls.

## Connected boot and power

On 0.2.7 an attached boot left the console in USB device mode. The console
saw no USB host identity and the battery service reported unknown roles.
The service cannot safely infer a display or a live supply from cached
power offers. It never requests voltage, swaps roles or puts the OS to sleep.

If discovery sees the idle device state before sleep, a wake with the
observed value 1 opens one 20-second opportunity to identify the display
as a USB host. This works even when TV was never active before sleep.
It requires fresh identity, matching cable orientation, confirmed input
power, automatic handheld policy, then normal stability and pin checks.
If any check fails after qualifying the peer, unplug before retrying.

If the port was empty before sleep and remains empty on a normal wake,
0.2.11 keeps watching it. This covers a second sleep before the usual
unplug delay finishes. It never clears a lockout from an earlier failed link.

If a display is attached while the console sleeps with the port empty,
the service accepts a newly verified input-powered display or the same
5 V / 500 mA source contract observed on a successful replug. In the
second case the Switch supplies power and runs on battery. The service
can wait up to 20 seconds for USB identification on that exact contract.
It requires a single matched display, unchanged orientation, two seconds
of stable readings and the usual pin and ready checks. A changed device,
failed handshake or loss of power requires a replug. No USB role or
charging settings are changed.

When the OS changes an active link from output to input power without
sleep, the service checks the same display, orientation, verified input
contract and ready signal for 250 ms before adopting it. It sends no
power or video command to cause that change. Interrupted negotiations
can still require unplugging. Immediate charging remains experimental.

## Sleep and wake

The service records power transitions and attempts to retain a TV selection
it already owns during one powered reconnect. It only resumes after the OS
reports Awake. It leaves the lock screen, sleep settings and audio alone.
The original 0.2.0 version froze on HOME. Keep that version disabled.

On three runs a short Awake with raw value 10 preceded another transition
about 4.46 seconds after Awake. In 0.2.9 the service waits up to another
2.5 seconds after its usual 2.5-second delay on this value when resuming
owned TV or pending device-mode discovery. A new transition cancels it.
This defers link work. The OS can still wake the console on its own.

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

Save your work. For the video service update from 0.2.8, replace only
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

1. Start with no game open. Connect the powered display before launching
   Atmosphère. Allow 15 seconds at HOME. If both screens stay dark, unplug
   and stop. If the handheld screen works, continue even if TV is off.
2. Tap POWER. Keep the cable connected for ten seconds. If still asleep,
   wake manually. Allow 15 seconds for TV. If still handheld, unplug for
   three seconds, reconnect at HOME, then repeat once. Stop if unstable.
3. With stable TV, try HOME → Sleep Mode and wake once more. Note whether
   the console woke on its own. The service cannot see the actual picture.
4. For optional game playback see [Studio Sound](sound/README.md). After
   the test unplug, wait ten seconds and remount in Hekate. Keep both CSVs
   and any earlier generations together.

## Wake trace

The service writes a bounded CSV in the StudioSwitch folder. The previous
generation is wake-previous.csv. It rotates near 256 KiB. The power listener
only stores events in a fixed RAM queue and acknowledges the system. The
awake main thread flushes after the handshake. An abrupt reset can lose
unflushed events. A dropped record means the sequence is incomplete.

Look for `boot_0211` at service entry, `services` when initialization finishes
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
| wake_check | empty before sleep | still empty after wake | 5 V source check active | power role |
| empty_wake | normal wake | retry window open | port status | display matched |
| boot_0211 | reserved | reserved | reserved | reserved |
| services | startup step (10 ready) | retries | clock init result | wake service init result |
| first_port | enabled | controller status | DP status | USB match |
| power_words | reported PDO | reported RDO | controller status | DP status |
| sink_psm | battery service USB role | charger type | voltage limit in mV | input limit in mA |
| sink_offer | cached offer count | first 5 V offer | dual-role data | dual-role power |
| sink_words | chip PDO | chip RDO | indexed cached offer | offer position or zero |
| host_words | chip PDO | chip RDO | OS PDO | OS RDO |
| sink_wake | observed wake value 1 | pending retry | port status | USB match |
| live_input | prior power role | new role | voltage limit, mV | current limit, mA |
| settle_start, settle_cancel, settle_end | raw wake value | planned or elapsed delay in ms | enabled at end | reserved |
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
to six sink diagnostics per boot on the five-second health timer. The diagnostic
reads are bracketed by matching port observations, even when the OS role is unknown. A cached offer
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
service uses the observations above only for timing and eligibility. Compare matching clock sources only. 4294967295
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
