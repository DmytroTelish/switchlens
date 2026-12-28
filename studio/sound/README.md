# Studio Sound 0.1.1

Manual test for the measured Apple Studio Display, Switch firmware 23.x
and Studio Switch TV service. No boot flag. Keep the existing video service
and control app. The separate StudioSound.zip contains only these files.

- `switch/StudioSound/StudioSound.nro` opens the launcher.
- `atmosphere/contents/4200000000534441/exefs.nsp` is the temporary worker.

The launcher waits for two live TV status updates. X starts the worker using
[libnx pm:shell](https://github.com/switchbrew/libnx/blob/846b36ed45ee65afaafc683edc77cb115b58c689/nx/source/services/pm.c)
and a single-use request for that process. A separate title keeps audio
services out of the video service. The worker reads the local application
mix through [libnx audrec](https://github.com/switchbrew/libnx/blob/846b36ed45ee65afaafc683edc77cb115b58c689/nx/source/services/audrec.c).
It never opens the microphone, changes system volume or routing, or sends
audio to storage or a network. Menu sounds can also enter the mix.

## Trial

1. Save and close the game. With TV stable, hold R and open a host
   application such as YouTube to enter the Homebrew Menu.
2. Open Studio Sound. Wait for READY, press X once, then check for Armed.
   Press +, go HOME and open the game normally within 90 seconds. Accept
   the prompt to close the host. Leave the game at an audible title screen.
   The separate worker ignores the launcher process and waits for a different
   application to be present for at least 600 ms. It allows up to 45 seconds
   for nonzero samples. Playback runs for 30 seconds at 1/32 amplitude.
   Avoid sleep, unplugging or other USB sound tests.
3. Allow 80 seconds from game launch before the next sleep or disconnect. Y in
   the launcher requests early stop. If the console stalls, unplug
   and stop. A reboot may be necessary. Never remove files during play.
4. Preserve `switch/StudioSound/run-*.txt` with the Studio Switch logs.
   The log reports application detection, capture start time, the signal
   timeout, counts, peak, rate and transfer status. It omits process IDs.
   Startup can discard older frames while opening USB. Check the audible
   result separately. A successful launch alone does not confirm playback.

Use `start_tick_ms` to correlate capture with the video log. The timestamp
at the start of the summary line is the time the worker finished. A
`monitor_issue` of `stop_flag` means a stop file was present. A value of
`status_short` means the second status read was incomplete, while
`status_stale` means the last update was at least seven seconds old.
`app_timeout` means no new application qualified within 90 seconds.
`app_gone` and `app_changed` refer to a previously detected application.
`main_issue` covers checks in the playback thread. A power transition
can leave just the session header because final writes are skipped during
sleep. The run log begins only after the worker accepts the launch request.

The worker queries the application process through the process manager.
The first stable application distinct from the launcher is eligible. A
running application can be suspended at HOME. No particular game or
audible output can be inferred from the process alone. The worker stops
if that application exits or is replaced. If Homebrew Menu was opened
through Album with a game suspended, the game can qualify immediately.

The worker accepts the verified 48 kHz stereo format only. A 32 ms queue
feeds 48 stereo frames per USB packet with quiet fade-in. It claims the
display's free control and playback interfaces after observing nonzero
input. It requests the idle alternate and releases sessions on exit.
Failed transfers, disconnect or sleep abort the trial. The timeout
cannot interrupt a blocked system call. After an interrupted trial,
unplug and reboot before trying again. No boot settings need changing.
