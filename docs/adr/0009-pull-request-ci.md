# ADR 0009: Pull-request CI and its run-time budget

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0001, ADR 0002, ADR 0003, ADR 0004, ADR 0005, ADR 0006, ADR 0007, ADR 0008, ADR 0013

## Context

### Today: no CI on pull requests

Pull requests are not built (`.github/RELEASING.md`, section "Pull requests"); the only builds are the RC and stable
runs of ADR 0002. PR CI was removed in Helios-Server#136 (`pr.yml` deleted in Helios and Selene) because of **run
time**, not cost: both repositories are public, and standard GitHub-hosted runners are free and unlimited for public
repositories (GitHub docs, "GitHub-hosted runners": Linux and Windows x64 with 4 CPU / 16 GB, Linux arm64
`ubuntu-24.04-arm` with 4 CPU / 16 GB, macOS arm64 with 3 CPU / 7 GB). The ruleset `master-develop` has no required
status checks today (rules: deletion, non_fast_forward, pull_request).

### Measured run times (GitHub-hosted runners, November 2026)

Source: `gh run list` / `gh run view --json jobs` on both repositories. Whole-run wall times:

| Workflow | Runs | Wall time |
|---|---|---|
| Selene PR build (Android, removed) | 7 | 3.0-4.1 min |
| Helios PR build (Windows, removed) | 15 | 7.5-11.7 min |
| Selene RC (two Android builds in parallel) | 11 | 3.6-5.3 min |
| Helios RC (two Windows builds in parallel) | 20 | 7.0-11.7 min (one outlier 16.6) |

Step times inside the build jobs:

| Step | Runner | Measured |
|---|---|---|
| Selene checkout with submodules + nested submodules (`moonlight-common-c`, partial Granite) | ubuntu | 21-26 s |
| Selene "Install the Android NDK and platform" (`sdkmanager`) | ubuntu | 21-34 s |
| Selene Gradle `Build` (Java + R8 + ndk-build + PyroWave CMake, release) | ubuntu | 120-167 s |
| Selene whole build job | ubuntu | 191-252 s |
| Helios submodule fetch (depth 1, only the Windows ones) | windows | 66-82 s |
| Helios "Set up MSYS2" | windows | 75-124 s |
| Helios `ninja` build (GCC, ~53k lines in `src/` + submodules + web UI) | windows | 248-359 s |
| Helios whole build job (no tests run in CI) | windows | 446-693 s |

Helios-Server#136 also records that ccache was not adopted because the version is a global `-D`, so every RC would
invalidate the whole cache.


### What the owner decided

PR CI returns, filtered by path: core build + tests on Linux (sanitizers) and Windows, plus an arm64 NDK build of the
core without Gradle. macOS and full builds run only on `develop`. The quality gates (ADR 0007, ADR 0008) are coverage
>= 90% line and branch on changed code, mutation score >= 80% (Mull on the diff), clang-tidy with warnings as errors,
ASan/UBSan, and fuzzing of the RTSP parser and the depacketizer. On 2026-12-06 the owner added two final decisions:

- **Java gates run in PR CI.** When a PR changes Android Java, a job runs the unit tests, JaCoCo and PIT on the diff
  (about 3-4 min of Gradle, by analogy with the measured Selene PR build). The legacy ratchet counts uncovered lines
  and branches (they must not grow), not a total percentage, so moving tested classes to the core does not fail it.
  This replaces the earlier "Android Java PRs run nothing new".
- **TSan runs in PR CI** as a Linux job, in parallel with the others, whenever the core changes.

This ADR fixes how those run on PRs, which code each gate covers, and how long they may take.

### Facts checked for this ADR (2026-12-06)

- GitHub docs "GITHUB_TOKEN": events created with `GITHUB_TOKEN` start no new workflow run, except
  `workflow_dispatch` and `repository_dispatch`; a pull request opened or updated with it gets its `pull_request`
  runs in an **approval-required** state. A GitHub App installation token avoids that. Today `promote.yml` opens the
  `chore: start X.Y.0` PR with `github.token` (line 254).
