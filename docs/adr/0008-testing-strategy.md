# ADR 0008: Testing strategy

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0003, ADR 0005, ADR 0007, ADR 0009, ADR 0012, ADR 0013, ADR 0014

## Context

Current state (read from the repository):

- Android Java tests live in `app/src/test/java/com/limelight/` (22 files), run with JUnit 4.13.2, Robolectric 4.16
  and Mockito 5.19.0 (`app/build.gradle`, lines about 194-197), via `testNonRoot_gameDebugUnitTest`.
  They cover: `binding/video/PresentRegularityTest`, `PyroWaveBudgetControllerTest`; `nvstream/http/HostBusyTest`;
  `preferences/AutoSetupTest`, `DecodeBenchmarkTest`, `EvenFrameRateTest`, `PyroWaveBitrateTest`;
  `profiles/*` (manager, navigation, overlay, activity UI); `ui/StreamViewCommitTextTest`; startup and layout smoke
  tests (`StartupTest`, `StartupCrashTest`, `SimpleStartupTest`, `LayoutInflationTest`); shadows in `shadows/`
  (`ShadowMoonBridge`, `ShadowGameManager`, `ShadowBackdropFrameRenderer`).
- There is no coverage or mutation tooling for Java, and no tests at all for the native code in this repository.
  moonlight-common-c has script-driven tests (`tests/{pyrowave,fec,rtsp}/build.sh`) in its own repository.
- Pull requests are not built in CI (disabled in Helios-Server#136 because of run time). `.github/CONTRIBUTING.md`
  says: do not trust AI-generated tests, test each modification manually. `../CLAUDE.md` requires real-device tests,
  alternated A/B performance measurement and verification before "done".

The target (ADR 0003) is a C++ core with a C facade used by several UIs. Streaming bugs (late frames, bad FEC, wrong
RTSP handling) are rarely caught by tests that only exercise getters. We need rules that force tests to check
behaviour, and gates that a human can verify.

## Decision

### Principle: coverage is a floor, not the goal

Coverage and mutation score are minimums that a change must reach, not evidence of quality. Tests **must** assert
observable behaviour (return values, state, bytes sent, errors). A test with no assertion, a test that only calls code
to execute lines, or a test written only to raise a number **must not** be merged; reviewers reject them, and the
mutation gate exists precisely to expose them. Manual and hardware testing remain mandatory (below).

### Unit tests

- **C++ (core, platform logic, facade):** GoogleTest/GoogleMock, run by CTest, built through CMake presets (ADR 0004).
  Every new or changed function has tests of its normal, boundary and error paths (`std::expected` errors are asserted,
  not ignored). Code is written against interfaces (network, clock, storage, surface) so tests use fakes.
- **Android Java:** JUnit 4 + Robolectric + Mockito stay as they are. New or changed Java gets JUnit tests in the
  existing layout. When logic moves from Java into the core, its behaviour is first captured as **shared fixture
  vectors**: data files under `tests/vectors/<module>/` (JSON: inputs, call sequence, expected outputs), written from
  today's JUnit assertions and from recorded calls of the Java code. Before the swap PR, the PR that adds the vectors
  must show (1) a JUnit runner reading those files (wired as a Gradle test resource directory) passing against the
  existing Java class, and (2) a GoogleTest runner reading the same files passing against the new C++ code. Both
  runners run in the same PR CI (Java gate job and core jobs of ADR 0009). The swap PR then deletes the Java class and
  its JUnit runner together; the vectors and the gtest runner stay. The swap is A/B measured (see below). Tests are
  deleted only with the code they cover.
- **QML/desktop UI:** presentation logic (state machines of pairing, host list, session; what to show and when)
  lives in the core and is tested as C++; `apps/desktop` holds only thin `QObject` adapters that expose facade state
  to QML (ADR 0012), with no decisions of their own. QML is covered by a small number of
  smoke tests (Qt Quick Test) on the stream-less screens. The exact framework is settled with the desktop vertical
  slice (ADR 0012 lists it as an open question).

### Coverage gates (PR, on new and changed code)

- **C++:** at least **90% line coverage and 90% branch coverage** on lines added or changed by the PR, measured with
  LLVM source-based coverage (`-fprofile-instr-generate -fcoverage-mapping`, `llvm-profdata`, `llvm-cov`).
- **Java:** at least **90% line and branch** on added or changed lines, measured with **JaCoCo**.
- **Tool:** one reviewed script, `tools/coverage/diff_coverage.py`, computes both gates. It reads the changed lines
  from `git diff -U0 <merge-base>` and the per-line data from `llvm-cov export -format=text` (JSON with line counts and
  branch regions) or from JaCoCo's XML report (per line: `mi`/`ci` missed/covered instructions, `mb`/`cb` missed and
  covered branches). Off-the-shelf `diff-cover` was not adopted because it gates line coverage only (from general
  knowledge, unverified); the script is small and has its own tests.
