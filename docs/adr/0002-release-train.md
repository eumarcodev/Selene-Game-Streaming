# ADR 0002: Release train

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0001, ADR 0004, ADR 0005, ADR 0006, ADR 0009, ADR 0010, ADR 0013

## Context

### The current train (one app, Android)

Releases are made only by the workflows in `.github/workflows` and documented in `.github/RELEASING.md`. There are no
release or hotfix branches; `develop` is the default branch and `master` holds released code. Both are protected by the
active ruleset `master-develop` (rules: deletion, non_fast_forward, pull_request; no required status checks today).

1. **`rc-queue.yml`** runs on every push to `develop`. Its `paths` filter (lines 14-20) is "everything, minus `**.md`,
   `docs/**`, `.github/**` and `version.txt`, plus `.github/workflows/build.yml`". It reads `version.txt` (`X.Y.Z`),
   refuses a version that is already tagged or lower than the latest stable (lines 51-58), skips a commit that is
   already an RC or already on `master` (lines 60-68), numbers the next `vX.Y.Z-rc.N` and dispatches `rc.yml` (line 71).
2. **`rc.yml`** (`concurrency: rc`, `cancel-in-progress: true`, so a newer merge cancels an RC still building) calls the
   reusable `build.yml` twice in parallel from the same commit: `build` with `X.Y.Z-rc.N` and `build-stable` with `X.Y.Z`
   (lines 70-93). The RC is published as a pre-release tagged `vX.Y.Z-rc.N` (lines 95-121); the stable build is kept as
   the run artifact `selene-android-stable` (plus `selene-android-stable-play` when `PLAY_PUBLISHING` is `true`) for 90
   days. With `PLAY_PUBLISHING`, `play.yml` uploads the RC bundle to `PLAY_RC_TRACK` (lines 123-137).