- Mull docs "How Mull works": all mutants are compiled into one binary, which is "run multiple times, one run per
  mutation", in child processes. Mutation time is therefore (number of mutants) x (run time of the whole test binary).
- Versioned runner labels (`ubuntu-26.04`, `windows-2025-vs2026`, ...) exist next to `*-latest` (ADR 0005).

## Decision

### Triggers and path filters

1. One workflow `pr.yml` must run on **every** `pull_request` to `develop` **and** to `master` (no workflow-level
   `paths` filter; GitHub leaves the checks of a workflow skipped by path filtering in "Pending", which would block a
   required check). On a PR to `master`, `changes` selects no job and `pr-ok` passes only if the head branch is
   `develop`: that content was gated when it entered `develop`, and `promote.yml` checks that `master` builds the same
   as the RC (ADR 0002 rule 11). A PR to `master` from any other branch fails `pr-ok`.
2. Its first job `changes` (a path filter action or `git diff --name-only` against the PR base) sets outputs:
   - `core`: `core/**`, `platform/common/**`, `tests/**` (C/C++), `third_party/**` (submodule pointers), `cmake/**`,
     root `CMakeLists.txt`, `CMakePresets.json`, `vcpkg.json`, `vcpkg-configuration.json`, `toolchains.json`,
     `.clang-tidy`, `.clang-format`, `pr.yml` and any workflow it calls;
   - `linux`: `core` plus `platform/linux/**`; `windows`: `core` plus `platform/windows/**`;
   - `android-native`: `core` plus `platform/android/**` native code and `cmake/android.cmake` (ADR 0004 decision 5);
   - `desktop`: `apps/desktop/**` (C++, QML, resources), `platform/windows/**`, `platform/linux/**` and the public C
     facade headers of the core (ADR 0003);
   - `android-java`: Java/Kotlin sources and unit tests of the Android app and its Gradle files (`apps/android/**`
     after the restructure; `app/**`, `pyrowave-android/**` and the root Gradle files before it);
   - `protocol`: the `moonlight-common-c` submodule pointer and `tests/fuzz/**`;
   - `deps`: `vcpkg.json`, `vcpkg-configuration.json`, `toolchains.json` (longer timeouts, decision 4).
   A PR that changes only `**.md`, `docs/**`, Android resources or `.github/**` (other than the workflows above) runs
   no job except `changes` and `pr-ok`.
3. Path lists live in one file (e.g. `.github/paths.yml`) shared with `rc-queue.yml` (ADR 0002) so the two cannot drift.

### Jobs (run in parallel after `changes`)

Runner labels are pinned (ADR 0005 decision 7); every build job first asserts its compiler versions against
`toolchains.json`.