- **Denominator, defined:** the executable lines (and the branch outcomes whose source line is) added or modified in
  the diff, in files we own (not `third_party/`, not generated, not the reviewed exclusion list). Deleted lines do not
  count. Headers count like sources when they contain executable code. A template or inline function counts each
  line once, covered if any instantiation covers it; a branch outcome is covered if any instantiation takes it.
- **Small diffs:** when the denominator has fewer than 10 lines, or fewer than 10 branch outcomes, the percentage is
  not used: every line, respectively every branch outcome, must be covered or be in the exclusion list with its
  reason. (So 2 outcomes with 1 hit fails, instead of being argued about as 50%.)
- **Legacy Java (owner decision 2026-12-06):** existing, untouched code is not required to reach the targets; only
  new or changed code must meet them. The legacy ratchet counts **uncovered** Java lines and uncovered Java branches
  (JaCoCo totals `LINE missed` and `BRANCH missed`), not the coverage percentage: neither count may grow. Moving
  tested classes to the core removes covered lines and therefore cannot fail the ratchet, which a percentage would
  (the classes planned to move, e.g. `AutoSetup`, `PyroWaveBudgetController`, `PresentRegularity`, are among the
  best-tested). The baseline lives in `tools/coverage/java-baseline.json`; a PR that lowers a count must commit the
  new, lower baseline in the same PR (CI prints it), so the ratchet tightens.
- Generated code, third-party code and the thin JNI/C-facade glue that cannot run off-device may be excluded from the
  denominator only in a reviewed exclusion list in the repository, each entry with a written reason (same standard as
  the warnings policy in ADR 0007). Excluding code to reach 90% is not acceptable.

### Mutation testing (PR, on the diff)

- **C++:** **Mull** (LLVM-based), target mutation score **>= 80%** on the PR diff. Mull needs a Clang whose LLVM major
  matches the installed Mull package (`mull-<N>`, one package per LLVM major; supported versions in ADR 0005);
  this is why Clang is the primary compiler on every platform (ADR 0005). Mull has no official Windows support, so
  mutation testing runs **only on the Linux host build** of the core (`linux-clang-mull` preset, ADR 0005; owner
  decision 2026-12-06). That is valid for every platform only because the core has no platform differences
  (ADR 0003): the same sources compile and behave identically everywhere, and per-OS code lives in `platform/`.
  Incremental mode is configured in `mull.yml` with the `gitDiffRef: <branch or commit>` and
  `gitProjectRoot: <path>` keys (verified in Mull's "Incremental mutation testing" page: examples include
  `origin/develop` for a PR and `COMMIT^!` for a single commit; optional `gitDiffPaths` restricts the paths). It is a
  config key, not a command-line flag: the `-git-diff-ref` spelling in the owner's brief means this key.
  `mull-runner` also documents `--mutation-score-threshold <SCORE>` (default 100), `--reporters` (IDE, SQLite,
  GitHubAnnotations, Patches, Elements, Sarif), `--report-dir`, `--workers`, `--timeout`, `--test-program` and
  `--coverage-info`; CI sets the threshold to 80 and uses GitHubAnnotations plus Patches so survivors show on the PR.
  The compile flags Mull needs (its pass plugin via `-fpass-plugin`, debug info) are **unverified** here and live in
  the CMake mutation preset.
