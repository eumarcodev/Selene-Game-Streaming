# ADR 0001: Monorepo scope and repository rule

- Status: Accepted
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0002, ADR 0003, ADR 0004, ADR 0009, ADR 0010

## Context

Selene started as an Android-only client (an independent fork of Artemis, itself a Moonlight fork). A user asked for
Selene on Windows (ROG Ally X). The owner does not own that device. The choice was between one fork per platform and one
multiplatform project; the owner chose one project, with proper engineering and a longer timeline.

Facts about the current repository:

- It is `eumarcodev/Selene-Game-Streaming`. The Gradle project, the Java sources (`app/src/main/java/com/limelight/`),
  the ndk-build native code (`app/src/main/jni/`) and the `:pyrowave` CMake module (`pyrowave-android/`) sit at the root.
- The Android `versionCode` is derived from the git history: `code=$(( $(git rev-list --count HEAD) * 10 ))`
  (`.github/workflows/build.yml`, line 112). `.github/RELEASING.md` explains why: Google Play rejects a `versionCode`
  it has already received, on any track, and rejects a lower one. A new repository would restart the commit count and
  every build would be refused by Play (and by Android as an update).
- `.gitmodules` lists two submodules: `app/src/main/jni/moonlight-core/moonlight-common-c`
  (`eumarcodev/moonlight-common-c`) and `third_party/pyrowave` (`eumarcodev/pyrowave`).
- Library changes follow a ritual: PR to the library `develop`, PR `develop` -> `master` of the library, then a
  separate PR in the app that bumps the submodule. The `master-develop` ruleset requires pull requests on `master` and
  `develop` and has no bypass. `GITHUB_TOKEN` cannot push to another repository, and events it creates start no
  normal workflow runs (a pull request it opens gets its runs only in an "approval-required" state, GitHub docs
  "GITHUB_TOKEN", checked 2026-12-06), so the library bump PR is opened by hand today.
- The README has a "Lineage and credits" section (Moonlight, Artemis, Sunshine/Apollo, PyroWave). It must stay as is.
- A spike with a moonlight-qt fork streamed HEVC from a local Helios (session start 2.6 s, D3D11VA, RX 9070 XT). The fork
  was deleted afterwards: moonlight-qt is a proof that the host works with a desktop client, not the base of Selene.

Without a decision, each platform would grow its own repository, version and release flow, and the protocol and
codec logic would be copied between them.

## Decision

1. The client lives in one monorepo: the current repository `eumarcodev/Selene-Game-Streaming`. Its target layout is:

   ```
   core/            C++ core, no Qt types, C facade (ADR 0003)
   platform/        per-OS code: decoders, audio, input, key storage
   apps/android     the current Android app and its Gradle root, moved with no behaviour change
   apps/desktop     Qt 6 / QML application (Windows first, then Linux; macOS later)
   apps/ios         later, after the licence question is settled
   apps/switch      later, homebrew, no PyroWave without a Vulkan-free port
   docs/adr         these records
   third_party/     submodules (pyrowave, moonlight-common-c)
   ```

2. Repository rule: a separate repository exists only when the code tracks an active upstream or is consumed by both
   the host and the client. Everything else lives in the monorepo.
3. Therefore these stay separate and enter as submodules: Helios-Server (the host; it merges upstream and its `.git` is
   2.1 GB), `moonlight-common-c` (merges upstream master) and `pyrowave` (active MIT fork, consumed by host and client).
   In the target layout both submodules sit under `third_party/`, because the desktop build needs `moonlight-common-c`
   too. `moonlight-common-c` moves from `app/src/main/jni/moonlight-core/moonlight-common-c` to
   `third_party/moonlight-common-c` in the build-system PR of ADR 0004 (decision 7), not in the restructure PR: today
   `app/src/main/jni/moonlight-core/Android.mk` lists its sources by relative path, and that file is deleted in the
   same later PR.
4. The protocol ritual stays: library PR to `develop`, library `develop` -> `master`, then a bump PR in the app. The bump
   PR is opened automatically by a GitHub App that the owner creates and whose credential the owner holds. The App is
   needed because of the `master-develop` ruleset (changes only by PR), and because `GITHUB_TOKEN` can neither reach
   another repository nor start normal workflow runs (ADR 0009 decision 8). The same App token opens the
   `chore: start X.Y.0` bump PR of `promote.yml` (ADR 0002 rule 2). Until the App exists both bumps stay as today
   (manual library bump; `github.token` for the version bump) and the required check of ADR 0009 is not enabled.
5. The owner will not pull from Artemis again: the history is already independent. The README lineage and credits
   section is not changed by this ADR or by the restructure.
