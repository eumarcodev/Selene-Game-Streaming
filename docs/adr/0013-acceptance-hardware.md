# ADR 0013: Acceptance hardware

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0002, ADR 0008, ADR 0009, ADR 0010, ADR 0012, ADR 0014

## Context

Unit tests, sanitizers and mutation testing (ADR 0008, ADR 0009) cannot show that a stream looks and feels right: decoder
behaviour, presentation regularity, input and the overlay depend on real GPUs and displays. The project rules already
require this for Android: performance claims need an alternated A/B (base, new, new, base), 60 s each, on the scenario the
change affects, and each change is tested by hand on a real device (`CLAUDE.md`, "Workflow preferences").

Current Android bench tooling lives in `../bench-scripts` (workspace folder, outside this repository): adb scripts that
wait for UI elements (`uiautomator dump`), edit debug preferences, run timed sessions and compute presentation regularity
(`run3.sh`, `run4.sh`, `regularity.sh`, `regularity.awk`, `autosetup.sh`, `edge.ps1`). Scripts quit the session cleanly
(Back, "Quit Session", confirm) and restore preferences. The Android bench uses the project's own devices; it must be
described generically here because the code must stay device-independent.

The owner's hardware for desktop: a PC with a Ryzen 7 5700X, a Radeon RX 9070 XT and a 165 Hz display, where Helios runs on
the same machine as the client. A laptop is expected later; the owner will dual-boot it with Windows and Linux
(owner decision 2026-12-06). The owner does not own an ROG Ally X, the device
that started the request.

## Decision

### Platform tiers

Owner decision 2026-12-06. Every platform a release builds is in exactly one tier, and the
README and every release note state each platform's tier in these words:

| Platform | Tier | Acceptance hardware | Label in README and release notes |
|---|---|---|---|
| Android | Accepted on hardware | the bench devices (decision 3) | none needed |
| Windows (x64) | Accepted on hardware | the owner's PC now; the laptop (Windows side) once it arrives | "accepted on one machine" until the laptop is in use |
| Linux (x64, AppImage) | Published, not tested on hardware | none until the dual-boot laptop (Linux side) | "not tested on hardware" |
| ROG Ally X (Windows handheld) | Not tested | none; the owner does not own one | "not tested, not supported" (decision 2) |
| macOS, iOS, Switch | Not built for release | none | not published (ADR 0010) |

- "Accepted on hardware" means the checklist of decision 4 passed on the listed hardware for that release.
- "Published, not tested on hardware" means CI builds and tests it (core tests, ADR 0009) and it ships, but nobody
  ran it on a real machine; the label must be in the README and in every release note, and it must not be described
  as supported. A failure in its build still blocks the stable like any platform (ADR 0002).
- A platform moves up a tier only when its hardware exists and one release passed decision 4 on it; this ADR is then
  updated (Linux moves when the dual-boot laptop passes once on its Linux side).

### Acceptance rules

1. Desktop acceptance hardware:
   - the owner's PC (Ryzen 7 5700X, RX 9070 XT, 165 Hz), with Helios on the same machine;
   - the laptop once it arrives, dual-booting Windows and Linux: it becomes acceptance hardware for both (a second GPU
     vendor, if it has one, and a second display configuration are further reasons to want it);
   - until the laptop arrives, a Windows release is "accepted on one machine" and its notes must say so.
2. The ROG Ally X is not tested. The README of the desktop client must state, clearly and near the top of the Windows
   section, that the project does not own this device, that it was not tested on it and that it is not supported or
   promised to work. Reports from users on it are welcome as issues.
3. Android acceptance uses the existing bench devices (at least one per codec path that changed: MediaCodec and PyroWave).
   The bench is a way to measure, never a source of code: no model or vendor checks and no constants measured on bench
   devices go into the code; behaviour is decided from what the OS reports at runtime.
4. "Accepted on hardware" for a release means, for each accepted-tier platform whose paths changed (ADR 0002):
   1. the release candidate installs (or upgrades over the previous release) and starts on that hardware;
   2. pairing with Helios works from a clean state, and an already paired host still works after the upgrade;
   3. a session of at least 60 s starts and streams with each codec the release touched (HEVC; PyroWave when changed),
      with video, audio and input working;
   4. the stream is ended through the normal path (quit the session), and the host is left with no open session;
   5. for a performance change, the alternated A/B measurement exists and its numbers are in the PR and the issue; if the
      gain does not show, it is reported and not published as an improvement;
   6. the result (machine, build, what was tested, what was not) is written in the issue or release notes.
5. Same-machine measurements (host and client on one PC) show functional correctness and relative A/B differences. They
   must not be quoted as network or Wi-Fi performance, and they must not be the only evidence for a change whose effect
   depends on the network (FEC, bitrate control, pacing under loss). Those need a separate network test (cable and Wi-Fi),
   and stay untested until one is done.
6. Test sessions must follow the workspace rules: use only the test window on the virtual display, never move, resize or
   focus windows the tester did not open, never quit an application another client is streaming, and restore the
   preferences afterwards.

7. A stable rebuilds every platform from the promoted commit (ADR 0002), so the stable binary of a platform whose paths
   did not change was not the binary accepted in an RC and is not re-accepted (owner decision on the release train).
   The release notes say which platforms were accepted in this release and which only rebuilt.

## Alternatives considered

- **Buy or borrow an ROG Ally X before the first desktop release.** Rejected as a requirement (the owner decided not to);
  welcome as a contribution, but untested hardware must not be claimed.
- **Claim support from emulation or the same Windows build.** Rejected: handheld thermal, power and input differences
  are exactly what a same-GPU PC does not show.
- **A cloud or CI GPU runner for acceptance.** Rejected: not realistic for display, input and presentation timing, and
  adds cost; it may still run headless core tests (ADR 0009).
- **Device-specific tuning for the bench devices.** Rejected: it violates the generic-code rule and would not help users
  with other devices.

## Consequences

- Positive: an honest, short acceptance definition; claims limited to what was measured.
- Negative: a single desktop machine at first, with one GPU vendor, so vendor-specific decoder or driver problems (for
  example NVIDIA or Intel) will be found by users; the README and notes must say it.
- Cost: time per release for the manual checklist; maintenance of the bench scripts and a desktop equivalent (a script that
  starts a timed session and collects regularity, reused from `../bench-scripts` where possible).
- Follow-up: a desktop bench script; the laptop acceptance when it arrives; a network test plan when a Wi-Fi setup is
  available.

## Verification

- The release notes and the issue list the hardware used and the checklist result for each platform built.
- The README names the ROG Ally X as not tested and shows the tier of every published platform; a release-notes check
  (ADR 0010) fails a release whose notes lack the Linux "not tested on hardware" label while Linux is in that tier.
- Review checklist: PRs claiming a speed-up carry the alternated A/B numbers; PRs contain no device or vendor checks.
- After each stream test the host shows no leftover session.

## Open questions

- Which Android bench devices count as the minimum set per release, and where that list is kept (it is not in this
  repository today).
- When the laptop arrives: its GPU vendor decides how much vendor coverage can be claimed (see above).