- **Java:** **PIT** (pitest) with the Gradle plugin, target **>= 80%** on changed classes; JaCoCo and PIT run on the
  `nonRoot_game` unit-test variant. (PIT's Robolectric support and the diff restriction are unverified; settle in the
  PR that adds it. PIT supports restricting to changed code via history or target classes lists.)
- **Java gates run in PR CI (owner decision 2026-12-06):** when a PR changes Android Java, a job runs the unit tests,
  JaCoCo (diff gate and legacy ratchet above) and PIT on the changed classes. Its Gradle cost is about 3-4 minutes
  (owner's measurement); the job is defined and budgeted in ADR 0009.
- **Small mutant sets:** when the diff yields fewer than 5 mutants, every mutant must be killed or justified (no
  percentage). To keep Mull's cost bounded (it runs the test program once per mutant), the core's tests are split
  into small per-component gtest binaries and Mull runs only the binaries of the components the diff touches; the
  fake-host conformance tests live in their own binary that Mull does not use.
- **Surviving mutants:** a mutant may be excluded or accepted only with a **written justification, reviewed**, recorded
  in the code or in the exclusion file and in the PR: for example an equivalent mutant (provably same behaviour), or
  logging-only code. "Hard to test", "slow" and "not worth it" are not justifications. Excluded mutants are listed in
  one file so the owner can audit them.
- Mutation runs only over the diff to keep the cost bounded; the run time is budgeted in ADR 0009.

### Beyond unit tests

1. **Protocol conformance with a fake host.** A scripted fake Helios (RTSP/HTTP/control/RTP) and recorded sessions are
   replayed against the core in CI: pairing, session start, RTSP negotiation including the Helios extensions
   (ids 0x3000-0x3002), FEC recovery with injected loss, frame reassembly for H.264/HEVC/PyroWave. Recorded sessions
   are small, contain no user data and no real keys. This extends the existing moonlight-common-c tests
   (`tests/{pyrowave,fec,rtsp}`), which stay in that repository.
   **Cost, stated honestly:** this is a second implementation of the host side of the protocol: HTTP(S) server with
   the pairing handshake, RTSP server, ENet control stream with AES-GCM, RTP video with FEC encoding, and audio.
   Replays must be deterministic, which needs seams that do not exist today:
   - the session's AES key and key id come from the client (`NvConnection.java` lines 69-70 generate them with
     `SecureRandom`), so in the core they come from the `crypto::Provider` RNG, which tests replace; no fork change;
   - inside moonlight-common-c the only RNG call is `PltGenerateRandomData` for STUN (`src/SimpleStun.c` line 86), but
     time is read directly in about 20 places (`PltGetMillis`/`PltGetMicroseconds` in `src/RtpVideoQueue.c`,
     `src/VideoDepacketizer.c`, `src/InputStream.c`, `src/ControlStream.c`, ...), and ENet keeps its own clock. FEC
     timeouts, queue drops and pings therefore depend on wall-clock time. A replay that is exact needs an injectable
     clock (and RNG) hook in `eumarcodev/moonlight-common-c` (a fork change through the library ritual) plus the same
     for enet, or the conformance tests must assert only timing-independent outcomes.
   Estimate (by counting those five protocol pieces at about one week each for one person, plus the fork seam; not
   measured): **4-7 weeks**. It is planned as its own work item after the core vertical slice, not as a follow-up
   bullet; until it exists, protocol coverage comes from the moonlight-common-c tests, the fuzzers and the scripted
   session against a real Helios (item 4).
2. **Fuzzing** of the RTSP parser and the depacketizer as defined in ADR 0007: harnesses in Selene's `tests/fuzz/`,
   built from the moonlight-common-c submodule sources with libFuzzer + ASan/UBSan, run in PR CI when the submodule
   pointer or the harnesses change (cross-ADR decision B). Crashes are fixed in the fork, then bumped here.
