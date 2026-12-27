# Studio Lab 0.3.3

The app reads the nine-byte configuration header before requesting the
complete descriptor. The cached length was 1,116 bytes while the display
advertised 1,872 in the first test. A changed header, truncated transfer
or malformed audio descriptor prevents playback. On the measured 1,872-byte
configuration, audio ends at byte 991. Only the observed USB audio interface
sequence followed by HID interface 5 permits this boundary. An invalid
length at byte 1,006 falls outside that audio function.

Use with Studio Switch 0.2.2. Install only `switch/StudioLab/StudioLab.nro`.
There are no boot changes. Save your game and test with no game running.

Boot unplugged, wait 30 seconds, open Studio Lab with a wireless controller,
then connect the display. Wait for Ready. Press **X** once for a direct
speaker test. Stay in the app until the result appears. Listen for a
quiet left pulse, then a right pulse. Note the rate, packet count, result
and what you heard. If it asks you to exit, press + and unplug before
another attempt. A failed trial might require a reboot.

- **X** temporarily uses two available USB Audio Class 2 interfaces on a
  single 05ac:1114 display in configuration 1. It reads the current clock on
  AudioControl 2 and checks the descriptor for stereo packed PCM24. On
  playback interface 4 it selects alternate 1, checks the active endpoint
  and clock again, then attempts 600 ms at the existing rate. It closes the
  endpoint, requests alternate 0 even on a selection error, checks idle and
  releases the interfaces. Unplug if idle is unconfirmed.
- **A** retains read-only inspection of available streaming interfaces 3
  and 4. It makes no alternate setting changes.
- **Y** plays the default system test for comparison. **+** exits.

No microphone samples are read. There are no volume, output route, clock,
power, display policy or device configuration changes. The app logs to
`switch/StudioLab/speaker-NNN.txt`. Successful transfers alone cannot
establish audible playback. This test does not route games through USB.

The [service field test](../../studio/README.md) describes the separate
powered wake trial. If repeating the speaker test after waking, keep the
cable attached and wait for Ready first. Never sleep during a transfer.

The timing test follows the absolute USB frame scheduling described in the
[EO-IC100 hardware notes](https://github.com/2seunghee/eo-ic100-switch/blob/main/docs/PLAN.md).
That project tested a different device. Here the app first checks for a
one-millisecond counter. It starts 16 frames ahead and submits a single
packet at a time with six separately tracked buffers. Each request uses
the current rate and the display's packed 24-bit format. No system driver,
interface preemption, parameter sweep or volume controls are included.

Build with the studio-speaker workflow. The host tests cover descriptor
validation, clock ranges, PCM packing, completion checks and the cleanup
sequence under injected faults. Hardware is required for actual USB timing.