3. **`build.yml`** builds `assembleNonRoot_gameRelease` (and `bundleNonRoot_playRelease` for Play) with
   `fetch-depth: 0`. `versionCode` is `git rev-list --count HEAD` × 10, +1 when the version has no `-` (stable)
   (lines 106-119). APKs are renamed `Selene-<version>-nonRoot-<abi>[-unsigned].apk` (lines 124-133); the Play bundle
   is `Selene-<version>-play.aab` plus `mapping.txt` (lines 143-151). Its header comment (line 4) still says it is
   called by `pr.yml`, which no longer exists (removed in Helios-Server#136).
4. **`stable-queue.yml`** runs on every push to `master` (the merge of the PR `develop` -> `master`). It reads
   `version.txt`, does nothing if `vX.Y.Z` exists or if nothing that goes into the build changed since the latest
   stable (lines 50-60), fails if there is no `vX.Y.Z-rc.*` tag (lines 62-63), and dispatches `promote.yml` with the
   version and the merge commit (line 65).
5. **`promote.yml`** checks that the `master` commit builds the same as the latest RC (only Markdown, `docs/`,
   `.github/` other than `build.yml` and `version.txt` may differ, lines 89-98). It then looks for the RC run that still
   has the stable artifacts (lines 118-145) and downloads them with `run-id: ${{ needs.prepare.outputs.rc-run ||
   github.run_id }}` (line 193); `play.yml` gets the same `run-id: ${{ needs.prepare.outputs.rc-run }}` (line 236).
   Only when the artifact is gone does it build again (`build` job, lines 147-158). It tags `vX.Y.Z` on the merge
   commit, publishes it as latest with notes since the previous stable (lines 209-220), uploads to the Play production
   track when enabled, and opens the PR `chore: start X.Y+1.0 after releasing vX.Y.Z` on branch
   `feature/start-X.Y+1.0` (lines 241-289). That PR must be merged before the next merge into `develop`, or
   `rc-queue.yml` refuses the RC because `version.txt` names a released version.

Measured on GitHub-hosted runners (runs of November 2026, `gh run list`): Selene RC runs take 3.6-5.3 min (11 runs);
promote takes 1.0-1.1 min when it reuses the RC's stable artifact and took 4.6-5.3 min when it built (4 runs before
Helios-Server#136 introduced the reuse).

### What the multiplatform client changes

ADR 0001 makes this repository the client monorepo (`core/`, `platform/`, `apps/android`, `apps/desktop`, later more).
All clients share one version. The train must then decide, for every RC, which platforms to build, and must keep the
Android invariants that users and Google Play depend on:

- **versionCode must only grow.** Google Play rejects a `versionCode` it already received, and Android refuses to
  install a lower code over a higher one. The formula depends on `git rev-list --count`, which is why the monorepo is
  this repository and not a new one (ADR 0001).
- **Signature must never change** (`SELENE_KEYSTORE_*`, `.github/RELEASING.md` section "Signing").
- **Asset names are a public interface.** Users and third-party updaters download `Selene-<version>-nonRoot-<abi>.apk`
  from the releases page (the app links to it from `app/src/main/res/xml/preferences.xml`, line 1091).

### A latent fault in the current fallback build

When `promote.yml` is started by a merge into `master`, `sha` is the merge commit on `master` (line 92), and the
fallback `build` job builds `ref: needs.prepare.outputs.sha` (line 155). `.github/RELEASING.md` (lines 54-56) says the
fallback builds the RC's commit. The two are not equivalent for `versionCode`: each merge into `master` adds a merge
commit that never reaches `develop` (there are no master -> develop syncs). Measured on 2026-12-06: `v1.19.0` (merge
commit on `master`) has 3917 commits, its RC `v1.19.0-rc.2` has 3914, `origin/develop` has 3916, and
`git rev-list --count origin/develop..origin/master` is 3. A stable built from the merge commit gets code 39171,
while the RC series that follows starts from a lower commit count than `master` and the gap grows by one commit per
release. Today the path is dormant because the artifact is almost always reused; once stable always rebuilds (this
ADR), it would become the normal path.

## Decision

### Versions and tags

1. There must be exactly one version for all clients: `version.txt` at the repository root, `vX.Y.Z-rc.N` for RCs and
   `vX.Y.Z` for stable. Tags must not carry a platform name; there are no per-platform tags or version files.
2. The stable release keeps coming only from the merge of the PR `develop` -> `master` (`stable-queue.yml` ->
   `promote.yml`). The `version.txt` bump PR after each stable keeps its content and timing, but once the GitHub App of
   ADR 0001 (decision 4) exists it must be opened with the App's installation token instead of `github.token`
   (`promote.yml` line 254): a PR opened with `github.token` gets its `pull_request` runs only in an
   "approval-required" state, so the required check of ADR 0009 would wait for a manual approval on every release.
   ADR 0009 (decision 8) makes the check required only after this change.
3. Android `versionCode` must stay `git rev-list --count <built commit>` × 10, +1 for stable, computed on a full-history
   checkout. The Gradle restructure (ADR 0001) must preserve history (`git mv`, no squash-import from another
   repository) so the count keeps growing.

### Which platforms an RC builds

4. `rc-queue.yml` must compute the set of platforms to build from
   `git diff --name-only <base>..<sha>`, where `<base>` is the commit of the newest published tag (RC or stable)
   that is an ancestor of `<sha>`, or the latest stable tag's commit when no such RC exists. Cancelled or failed RCs
   publish no tag, so their changes are included in the next RC's diff.
5. Paths that trigger **every** platform: `core/**`, `third_party/**`, `cmake/**`, the root `CMakeLists.txt`,
   `CMakePresets.json`, the dependency manifest (`vcpkg.json`, `vcpkg-configuration.json`, ADR 0006), any shared code
   under `platform/` that is not owned by one platform (e.g. `platform/common/**`), `toolchains.json` (ADR 0005), and
   every build workflow (`.github/workflows/build*.yml` and any workflow called by them). This list lives in one
   file shared with `pr.yml` (ADR 0009 decision 3).
6. Paths that trigger **one** platform:
   - android: `apps/android/**` (after the restructure this includes the Gradle root: wrapper, settings, `app/`,
     `pyrowave-android/`, ADR 0001 decision 6) and `platform/android/**`; before the restructure, the current root
     Gradle files, `app/**` and `pyrowave-android/**`;
   - desktop (Windows, Linux; macOS when it exists): `apps/desktop/**` and `platform/<os>/**` for that OS.
7. Paths that trigger nothing, as today: `**.md`, `docs/**`, `.github/**` other than the build workflows, and
   `version.txt`. A change that matches no rule above must be treated as "every platform" (fail safe), and the queue
   run must print the selected platforms and the reason (the matching paths) in the step summary.
8. `workflow_dispatch` of `rc-queue.yml` must accept a `platforms` input (default: empty) that may only **add**
   platforms to the set computed by rule 4, never remove one. Otherwise a `core/` change released with a narrowed set
   would become the diff base of the next RC (rule 4), and a platform would reach a stable without ever being built
   as an RC for that change.
9. An RC must be atomic: the pre-release is created only when every selected platform built; a failure in one platform
   publishes nothing. The release notes must list which platforms the RC contains.

### Stable

10. A stable release must build **every** platform, always, from the **promoted commit**, defined as the commit of the
    RC being promoted (`rc-sha` in `promote.yml`), with the stable version `X.Y.Z` (owner decision 2026-12-06: the
    stable is built from the RC commit, never from the `master` merge commit, so the Android `versionCode` never
    decreases). It must not reuse RC artifacts:
    the `build-stable` job of `rc.yml`, the `selene-android-stable*` artifacts, the "Find the stable build of the RC"
    step and the `run-id: rc-run` lines of `promote.yml` (lines 55, 121-145, 193, 236) are removed.
11. Building from `rc-sha` and not from the `master` merge commit is required for rule 3 (see "A latent fault"); the
    existing check that `master` builds the same as the RC (lines 89-98) guarantees the sources are equivalent. That
    check must exclude exactly what rule 7 excludes and re-include exactly the build workflows of rule 5 (today it
    re-includes only `build.yml`, line 94); after `build.yml` is split per platform, a build-workflow change that
    reached `master` without an RC would otherwise go unnoticed. The tag `vX.Y.Z` stays on the `master` merge commit.
12. A platform whose stable build fails must block the whole stable release (no partial stable). To keep a runner
    image update from breaking or silently changing a stable, every build uses the pinned runner labels and the
    compiler versions of `toolchains.json` at the promoted commit (ADR 0005 decision 7), and each build job first
    asserts the installed compiler versions against `toolchains.json`. `promote.yml` runs all builds before it creates
    the tag or the release; a failure stops it before tagging, and the job summary names the failed platform.
    (owner decision 2026-12-06) A failure of any develop-only check of ADR 0009 decision 9 (`develop-ci.yml`: GCC,
    macOS, full-tree clang-tidy, etc.) on the RC's commit also **blocks** promotion. `promote.yml` checks it before it
    builds: the `develop-ci.yml` run for that exact commit (`rc-sha`) must exist and be green; a missing, running,
    failed or cancelled run stops the promotion with a message naming the run.

### Assets and artifacts

13. Release asset names must follow `Selene-<version>-<platform>-<arch>[-<variant>].<ext>`, e.g.
    `Selene-1.21.0-windows-x64-installer.exe` and `Selene-1.21.0-windows-x64-portable.zip` (the same pattern as the
    Helios assets). The packaging of each platform is decided in ADR 0010.
14. **Exception, to keep existing download links and updaters working:** Android APKs keep their current names
    `Selene-<version>-nonRoot-<abi>.apk`, and the Play bundle keeps `Selene-<version>-play.aab`. After the separate PR
    that drops the 32-bit ABIs (ADR 0004), only the `arm64-v8a` and `x86_64` APKs are published; the names of those two
    do not change.
15. Workflow artifacts are named `selene-<platform>` (Android keeps `selene-android` and `selene-android-play`).

### Google Play

16. `play.yml` stays Android-only and unchanged in purpose: it is called only when the run built Android (every
    stable; an RC only when Android is in the selected set), and it downloads the bundle from the same run (no
    cross-run `run-id`). An RC without Android must not touch any Play track.

### Migration order

17. This ADR must be approved before the Gradle project moves (ADR 0001).
18. The restructure is one PR with **no behaviour change**: same application id, signature, flavors, versionName
    and versionCode formula, same asset names; workflows change only the paths they need. It **moves files only**
    (the Gradle root to `apps/android`, ADR 0001 decision 6) and keeps ndk-build and the `:pyrowave` module as they
    are. Replacing ndk-build with CMake and dissolving `:pyrowave` is a separate, later PR, validated by a `.so`
    symbol and `DT_NEEDED` diff and an RC upgrade install (ADR 0004 decision 7). It is validated by merging it,
    letting its RC publish, and installing that RC **as an upgrade** over the previous release on a real device (no
    uninstall, pairing kept), plus comparing `aapt dump badging` (package, versionName, versionCode) and the list of
    native libraries with the previous RC.
19. Only after that, separate PRs change the train: first the stable full rebuild from `rc-sha` (rules 10-12), then the
    per-platform selection (rules 4-9) when a second platform exists. `.github/RELEASING.md` is updated in the same PRs.
    These files are owner-only areas; this ADR describes the target, it changes no workflow.

### Unsigned desktop builds and platform tiers

20. **Unsigned desktop builds ship** (owner decision 2026-12-06). Until Windows code signing exists (ADR 0010), RC and
    stable releases publish the desktop assets unsigned. A missing signature must not fail or block a stable. Every
    release carries a `SHA256SUMS.txt` listing every asset, the README says that desktop builds are unsigned and how
    to verify the sums, and the release notes repeat it. Android stays signed: an unsigned APK or AAB still fails
    the release (today's check for APKs, `promote.yml` line 206; extended to the Play bundle).
21. **Platform tiers in the release notes** (owner decision 2026-12-06, tiers in ADR 0013): the notes of every RC and
    stable state per platform whether it was accepted on hardware. Linux is published now, labelled
    "not tested on hardware", until the owner's dual-boot laptop becomes its acceptance machine.

## Alternatives considered

- **Every RC builds every platform.** Simple, but a Java-only Android fix would pay for the Windows and Linux builds
  (and macOS later) on every merge; rejected for run time (the same reason PR CI was turned off in
  Helios-Server#136).
- **Keep reusing the RC's stable artifact for stable.** Promote takes 1.0-1.1 min instead of a full build, but with
  path-filtered RCs the latest RC may not contain every platform, so some platforms would have no artifact to reuse
  and the release would mix builds from different runs. Rejected by the owner's decision: stable always rebuilds all.
- **Build stable from the `master` merge commit.** It is the tagged commit, but its commit count is higher than the
  RC's and than the next RCs' (3917 vs 3914 and 3916 measured), which breaks the "versionCode only grows" invariant
  across the RC -> stable -> next RC sequence. Rejected.
- **One version per platform** (`android-v1.20.0`, `desktop-v0.1.0`). Lets platforms release independently, but needs
  several version files, several queues and a compatibility matrix with Helios; rejected by the owner (one version).
- **A new repository for the multiplatform client.** Resets `git rev-list --count`, so Android codes would drop and
  Google Play would reject them; rejected in ADR 0001.
- **Rename the APKs to `Selene-<version>-android-<abi>.apk` for consistency.** Breaks existing links and updaters for
  no user benefit; rejected (rule 14).

## Consequences

- Positive: one version and one changelog for every client; RCs stay as short as the platforms touched; stable
  binaries are always built from one run with the release version baked in; the latent versionCode fault is removed.
- Negative: promote no longer takes about 1 min; it takes as long as the slowest platform build (Android measured at
  3.2-4.2 min per build job; desktop not measured yet). Stable runs consume one build per platform.
- Negative: an RC tag may contain only some platforms; testers of one platform must pick the newest RC that lists it.
  The release notes rule (9) mitigates this.
- RC runs save the parallel `build-stable` job (one build per RC fewer than today).
- Negative: because stable rebuilds every platform, a platform that did not change since its last RC ships a binary
  that no RC contained and that is not re-accepted on hardware (ADR 0013); pinned toolchains (rule 12) keep it built
  by the same compilers as its last RC.
- Negative: until signing exists, Windows users get unsigned installers (SmartScreen warnings, ADR 0010); the
  checksums and README note of rule 20 are the only integrity proof.
- Negative: a runner image update that changes a pinned compiler fails every build until a toolchain PR updates
  `toolchains.json` (ADR 0005 decision 7); this is wanted (no silent compiler change), and it can delay a stable.
- Follow-up work (owner-only files): rewrite `rc-queue.yml` (platform selection), `rc.yml` (platform matrix, no
  `build-stable`), `promote.yml` (always build, from `rc-sha`), split `build.yml` into per-platform reusable workflows,
  fix the stale `pr.yml` comment in `build.yml`, and update `.github/RELEASING.md`.

## Verification

- `rc-queue.yml` step summary lists the selected platforms and the matching paths; a review of the first RCs after the
  change confirms Java-only merges build only Android and `core/` merges build all.
- `promote.yml` must check, before tagging, that every platform produced its assets with the stable version, that no
  file carries `-rc`, that no Android APK or AAB carries `-unsigned` (extending the current "Check the files" step,
  lines 197-206), and that `SHA256SUMS.txt` lists every asset. Unsigned desktop assets pass the check (rule 20) until
  ADR 0010's signing exists; from then on an unsigned desktop asset fails it too.
- Every build job's log shows the compiler versions it asserted against `toolchains.json` (rule 12).
- The release notes of every RC and stable carry the per-platform tier line of rule 21.
- For every stable, the Android versionCode must equal `count(rc-sha) × 10 + 1` and be greater than the promoted RC's
  code (as checked by hand in Helios-Server#136: 38921 vs 38920); the next RC's code must be greater again.
- The restructure PR is accepted only after the upgrade install described in rule 18.

## Open questions

- The root `appveyor.yml` (Gradle `build connectedCheck`) is a leftover of the upstream lineage; it is not known
  whether an AppVeyor hook is still active. It should be removed or confirmed in a separate issue.