6. The restructure is one pull request with no behaviour change, done only after ADR 0002 is approved, and validated by
   installing its RC as an upgrade over the previous one. It **moves files only**; it keeps ndk-build and the
   `:pyrowave` Gradle module exactly as they are. Replacing ndk-build with CMake and dissolving `:pyrowave` is a
   separate, later PR (ADR 0004 decision 7). The restructure PR moves:

   | From (repository root today) | To |
   |---|---|
   | `settings.gradle`, `build.gradle`, `gradle.properties`, `gradlew`, `gradlew.bat`, `gradle/` | `apps/android/` (the Gradle root) |
   | `app/` (Java, resources, `src/main/jni/` with the `moonlight-common-c` submodule inside it) | `apps/android/app/` |
   | `pyrowave-android/` (`:pyrowave`) | `apps/android/pyrowave-android/` |
   | `robolectric.properties` | `apps/android/` (whether anything reads it is checked in the PR; no file in `app/build.gradle` refers to it) |

   It changes only what the move forces: the submodule path in `.gitmodules` (`git mv` of the submodule), relative
   paths that leave the Gradle root (`pyrowave-android/build.gradle` line 6 and `pyrowave-android/CMakeLists.txt`
   line 5 point to `../third_party/pyrowave`), and the paths in the workflows (`.github/workflows/build.yml` lines 66,
   79, 119, 128, 149-150: submodule init, `ndkVersion` grep, `./gradlew`, output paths), with `working-directory:
   apps/android`. These stay at the root: `third_party/`, `version.txt`, `.github/`, `docs/`, `README.md`,
   `LICENSE.txt`, `branding/`, `fastlane/` (store metadata under `fastlane/metadata/android`), `store-assets/`,
   `LuaScripts/`, `appveyor.yml` (its fate is ADR 0002's open question). `local.properties` is git-ignored and
   each developer recreates it under `apps/android/`.
7. moonlight-qt must not be used as the base of the desktop app. The code of the spike is not kept.

## Alternatives considered

- **A new repository for the desktop client.** Rejected: it restarts `git rev-list --count`, so the Android `versionCode`
  would drop and Play would refuse the updates; it also splits the core from its two consumers.
- **One repository per platform (Selene-Windows, Selene-iOS, ...).** Rejected: the owner asked explicitly against a patchwork
  of repositories; protocol, codec and auto-setup logic would be copied and drift.
- **Keep a moonlight-qt fork as the desktop client.** Rejected by the owner: the spike proved the protocol path, but its
  architecture is not the target (Qt-free core, C facade, own quality gates, PyroWave).
- **Merge Helios, moonlight-common-c and pyrowave into the monorepo.** Rejected: Helios has a 2.1 GB history and is a
  different product with its own release; the other two track active upstreams and are consumed by the host as well.
- **Monorepo through a tool such as `git subtree`.** Rejected: it hides upstream history and makes upstream merges harder
  than a submodule bump.

## Consequences

- Positive: one version, one release train (ADR 0002), one place for the core and its tests; `versionCode` stays valid.
- Negative: the repository grows and CI needs path filters to stay fast (ADR 0009); contributors to the host still work in
  two repositories when a protocol change is involved.
- Follow-up: the restructure PR; then the build-system PR of ADR 0004; a GitHub App for bump PRs (owner action, also a
  prerequisite of the required PR check, ADR 0009); update the README "Building" section and the `CLAUDE.md` files after
  the move (build commands gain `apps/android`); the issue tracker stays in `eumarcodev/Helios-Server`.
- Cost: the moved paths change `git blame` flow (use `git log --follow`) and every path in the workflows. Splitting
  the move from the build-system change costs one more RC and upgrade test, and keeps each risk reviewable alone.

## Verification

- A review checklist item: a new repository or submodule is accepted only with a written link to the rule in the Decision.
- `git rev-list --count` of the default branch never decreases (history is never rewritten; the `master-develop` ruleset
  already forbids force-push).
- The restructure PR: `git diff --stat -M` of the PR shows every Android file as a rename (100% similarity) except the
  files listed in decision 6 as forced edits; no `Android.mk`, `Application.mk`, `CMakeLists.txt` or `*.gradle` content
  change other than relative paths; the APK native library list and `aapt dump badging` (package, versionName,
  versionCode) match the previous RC; its RC installs as an upgrade over the previous one on a real device with
  pairing kept.
- `git diff` of the README lineage section is empty across the restructure.

## Open questions

- Who creates the GitHub App and which repositories it is installed on (owner action, not yet done). It gates the
  bump automation (decision 4) and the required PR check (ADR 0009 decision 8).
