# Studio Sound 0.2.3

Manual Apple Studio Display playback for Switch firmware 23.x with Studio Switch in TV mode. The audio worker has no boot flag. It leaves system volume, routing, power and the video service alone.

## In a game

1. With the Switch in handheld mode, connect the display and wait for TV. Start a saved game normally. Use an audible scene with a wireless controller.
2. Open Ultrahand with its configured shortcut and select **Overlays → Studio Sound**. Wait for **Ready for audio**, then press **A** on **Start game audio**. The panel needs two fresh video status updates. Allow several seconds.
3. Use **Left / Right** to change game volume in 1% steps. **100% gives +20 dB** relative to the old unboosted maximum. Start low, especially with a new game. **Mute** preserves the slider position. Close the overlay with **B** to continue playing. Opening the overlay alone never starts capture.
4. Reopen the overlay when needed. Use **Stop / reset** before sleeping, exiting the game or disconnecting. While the worker runs this requests a stop. When the worker is absent this clears stale requests.

**Worker running** means the process exists. It can still be waiting for the first nonzero audio. Allow up to 45 seconds. Once playback begins, game mode has no test pulses. It continues until stopped, the selected application exits or changes, the display or power state interrupts playback, or the 12-hour session limit is reached. Start again after a stop or wake.

The single slider controls game amplitude linearly. **10%** matches the previous unboosted 100%, **80%** matches the old 100% with +18 dB, and **100%** is ten times the previous unboosted amplitude. The stereo limiter keeps both channels within ±6,640,000 in signed PCM24 (about −2 dBFS). Zero and mute send silence. The worker checks settings approximately every 200 ms. Increases ramp up over at most two seconds. The 30-second diagnostic retains its previous levels and pulse ceiling.

The overlay saves the new scale, volume and mute in `switch/StudioSound/control.ini`. When reading older settings, it folds any previous boost into the slider once, rounding down to a whole percent. A missing file starts at 2%. Invalid settings mute the stream. If a write fails, check the SD before retrying.

While audio is running, the monitor retries temporary status or settings file failures every 20 ms with a shared 120 ms budget per poll. Playback continues at its last level during those retries. Persistent status failure stops playback. Invalid settings or a settings file that stays unreadable mute the mix. Stop, sleep, disabled switching and an invalid display or stale TV state still interrupt playback. No file access or retry delay runs in the USB transfer loop.

## Homebrew Menu fallback and speaker test

If the overlay cannot start the worker, use the NRO launcher. Save and close the game. With TV stable, hold R and open a host application such as YouTube to enter the Homebrew Menu. Open Studio Sound, wait for READY, then choose one of these actions.

- **A** arms game playback with the same settings as the overlay.
- **X** arms a 30-second check. Listen for left and right pulses, 28.8 seconds of application audio, then the same pulses again. Allow 80 seconds after launching the game for signal detection and the trial to finish. Reference pulses never exceed the original Lab peak, and follow mute and lower volume settings.
- **Y** requests a stop or clears stale requests only after the worker is confirmed absent.

After arming, press **+** and go HOME. Open the intended game within 90 seconds. Accept the prompt to close the host. The first application different from the launcher that stays present for 600 ms qualifies. A game suspended at HOME can qualify. The worker does not identify a game by name.

If the console stalls, unplug and stop. A reboot may be necessary. Never change the installed files during play.

## Hardware verification

Use a saved game and a scene with continuous sound. Check Start, 25%, 50%, mute for several seconds, unmute, then close the overlay. Play beyond 30 seconds. Reopen and stop. Check that video and HOME still respond. Preserve `switch/StudioSound/run-*.txt` and the Studio Switch logs. The worker records levels and timing, without storing audio or process IDs.

- `mode`, `initial_level`, `level` and `changes` show the playback mode and effective volume changes seen by the audio loop.
- `max_gain_db=20` identifies the game slider scale. `full_ms_20` counts packets generated at 100% after ramp-up, including any silent source packets.
- `muted_ms` counts packets silenced by volume or mute. `active_ms` counts application packets containing a nonzero sample across the session. `read_errors` counts unsuccessful settings reads.
- `status_errors` counts failed status file reads in the monitor. `status_recovered` and `settings_recovered` count recoveries, so several retries can lead to one recovery. `status_errno` and `settings_errno` report the last file error where available. A short file can have error code zero.
- `out` measures the final packed samples just before USB submission. Detailed one-second rows cover the first 30 seconds. During the speaker test the opening and closing pulses have their own rows. `ms` is the playback offset. Each packet spans 1 ms. `peak` and `rms` give left and right magnitudes in signed 24-bit units.
- The last summary's `peak` uses 16-bit input units and includes the wait before playback. `silence` counts queue underruns. A silent application can still report zero underruns. Use `completed` to check transfers and `idle` for restoration.
- `start_tick_ms` correlates capture with the video log. `main_issue` and `monitor_issue` identify failed checks. `stop_flag`, `app_gone` and `app_changed` request draining pending transfers. Sleep can leave only the session header because the worker skips final writes during a power transition.

## Build and installation

Use the pinned SDK and libtesla checkout from [the workflow](../../.github/workflows/studio-wake.yml). Run `python3 studio/build.py --with-sound`. The audio archive contains exactly three files. Update them together.

- `switch/.overlays/StudioSound.ovl` opens the panel from Ultrahand.
- `switch/StudioSound/StudioSound.nro` provides fallback and diagnostic launch.
- `atmosphere/contents/4200000000534441/exefs.nsp` runs one manual session.

Both entry points use [libnx pm:shell](https://github.com/switchbrew/libnx/blob/846b36ed45ee65afaafc683edc77cb115b58c689/nx/source/services/pm.c) and a single-use request for a particular worker. The panel uses [libtesla](https://github.com/WerWolv/libtesla/tree/f766e9b607a05e9756843cbd62b3bfb98be1646c). It requires an existing overlay loader. The worker reads the application mix through [libnx audrec](https://github.com/switchbrew/libnx/blob/846b36ed45ee65afaafc683edc77cb115b58c689/nx/source/services/audrec.c). Menu sounds can enter the mix. It never opens a microphone. The display must confirm the known 48 kHz stereo format before streaming. The worker restores idle and releases USB interfaces on normal exit. A timeout cannot interrupt a blocked system call.
