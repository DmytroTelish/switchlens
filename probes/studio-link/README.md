# Studio Link

Temporary foreground experiment for a self-powered USB-C display. **Active**
test, separate from the read-only Studio Probe. Use only the Studio Link
NRO. No boot installation, TV mode request, controller emulation, power
request, role swap or persistent settings change.

1. Save your work. Disconnect USB-C and open Studio Link from the Homebrew
   Menu. Start unplugged for a second.
2. Move the computer end of the working monitor cable to the Switch. Use
   the display's upstream video port directly. Do not use a dock or hub.
3. Wait for the prompt, then press A once. Keep the app in front. Avoid
   Home, sleep or swapping cables during the test. B requests cancellation.
   If the prompt never appears, press X while connected to save the
   observations, then unplug and exit.
4. Wait for the result and cleanup, unplug, press X and wait for Saved.
   Plus or Minus exits. Logs are numbered files next to the NRO.
   Each launch allows one attempt. Replug before another attempt.

The screen on the monitor may stay black. A positive result requires both
DP enable and the hot-plug signal for 200 ms. It cannot confirm a valid
picture, timing or audio. The power and data role checks are preconditions.
They do not uniquely identify the display.

## Boundaries

A fresh unplugged baseline and two seconds of stable host/source operation
are required. The observed case is a 5 V offer with zero requested current.
The test sends one automatic DP entry request, checks command status, and
reads the length-prefixed sink capability twice. It uses advertised pin C
or D only, selecting the receptacle or plug mask as appropriate. It sends
one configure-and-start-HPD request and watches the two signal bits. The
normal stop path sends one stop-and-exit request and checks status again.

This is experimental. Horizon shares the USB-C controller. There is no
exclusive lock, and status polling cannot guarantee command ownership.
The test avoids the clear-on-read alert register and manual PD exchanges.
On interrupted sampling, changed roles or lost attachment, further writes
stop. If cleanup cannot be confirmed, unplug the cable. Reboot if USB-C
does not recover. Polling timeouts assume system service calls return.

## Building and checking

Build with devkitA64 and libnx using `make`. Run the host checks with
`cc -std=c11 -Wall -Wextra -Werror check.c link_test.c -o /tmp/linkcheck && /tmp/linkcheck`.

- [Switchroot connector and pin handling](https://github.com/CTCaer/switch-l4t-kernel-4.9/blob/2d0059fd3167a8df756de2aa0489d4aa70a9fc15/drivers/misc/bm92txx.c#L701-L779)
- [Switchlens automatic DP sequence](https://github.com/Fireball122/switchlens/blob/aceda89f2594b03d83aab33112a7c0820478c804/sysmodule/source/main.cpp#L413-L448)
- [Switchbrew port manager](https://switchbrew.org/wiki/USB_services#usb:pm)