3. **Sanitizers** on all core tests (ADR 0007).
4. **Scripted session against a real Helios** on the acceptance PC (ADR 0013): pair, start, stream a fixed interval,
   quit the session cleanly, check exit status and the log. Mandatory for every change that touches the core, the
   protocol, the decoder or the network path. Scripts reuse `bench-scripts/` and wait for elements/state, never fixed
   sleeps and blind taps.
5. **Real-hardware tests are mandatory for every change** (`../CLAUDE.md`, `.github/CONTRIBUTING.md`): the author
   exercises the change by hand on a real device or PC and states in the PR what was and was not tested. AI-written
   tests are never trusted on their own.
6. **Performance claims need an A/B measurement:** alternated order base, new, new, base, 60 s each, same
   instrumentation, in the scenario where the change acts. If no gain appears, say so and do not publish it as an
   improvement.

## Alternatives considered

- **Coverage target only (no mutation):** rejected; coverage is satisfied by assertion-free tests.
- **Whole-repo 90% gate on Java now:** rejected; legacy Android code would block all work. The ratchet plus
  new-code rule gets there without a rewrite.
- **A 100% mutation threshold (Mull default):** rejected; equivalent mutants make it unreachable. 80% with
  justified exceptions is the owner's choice.
- **Mutation testing of the whole project on every PR:** rejected on run time (ADR 0009); diff mode is used.
- **JUnit stays for core logic after the move:** rejected; tests must live with the C++ code they check, so they are
  ported to GoogleTest first.
- **Only manual/hardware testing for streaming:** rejected; not repeatable. Automated fake-host tests catch regressions
  cheaply and hardware tests catch what fakes cannot.

## Consequences

- Positive: tests are forced to check behaviour; regressions in protocol and parsers are caught in CI; clear rule for
  legacy code.
- Negative: more CI time (Mull and PIT, sanitizers, the Java gate job) and more work per PR; the Linux host Clang must
  follow the LLVM majors Mull supports (ADR 0005); no mutation gate for Windows-only or Android-only code in
  `platform/`; the fake host is weeks of work plus a fork change for the clock seam (above).
- Negative: the forks' own code is gated only on our changes and only by their PR evidence until each fork has CI
  (ADR 0007, follow-up issues).
- Follow-up: add GoogleTest to the vcpkg manifest (ADR 0006); add JaCoCo and PIT to Gradle; record the Java
  uncovered-lines/branches baseline; write `tools/coverage/diff_coverage.py` with its tests; build the fake host and
  the first recordings as their own work item after the core vertical slice; write the mutant-exclusion file format
  when the first exclusion is needed.

## Verification

- CI gates: line/branch coverage on the diff (with the small-diff rule), Mull score, PIT score, Java ratchet on
  uncovered lines and branches, sanitizer and fuzz jobs; the Java gate job runs on every PR that changes Android
  Java (ADR 0009).
- Every module moved from Java has `tests/vectors/<module>/` files consumed by both a JUnit runner (until the swap)
  and a gtest runner; review rejects a swap PR whose vectors were not first green against the Java code.
- PR template question: what was tested on real hardware, what was not, and the A/B numbers for performance changes.
- Review: reject assertion-free or coverage-only tests; check every mutant exclusion has its written reason.
- Metrics: Java uncovered lines and branches over time (must not grow); number of excluded mutants (tracked).

## Open questions

- Required compile flags for the pinned Mull version (its pass plugin via `-fpass-plugin`, debug info): unverified,
  confirmed when the `linux-clang-mull` preset is written.
- Whether the fork change for an injectable clock in moonlight-common-c (and enet) is acceptable to the fork's
  maintainer workflow, or the conformance suite asserts only timing-independent outcomes: decided when the fake host
  starts.
- PIT with Robolectric and with the Android Gradle plugin is unverified; a spike is needed.
- Branch coverage of 90% is hard for defensive code paths under `-fno-exceptions`; the exclusion list must stay
  reviewed, which may need tuning after the first measured PRs.
