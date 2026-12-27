# Studio Probe

Temporary read-only experiment on the `studio-display-probe` branch. The app
observes the connection, without activating video. Use only the standalone
NRO from the Studio Probe workflow. Leave the AR sysmodule and overlay out.

Copy it to `sdmc:/switch/StudioProbe/StudioProbe.nro` and open it from the
Homebrew Menu. It runs in the foreground and starts a trace in memory.

1. Leave USB-C disconnected for three seconds.
2. Connect the Switch directly to a Mac for five seconds, then disconnect for three.
3. Use a full-featured USB-C video cable from the Switch to the powered display's
   upstream port (lightning bolt). Leave it connected for ten seconds. The
   Studio Display can stay black throughout this test.
4. Unplug, wait three seconds, then press X to save a new numbered CSV next
   to the NRO. Wait for the saved path before exiting with Plus or Minus.
   Y starts a new trace in memory. Exiting without saving discards the trace.

One sample every 250 ms, retaining changes and a heartbeat roughly once a
second, up to the newest 1200 rows. The trace contains elapsed times, OS
version, port roles, charger information, applet display state, controller
status words and cached power offers. No device serials, network or USB
data transfers. No boot files, persistent settings or controller remapping.

## What the readings mean

- USB host (DFP) and power sink can coexist. The OS and chip use reversed
  numeric encodings for data roles. A raw zero with a failed read has no
  meaning. Result codes are hexadecimal, 00000000 means success, 7fffffff
  means skipped. A failure to open a service is not a compatibility verdict.
- Input limits are reported limits, not measurements of consumption. The
  source's first fixed 5 V offer can indicate support for a data role swap.
  The list is cached, so corroborate it against attach and power state.
- The applet resolution is a rendering size. Neither this nor an asserted
  hot-plug signal proves the display has received a picture.
- The chip reads are combined register-address and receive transactions.
  Only STATUS1 (03), DP_STATUS (18) and cached source offers (08) are read.
  No alert reads, command writes, role swaps or power requests are issued.

## References

- [Switchbrew USB port manager](https://switchbrew.org/wiki/USB_services#usb:pm)
- [Switchroot BM92T driver](https://github.com/CTCaer/switch-l4t-kernel-4.9/blob/2d0059fd3167a8df756de2aa0489d4aa70a9fc15/drivers/misc/bm92txx.c)
- [Atmosphere register reads](https://github.com/Atmosphere-NX/Atmosphere-libs/blob/6a7cd000308f1db6598363505531c480d179b184/libstratosphere/include/stratosphere/i2c/i2c_register_accessor.hpp#L24-L41)

For local checks run `cc -std=c11 check.c -o /tmp/studio-check && /tmp/studio-check`
in this directory. The Makefile uses devkitA64 and libnx. The workflow pins
the versions used for the standalone build.
