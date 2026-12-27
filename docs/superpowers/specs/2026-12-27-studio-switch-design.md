# Studio Switch for games

The user wants direct video during games on a first-generation Switch with
Atmosphère, the Studio Display speakers, charging while playing, and a long
play test. They selected boot startup, automatic switching for the recognized
Studio Display, automatic handheld return on unplug and a disable control.

## Approaches

- The chosen service starts at boot. It can observe a plug event with a
  game already running. A bad boot build has a wider impact, so the service
  needs an independent SD recovery path and a small fixed memory budget.
- An on-demand service avoids a boot dependency but requires launching
  something after every restart. The user chose the automatic approach.

A foreground NRO proved a picture can appear. It cannot own the connection
while an unrelated game runs. A resident module will handle switching.
A separate Homebrew Menu app will show status and control it.

## Experience and boundaries

    Studio Switch                 Automatic switching ON
    Display    Waiting for Studio Display
    Audio      System speakers
    Power      On battery
    Session    00:00                 Last event    Ready
    A   Disable automatic switching     X   Audio     +   Exit

The proposed first game build is for Horizon 23.x and this 2022 display
model. Use detached or wireless controllers. Leave MissionControl and
attached-controller assignment alone. Do not install an overlay or the
upstream AR module. No persistent TV, volume, brightness or charging changes.
No game patches, network service or collection of USB serials, sound or game
identifiers. Confirm a visible picture, audible game audio and charging
independently. A successful TV policy change cannot establish any of these.

## Connection lifecycle

- Use an isolated Atmosphère program ID and fixed heap. Load the service
  through its own boot flag. Require a separate enabled marker. The control
  app can clear it without uninstalling. Missing or unreadable means disabled.
  Remove the boot flag from the SD card and reboot to recover without running
  the app. Refuse installation over an unrelated title or concurrent AR
  driver. While testing do not launch a probe that controls DP concurrently.
- Let the system finish booting. Require a detached baseline, then allow a
  stable fresh plug. On cold boot with the cable already attached, prompt
  for replug in the control app. Use read-only USB host discovery of one
  Apple 05ac:1114 device before any DP command. Match product, not a serial.
  Check for a consistent attachment, USB host role, safe bus, no faults,
  idle controller, no existing dock or DP session, and automatic video policy.
  The Mac sees this USB ID. Visibility under Horizon must be verified.
  An unrecognized port stays untouched. If the ID never appears before DP,
  report the blocker and gather evidence before broadening recognition.
- Adapt the verified automatic BM92T sequence. Validate fresh matching
  capabilities including the receptacle mask. Select the tested C assignment
  only if advertised. Wait for stable DP enable and hot-plug signals.
  Use one bounded attempt per plug. Skip stale or unrelated controllers.
  Never read the clear-on-read alert register or program power settings.
- Save and check automatic policy before requesting TV mode. Monitor port
  state separately from slow mode transitions. Verify policy, actual mode
  and resolution. Allow for the measured four-second switch, with a bounded
  startup deadline. Remain active until unplug, disable, owner change,
  sustained link loss or sleep. Restore the owned original policy, verify
  handheld return and retry a transient failed restore. Never overwrite a
  competing policy. Only issue a DP exit on the same attached partner.
  Require a replug after a failure. No rapid reconnection loop.
- Dedicate a thread to immediate power-state acknowledgements without file,
  display, controller or USB calls. Block new work during sleep and shutdown,
  reconcile our outstanding policy after wake and wait for physical unplug
  and replug before a new attempt. The first version favors predictable
  recovery if the cable was swapped during sleep.
  If a required service is unavailable, stay inactive with a diagnostic.

The service tracks ownership only in memory after observing Auto and
issuing its TV request. Restore only that outstanding request if the current
policy is still TV and no actual dock is present. Treat a different policy
as loss of ownership. On read error retry without writing until verification.
An identical request from another program is indistinguishable. The build
assumes no concurrent TV-policy override. Never clear a policy found at boot.

## Audio and charging

The Mac reports USB speakers. The first implementation uses Horizon's audio
driver and checks for a USB audio streaming interface on the matched display.
Prefer the display's native USB route if available and if the user has not
selected headphones or Bluetooth. Verify the active route. Preserve the
system route or restore it on a failed attempt. Release only our own change
on disconnect, without undoing a later user selection. Record route, mute
and volume readbacks where supported. Never increase volume. Test with
audible game sounds. If the device cannot be selected, record the limitation.
Include an optional, explicitly selected Switch speaker fallback for
silent displays. Preserve headphones and Bluetooth. This fallback does not
pass the display-audio test. If Horizon cannot drive the speaker interface,
evaluate the dependency on a separate USB audio driver using the evidence.

Support both verified source/host video on battery and host operation with an
existing, stable, system-negotiated power input. Revalidate role, input
contract and chip state before starting or continuing. A charging-only
device connection must stay untouched. No undocumented role swaps, forced
voltage, or charge emulation. Report power direction, charging flag, input
limits and battery trend during gameplay. The working cable previously
left the Switch supplying 5 V. If it never receives power, mark simultaneous
charging blocked on this setup and evaluate a different power path with the
user. A battery icon or a power offer alone does not pass this test. Compare
fresh attachments and check for system-negotiated input while disabled too.
Do not change a working video connection to try to force charging.

## Verification and delivery

- Run host state-machine tests including the working trace timings,
  unrelated devices, failed access, busy or missing sensors, invalid pins,
  aborted setup, unplug at each step, lost signal, competing policy, mute
  and audio fallback, both power roles, sleep and wake, and a simulated
  extended session. Build the service and control app with pinned tools.
  Inspect artifacts and checksums, keep source and results separate.
- Install only the new service, control app and enable files. Verify readback
  and eject. Confirm healthy boot and disable control. Test a Mac or charger
  as a negative control, then the display while a game runs. Check picture,
  sound source, controller behavior, unplug, reconnect and sleep recovery.
- Keep a bounded local event log with periodic session health, power, battery
  and audio snapshots. Target 30 minutes of continuous real play with a
  partially charged battery. Verify no unexpected drop or restart and ask
  the player to confirm picture and audible sound. Charging passes only
  with input power, reported charging and a sustained net battery gain.
  Record unknowns separately from failures. Do not call simulations hardware
  tests. Packaging, code layout and exact debounce intervals are builder choices.
