# Studio Picture

Temporary first-picture experiment. Use **StudioPicture.nro only** in
`sdmc:/switch/StudioPicture/`. The app runs in the foreground. There is no
boot module, persistent TV setting change, charging request, controller
emulation or audio test. Save your work before testing.

1. Start unplugged and open Studio Picture from the Homebrew Menu.
2. Connect the upstream monitor cable directly after the prompt. Press A
   once when ready. Use the same video input as the earlier Studio Link
   test. Keep the app in front and leave the console awake.
3. Look for color bars and a countdown on the external display. The console
   panel may briefly go dark. B requests an early return. No button is
   required to return. Do not press Home, sleep or switch apps.
4. After the result and disconnect status, unplug. Press X to save a new
   numbered CSV beside the NRO. Wait for Saved before exiting with Plus.
   If the test cannot start, press X before unplugging.

If the screens stay dark for 25 seconds, unplug. If suspended, resume the
app to let cleanup run. Reboot if the handheld screen or automatic mode
does not recover. Do not repeat a failed restore without rebooting.

## Scope and limits

Uses the Studio Link checks, then requires a fresh ready signal before
temporarily requesting TV policy. Uses the one-byte policy query available
on Horizon 23 or later. A failed query or a nonautomatic starting policy
blocks the change. The worker allows up to five seconds for the console mode notification,
then requests the previous automatic policy after a ten-second viewing
window or on cancellation. It checks the readback. If another policy
has taken over, it leaves that policy alone. Cleanup then checks handheld
mode and the connection before requesting DP exit.

Version 0.1.1 monitors the USB-C status registers independently during
the screen change. The mode column then tracks the last applet observation
and cradle 255 means unsampled. The log includes the longest interval between
USB status reads, lead time and the two raw words returned by OMM command 50.
A read error or polling gap can still prevent an exit request. Unplug after
the result even if the monitor stayed black.

The timer runs separately from rendering. Process suspension, service hangs,
or termination can interrupt recovery. The operating system shares the USB-C
controller. Diagnostic logs include policy results, mode observations and DP
status. A person must confirm a visible image on the external monitor. The
test cannot prove a pixel timing from applet state.

Build with devkitA64 and libnx using `make`. Run the policy checks with
`cc -std=c11 -Wall -Wextra -Werror check.c -o /tmp/piccheck && /tmp/piccheck`.

[Switchbrew OMM commands](https://switchbrew.org/wiki/OMM_services#omm) ·
[Studio Link and controller references](../studio-link/README.md)