| Job | Runner | When | Builds (preset: targets) | Runs and gates |
|---|---|---|---|---|
| `linux-asan` | `ubuntu-26.04` | `linux` | `linux-clang-asan`: core, C facade, `platform/common`, `platform/linux`, every unit-test binary, fuzz harnesses (compile only) | all unit-test binaries under ASan+UBSan; `-Werror` |
| `linux-tsan` | `ubuntu-26.04` | `core` | `linux-clang-tsan`: the same libraries, the test binaries labelled `threads` in CTest | those binaries under TSan (owner decision 2) |
| `windows-clang-cl` | `windows-2025-vs2026` | `windows` | `windows-clang-cl-debug`: core, C facade, `platform/common`, `platform/windows`, every unit-test binary, with source-based coverage instrumentation | all unit-test binaries; `/WX`; changed-line coverage gate for `platform/windows/**`; clang-tidy on changed Windows-only TUs |
| `android-arm64` | `ubuntu-26.04` | `android-native` | `android-arm64` (NDK, no Gradle): core, C facade, `platform/android` native code; after the build-system PR of ADR 0004 also `libselene.so` | build only (no runner can execute it); `-Werror` |
| `desktop` | matrix `windows-2025-vs2026`, `ubuntu-26.04` | `desktop` | release preset of the OS: `apps/desktop` with Qt (ADR 0006 decision 4) and everything it links | `-Werror`/`/WX`; the QML smoke tests of ADR 0008 |
| `clang-tidy` | `ubuntu-26.04` | `linux` | configure only (`linux-clang-asan` compile database) | changed TUs compiled on Linux, warnings as errors |
| `coverage` | `ubuntu-26.04` | `linux` | `linux-clang-coverage`: the same targets as `linux-asan` | changed-line and branch gate (decision 3a) |
| `mutation` | `ubuntu-26.04` | `linux` | `linux-clang-mull`: the unit-test binaries of the modules whose sources changed (decision 3b) | Mull on the PR diff (`gitDiffRef` = PR base, `mull.yml`), score gate |
| `fuzz-smoke` | `ubuntu-26.04` | `protocol` | `tests/fuzz/` harnesses built from the `moonlight-common-c` sources with libFuzzer + ASan/UBSan (the submodule already has an `LC_FUZZING` guard, `RtpVideoQueue.c` line 4) | each target for a fixed time, corpus cached (ADR 0007) |
| `android-java` | `ubuntu-26.04` | `android-java` | Gradle `testNonRoot_gameDebugUnitTest` with JaCoCo, then PIT with target classes = the changed classes | decision 3c |
| `pr-ok` | `ubuntu-26.04` | always | none | aggregator, decision 8 |

3a. **What the C/C++ gates cover.** The changed-line coverage gate (>= 90% lines and branches, computed by
    `tools/coverage/diff_coverage.py`, ADR 0008) applies to every changed line in a C/C++ file that a PR job compiles
    into a unit-test binary it runs: the Linux set (`core/`, `platform/common/`, `platform/linux/`) in `coverage`, and
    `platform/windows/` in `windows-clang-cl`. Mutation (>= 80%) applies to the Linux set only, because Mull has no
    Windows support (ADR 0005). A changed C/C++ file that no PR job compiles into a unit-test binary fails `pr-ok` as
    "untested", unless it is on the reviewed exemption list of ADR 0008 (generated code, QML-only glue, an app's `main`,
    and `platform/android` native code that only compiles for Android and that no PR runner can execute). Every changed
    C/C++ file is at least compiled by some PR job with warnings as errors: `platform/**` by the job of its OS,
    `apps/desktop` by `desktop`.
3b. **Test binaries sized for Mull.** Mull runs the whole test binary once per mutant (Facts). Unit tests are
    therefore built as one small binary per core module (ADR 0008 defines the layout); `mutation` runs Mull only
    against the binaries of modules whose sources changed; integration tests and the fake-host conformance tests live
    in separate binaries that are never Mull targets. A unit-test binary whose baseline run on the runner exceeds 2 s
    fails `mutation` with a message to split it (2 s is a proposal, tuned after the first measurements).
3c. **Java gates** (owner decision 1). New or changed Java/Kotlin lines must reach >= 90% line and branch coverage
    (JaCoCo, measured by `tools/coverage/diff_coverage.py`, ADR 0008) and the changed classes a PIT mutation score >=
    80%. The legacy ratchet (as written in ADR 0008) compares the total number of uncovered lines and of uncovered
    branches of the `nonRoot_game` unit-test report with the latest `develop` run (stored by `develop-ci.yml`); either
    number growing fails the job. Deleting or moving covered code does not fail it.

### Limits

4. Every job must set `timeout-minutes`: 20, 30 for `mutation`; 45 for build jobs when `deps` is set, because a
   manifest or toolchain change can build ports cold (decision 6). PRs with `deps` set are outside the budget of
   decision 10.
5. `concurrency: { group: pr-${{ github.event.pull_request.number }}, cancel-in-progress: true }`: a new push to the
   PR cancels the run still going.

### Caching

6. **vcpkg binary cache** (ADR 0006 decision 5) is mandatory on every job that builds, with the key defined there
   verbatim: `vcpkg-<os>-<triplet>-<compiler pin hash>-<manifest hash>`, `restore-keys` without the manifest hash.
   A cache miss must still work, only slower. (vcpkg's former `x-gha` provider is not used; its status is
   unverified.) The Qt installation of `desktop` is cached by OS and pinned Qt version.
