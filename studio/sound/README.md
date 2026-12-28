# Studio Sound 0.1.0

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

1. With TV stable and a wireless controller, open a saved game's title
   screen with audible menu sound. Avoid unsaved progress. Press HOME,
   then open the Homebrew Menu through Album. Keep the game suspended.
2. Open Studio Sound. Wait for READY, press X once, check the launch
   result, then press + and return to the game promptly. It waits up
   to 45 seconds for nonzero samples. Playback runs for 30 seconds at
   1/32 amplitude. Avoid sleep, unplugging or other USB sound tests.
3. Allow 80 seconds from X before the next sleep or disconnect. Y in
   the launcher requests early stop. If the console stalls, unplug
   and stop. A reboot may be necessary. Never remove files during play.
4. Preserve `switch/StudioSound/run-*.txt` with the Studio Switch logs.
   The log reports counts, peak, rate and transfer status. Startup can
   discard older frames while opening USB. Check the audible result
   separately. A successful launch alone does not confirm playback.

The worker accepts the verified 48 kHz stereo format only. A 32 ms queue
feeds 48 stereo frames per USB packet with quiet fade-in. It claims the
display's free control and playback interfaces after observing nonzero
input. It requests the idle alternate and releases sessions on exit.
Failed transfers, disconnect or sleep abort the trial. The timeout
cannot interrupt a blocked system call. After an interrupted trial,
unplug and reboot before trying again. No boot settings need changing.
