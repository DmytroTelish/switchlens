# Studio Switch Implementation Plan

> **For agentic workers** Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task by task.

**Goal** Connect the Studio Display automatically during games and verify video, audio, power and recovery on the console.

**Architecture** A fixed-memory Atmosphère service owns one DP session per fresh plug. A Homebrew Menu app writes enable and audio preferences and shows the service's local status. Portable logic reuses the Studio Link sequence and adds explicit policy ownership and sleep handling.

**Tech stack** C11, devkitA64, libnx, Python packaging, GitHub Actions and Clang sanitizers.

**Spec** [Approved design](../specs/2026-12-27-studio-switch-design.md)

## Global constraints

- Horizon 23.x. First-generation Switch, Studio Display 05ac:1114, pin C.
- Require fresh attach after boot, wake or failure. Never take over a pre-existing TV policy.
- No changes to MissionControl, user volume, TV settings, power contracts or roles.
- No USB device claims, raw alert reads, overlays, game patches or network runtime.
- Keep private traces out of Git. A full test needs real gameplay for 30 minutes.

## Review focus

- Non-display host accessories with matching power fields must remain untouched.
- A slow operation mode transition must not trigger a false unplug.
- A fault, sleep or cable replacement must block stale DP commands.
- A selected headset or a later user audio change must win.
- Flat battery, unavailable measurements and power output must not count as charging.

### Task 1 — Connection and route logic

Create `studio/engine.{h,c}` and `studio/check.c`. Adapt the existing portable
`probes/studio-link/link_test.{h,c}` with its original guards as the default.
Expose `void step(Engine *e, const Input *in, uint64_t ms)` with explicit
port, USB match, policy, mode, audio, power and sleep inputs. Hardware
actions are callbacks supplied by the platform or the test.

- [ ] Write failing state tests for stable identity, no fresh plug, ID mismatch,
  ambiguous match, refused entry, timeouts, sleep, owner change, early unplug,
  charging states and audio interruption. Assert the essential invariants.

```c
assert(unrelated.dp_commands==0 && unrelated.tv_requests==0);
assert(slow.active && slow.tv_requests==1);
assert(replaced.exits==0 && replaced.restores==1);
assert(headset.route_changes==0);
assert(!flat.net_gain && !source.net_gain && !unknown.net_gain);
```

- [ ] Run `cc -std=c11 studio/check.c studio/engine.c probes/studio-link/link_test.c -o /tmp/studio-check` and confirm missing implementation.
- [ ] Implement matching, source and sink checks, pin validation, ownership, recovery, temporary audio selection and battery evidence. Hold video across a simulated 30-minute game, including a 4.34-second transition.
- [ ] Run the same compile command and `/tmp/studio-check` plus the original probe tests. Expect all assertions to pass. Commit the logic and tests.

### Task 2 — Boot service and control app

Create `studio/main.c`, `studio/controller.c`, `studio/shared.h` and
`studio/config.json`. Share the status schema, enable marker and audio
preference under `sdmc:/switch/StudioSwitch`. Consume `step` in the
service and display current and last-session status in the control app.

- [ ] Write a failing package check in `studio/verify.py` for a unique ID,
  restricted service list and expected payload only.

```python
assert not {"hid:dbg", "hid:sys", "hid"} & set(config["service_access"])
assert {"omm", "usb:pm", "usb:hs", "i2c", "psm", "audctl", "psc:m"} <= set(config["service_access"])
assert config["program_id"] == "0x4200000000534450"
```

- [ ] Run `python3 studio/verify.py` and observe missing config.
- [ ] Implement fixed heap, immediate PSC acknowledgements, bounded hardware adapters, readback and recovery, a sparse size-limited log and independent disable control. No display work in a sleep callback.
- [ ] Add `studio/build.py`, `.github/workflows/studio-switch.yml` and `studio/README.md` with build, install, rollback and game test instructions. Reuse pinned toolchain and libnx versions.
- [ ] Run `python3 studio/verify.py` and host tests. Commit. Cross-build on the fork, inspect program metadata, NRO and exact archive paths and verify the download digest.

### Task 3 — Hardware handoff

- [ ] Confirm Hekate SD identity, exclude title and AR conflicts, stage only the approved paths and verify bytes. Write the boot flag last. Eject.
- [ ] Check boot, control toggle, USB identification and Mac negative control. Verify game video, active audio route and user-heard audio, attached power state, unplug, reconnect and sleep. Compare system-selected power roles.
- [ ] Inspect local logs for 30 minutes of real gameplay, battery gain under load, dropouts and recovery. Report each unverified or blocked case explicitly and keep rollback available.