7. **Compiler cache**: ccache on Linux and NDK jobs, sccache on `windows-clang-cl` (clang-cl support in sccache:
   unverified, verify in the first rollout), stored with `actions/cache` keyed by job + preset + compiler version, with
   `restore-keys` falling back to the latest `develop` cache. Caches are written only by runs on `develop`; PR runs
   only read them (PR caches are scoped to the PR and would evict the useful ones). The version string must **not** be
   a global compile definition: it lives in one generated translation unit, so an RC or a `version.txt` change does
   not invalidate the cache (the lesson of Helios-Server#136). `mutation`, `coverage` and sanitizer builds use
   separate cache keys.

### Required checks

8. Only `pr-ok` is ever a required status check (added by the owner to the `master-develop` ruleset, a settings
   change). It `needs` every other job, runs with `if: always()`, and fails unless every needed job's result is
   `success` or `skipped` (and decision 1 holds for PRs to `master`). It is made required **only after** both:
   (1) `pr.yml` runs on PRs to `develop` and `master` (decision 1), so the `develop` -> `master` PR gets the check;
   and (2) `promote.yml` opens the `chore: start X.Y.0` PR with the GitHub App token of ADR 0001 decision 4, so its
   run starts without a manual approval (Facts; ADR 0002 rule 2). Until the App exists, `pr-ok` runs but is not
   required; reviewers read it.

### Develop only (after merge, not gating the PR)

9. A separate `develop-ci.yml` on push to `develop` runs: the GCC build + tests (second compiler, ADR 0005), the macOS
   build + tests of the core (CI only, not shipped), full-tree clang-tidy, the full builds of every app (Android is
   already built by the RC, ADR 0002), longer fuzzing, and the Java unit-test report whose uncovered-line and
   uncovered-branch counts are the ratchet base of decision 3c. It writes the caches of decisions 6-7. It does not
   block the RC; a failure must open or update an issue. It does block promotion (owner decision 2026-12-06): a
   failed `develop-ci.yml` run on the RC's commit stops `promote.yml`, which requires the run for that exact commit
   (`rc-sha`) to be green (ADR 0002 rule 12). Unsigned desktop artifacts fail no check here or on PRs; a
   missing signature never blocks a stable (owner decision 3, ADR 0002 rule 20).

### Run-time budget

10. With warm caches, the PR CI wall time (from `changes` start to `pr-ok` end) must have p90 <= 8 min, for PRs
    without `deps` (owner decision 2026-12-06: approved). The estimate below is the basis; the numbers are confirmed by
    measurement (Verification).

### Estimate

How it was derived:
- **Measured** numbers come from the runs above.
- **Compile rate** comes from Helios: its `ninja` step builds about 53k lines of `src/` plus `moonlight-common-c`
  (about 16k lines in `src/`) and PyroWave (about 14k lines at the top level of `third_party/pyrowave`) on 4 CPUs in
  248-359 s, i.e. about 3-4 s per 1000 lines with GCC and Boost-heavy code. This is applied to the core.
- **Core size is a projection**: the first core (moonlight-common-c + PyroWave + about 10-15k new lines for pairing,
  HTTP, sessions and the logic listed in the owner's decisions) is about 40-45k lines. Every number that depends on it
  is marked P (projection).
- **Not measured**: toolchain install time for a pinned LLVM, vcpkg restore time, cold vcpkg builds (OpenSSL, curl,
  FFmpeg), Qt restore, clang-tidy per-TU time, the run time of a per-module unit-test binary (which sets Mull's
  per-mutant time), JaCoCo and PIT time. They are given as ranges marked U (unverified) and must be measured in the
  rollout.

Per job, wall time (vcpkg cache warm in both columns; the cold vcpkg build is not estimated, see above):

| Job | Warm compiler cache | No compiler cache | Basis |
|---|---|---|---|
| `changes` | 0.2 min | 0.2 min | measured analogue: plan jobs 7-17 s |
| `linux-asan` | 2.5-4 min | 5-7 min | checkout 25 s (measured) + LLVM 30-60 s (U) + vcpkg restore 20-40 s (U) + build 30-60 s warm / 180-270 s cold (P, compile rate × 1.5 for sanitizers, U) + tests 30-60 s (P) |
| `linux-tsan` | 2.5-4 min | 5-7 min | as `linux-asan` (P); TSan slows tests more than ASan (U), but it runs only the `threads` binaries |
| `windows-clang-cl` | 3-5.5 min | 6-8.5 min | checkout 30-80 s (measured Helios submodules 66-82 s is the upper bound) + LLVM install 30-60 s (U) + vcpkg restore 30-60 s (U) + build 30-60 s warm / 120-180 s cold (P) + tests and coverage report 30-45 s (P) |
| `android-arm64` | 1.5-2.5 min | 3-4 min | checkout 25 s + NDK 21-34 s (measured) + one-ABI core build 15-40 s warm / 60-120 s cold (P, below the 120-167 s measured for the whole multi-ABI Gradle build) |
| `desktop` (each OS) | 3-6 min | 5-9 min | checkout + Qt restore 30-90 s (U) + vcpkg restore (U) + app and core build (P); only on `desktop` PRs |
| `clang-tidy` | 2-4.5 min | 2-4.5 min | setup 1-1.5 min (U) + about 10 changed TUs × 5-20 s (U); configure only, no compiler cache involved |
| `coverage` | 2-3 min | 4-6 min | same as `linux-asan` without sanitizer overhead (P) + report and gate 10-20 s (U) |
| `mutation` | 3-6 min | 5-9 min | instrumented build (P) + 50-150 mutants on a typical diff × a baseline run of at most 2 s (decision 3b) / 4 workers (U, P) |
| `fuzz-smoke` | 3-4 min | 4-6 min | build (P) + 2 targets × 60 s fixed; only on `protocol` PRs |
| `android-java` | 3-6 min | 3-6 min | measured analogue: the removed Selene PR build took 3.0-4.1 min with a full release build; unit tests, JaCoCo and PIT on a few classes are not measured (U); Gradle caches as today |
| `pr-ok` | 0.1 min | 0.1 min | no checkout |

Whole PR (jobs in parallel, so wall time is the slowest job plus `changes`):

| PR kind | Warm caches | No compiler cache | Runner-minutes (warm) |
|---|---|---|---|
| Docs, resources or `.github` only | 0.3 min | 0.3 min | 0.3 |
| Android Java | about 3.5-6.5 min (U) | about 3.5-6.5 min (U) | about 3.5-6.5 |
| Core change | **about 3.5-6.5 min** | **about 6.5-9.5 min** | about 17-31 |
| Core change touching the protocol | about 3.5-6.5 min | about 6.5-9.5 min | about 20-35 |
| Desktop app change (adds `desktop` × 2) | about 3.5-6.5 min | about 6.5-9.5 min | about 6-12 more |
| For comparison, measured: Helios PR build (turned off) | 7.5-11.7 min | | |
| For comparison, measured: Selene PR build (turned off) | 3.0-4.1 min | | |

`mutation`, `windows-clang-cl` and `desktop` are expected to set the wall time. Mutation time grows with the size of
the diff and of the changed modules' test binaries; large PRs must be split rather than sampled (the 80% gate is
computed on every mutant of the diff).

## Alternatives considered

- **No PR CI (status quo).** Keeps merges fast but leaves every gate of ADR 0007/0008 to local discipline; rejected by
  the owner's decision.
- **Run everything on every PR** (including macOS, GCC, full app builds). macOS runners have 3 CPUs and full Qt and
  Gradle builds would push the wall time past the 7.5-11.7 min that made Helios turn PR CI off; rejected.
- **Workflow-level `paths` filters.** Simplest YAML, but skipped workflows leave required checks pending; rejected in
  favour of the `changes` job + `pr-ok` aggregator.
- **One sequential Linux job** (sanitizers, coverage, mutation in one runner). Fewer runner-minutes, but the wall time
  becomes the sum of the builds (about 10-15 min, P); rejected because run time is the constraint, not cost.
- **Mull on the whole code base on every PR.** Its time grows with the whole code base, not the change; rejected,
  full runs can be scheduled on `develop` later.
- **One large gtest binary.** Simplest CMake, but Mull runs it once per mutant, so every mutant would pay for every
  test; rejected (decision 3b).
- **Java gates enforced locally only**, with the author pasting JaCoCo and PIT numbers. Rejected by the owner
  (decision 1 of 2026-12-06).
- **TSan only on `develop`.** Cheaper, but data races would reach `develop` and the RC; rejected by the owner.
- **Desktop app compiled only on `develop`.** A desktop-only PR could merge without the Qt app ever compiling;
  rejected (decision 3a requires every changed file to compile in some PR job).
- **`*-latest` runner labels.** No maintenance, but an image update can change compilers between an RC and its
  stable; rejected (ADR 0005 decision 7).
- **The `x-gha` vcpkg binary provider.** Status unverified and tied to the Actions cache API; the `files` provider with
  `actions/cache` is explicit and portable.
- **Making `pr-ok` required at once.** The `develop` -> `master` PR and the bump PR would never get the check (or wait
  for manual approval) and block every stable; rejected (decision 8 ordering).

## Consequences

- Positive: every core change is built on two OSes and arm64, sanitized (ASan/UBSan and TSan), linted, covered and
  mutation-tested before it reaches `develop`; every changed native file is compiled by some PR job; Android Java
  gets its gates on the PR; docs PRs stay instant.
- Negative: core PRs wait about 3.5-6.5 min (warm) and about 6.5-9.5 min when caches are cold; Java PRs about
  3.5-6.5 min (U); large diffs make `mutation` slower. Each core PR uses about 17-35 runner-minutes (free for this
  public repository).
- Negative: tests must be organised as small per-module binaries, and an over-slow unit-test binary blocks a PR until
  it is split.
- Negative: pinned runner labels need a toolchain PR whenever an image changes a pinned version.
- Follow-up: the GitHub App (ADR 0001) and the bump-PR token change in `promote.yml` before `pr-ok` becomes required;
  the version must move to a generated translation unit before ccache/sccache is enabled; ADR 0007 defines the fuzz
  targets and ADR 0008 the coverage tooling, the exemption list and the test-binary layout; ADR 0002 shares the path
  lists.
- `pr.yml` and `develop-ci.yml` are new workflows; the release workflows of ADR 0002 are not changed by this ADR.

## Verification

- For the first 20 core PRs, record per job and per step the wall time (`gh run view --json jobs`) and the cache hit
  rates; publish p50/p90 in the issue. Replace every U and P number of this ADR with the measurement.
- If p90 exceeds 8 min with warm caches, the job that sets it is split or moved (for example to `develop-ci.yml`),
  in a reviewed PR, before more gates are added.
- A test PR that changes only a file under `platform/windows/` runs `windows-clang-cl` and `desktop`; one that changes
  only Java runs `android-java`; one under `docs/` runs only `changes` and `pr-ok`; a PR to `master` from a branch
  other than `develop` fails `pr-ok`.
- `pr-ok` is added to the ruleset only after a `chore: start X.Y.0` PR opened by the App showed a completed `pr-ok`
  without manual approval.
- Review checklist: a new job is added to `pr-ok`'s `needs`; no job writes caches from a PR; no workflow-level
  `paths` in `pr.yml`; no `*-latest` runner label.

## Open questions

- Source-based coverage with `clang-cl` on Windows (`-fprofile-instr-generate -fcoverage-mapping` and `llvm-cov`) was
  not verified; if it does not work, `platform/windows` coverage needs another tool or the gate falls back to the
  exemption list of ADR 0008 for that directory, which the owner would have to approve.
- PIT restricted to changed classes on an AGP + Robolectric project is not verified (ADR 0008).
