# ADR 0005: Toolchains

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0003, ADR 0004, ADR 0006, ADR 0007, ADR 0008, ADR 0009

## Context

Today only Android is built: Gradle with NDK `27.0.12077973` (`ndkVersion` in `app/build.gradle` line 4 and
`pyrowave-android/build.gradle`), which ships Clang 18, JDK 21 and Android Gradle plugin 8.13.0 (root `build.gradle`).
The CI job (`.github/workflows/build.yml`) extracts the NDK version from `app/build.gradle` with grep and installs it
with `sdkmanager`.

The multiplatform plan adds Linux, Windows and macOS builds (iOS and Switch later) and a mutation-testing gate
(ADR 0008) that uses Mull, an LLVM compiler plugin. A Mull package is built for one LLVM major version and must be used
with the matching Clang (Mull docs: `mull-<N>` is "the compiler plugin for LLVM <N>"). The code is C++23 (ADR 0007),
whose standard-library parts differ widely by toolchain.

Facts checked on 2026-12-06 (sources under Verification):

- Android NDK: r30 is the newest stable release, labelled LTS, full version `30.0.16248370`. Its changelog says LLVM was
  updated to `clang-r574158c`. One secondary source (a downstream pull request) calls it Clang 21.0.0; the
  authoritative statement is `clang_source_info.md` inside the NDK, which was not read (unverified). The previous
  release r29 (October 2025) used `clang-r563880c` (same secondary source).
- Visual Studio: 2026 is at 18.12.1 (servicing, 2026-11-17). The optional component "C++ Clang tools for Windows" ships
  an unmodified LLVM distribution that Microsoft updates in step with its STL. The exact bundled version could not be
  confirmed from Microsoft's pages; a secondary source says the VS 2026 STL (toolset 14.52) rejects Clang older than
  22 (unverified).
- Mull: newest release is 0.39.1 (2026-11-19). It supports LLVM 16 and newer (13 to 15 were removed in 0.35.0). Packages
  exist for LLVM 22 (Ubuntu 26.04, Debian 13, macOS) and LLVM 23 (macOS, since 0.35.0); RHEL packages use LLVM 22 (since
  0.38.0). Mull has no official Windows support (docs: "reported to work" on WSL; GitHub issue #1039 open).
- C++23 library support (cppreference, library section; MSVC numbers are toolset versions):

  | Feature | libstdc++ (GCC) | libc++ (Clang) | MSVC STL | Apple Clang |
  |---|---|---|---|---|
  | `std::expected` | 12 | 16 | 19.33 | 15.0.0 |
  | `std::print` | 14 | 17 (partial), 18 | 19.37 | 16.0.0 |
  | `std::ranges::to` (P1206R7) | 14 (partial), 15 | 17 | 19.34 | 15.0.0 |
  | `std::flat_map` | 15 | 20 | 19.51 | not listed |
  | `std::flat_set` | 15 | 21 | 19.51 | not listed |

  Re-read on 2026-12-06: cppreference lists P1206R7 as "14 (partial), 15" for libstdc++ and `std::print` as
  "17 (partial), 18" for libc++; which part is missing is not stated in the table (unverified).
- GitHub-hosted runner labels for public repositories (GitHub docs "GitHub-hosted runners", checked 2026-12-06):
  versioned labels exist next to the `*-latest` ones, e.g. `ubuntu-24.04`, `ubuntu-26.04`, `ubuntu-26.04-arm`,
  `windows-2025`, `windows-2025-vs2026`, `macos-15`, `macos-26`.

## Decision

1. Clang is the primary compiler on every platform: Android NDK clang, `clang-cl` on Windows, Apple clang on macOS
   (and iOS later), Linux Clang of the LLVM major `N` of decision 3. GCC is a second compiler in CI only, on Linux,
   through the `linux-gcc-*` presets (ADR 0004); it catches non-portable code and is never shipped. On Linux both
   compilers use libstdc++ (not libc++), because the official Qt Linux binaries the desktop app links against are
   built with GCC and libstdc++ (unverified for 6.12; checked in the vertical-slice PR) and the two C++ standard
   libraries must not be mixed in one binary.
2. The Android NDK is raised to r30 (`30.0.16248370`) in a PR of its own, after the restructure PR. The current NDK
   (Clang 18) has no libc++ `std::flat_map`, and its Clang is not one a current Mull package targets. The pin lives in
   the `ndkVersion` of the Gradle build (read by CI) and in `toolchains.json` (read by the CI scripts, which export it
   for the `android-*` presets); CI must fail if the two differ.
3. The Linux host Clang is pinned to one LLVM major version `N` for which Mull has a package and the runner image can
   install the same Clang. Mull publishes packages for LLVM 22 on Ubuntu 26.04 (Context) and `ubuntu-26.04` is a
   hosted runner label, so the Linux jobs run on `ubuntu-26.04` with the distribution's `clang-22` packages, the same
   LLVM the Mull package was built against; the LLVM apt repository is used only if the distribution lacks the
   pinned major. `N` and the Mull release live in `toolchains.json` (decision 7). Mull runs in the
   `linux-clang-mull` preset, on Linux only, compiling the core with host `clang-N` and `mull-N`. The mutation score
   is therefore measured on the host build of the core, not on an NDK cross-build; the NDK build is covered by
   compile, warnings and tests on a device or emulator (ADR 0008).
   Mull has no official Windows support, so mutation testing runs only on the Linux host build (owner decision
   2026-12-06, ADR 0008). The owner accepted this on the condition that
   the core has no platform differences (ADR 0003): the same core sources compile and behave identically everywhere,
   and per-OS code lives only in `platform/`. On PRs Mull runs incrementally on the diff, configured with the
   `gitDiffRef` key in `mull.yml` (ADR 0008).
4. Windows uses `clang-cl` with the MSVC STL and the Windows SDK. `clang-cl` comes from the official LLVM release of
   the same major `N` as Linux, installed by the CI script at the exact version in `toolchains.json` (not the copy
   bundled with Visual Studio, whose version is not published, Context). The MSVC toolset (STL) and Windows SDK come
   from Visual Studio 2026 on the `windows-2025-vs2026` runner label; their exact versions are recorded in
   `toolchains.json` and asserted by the build job. A newer STL may require a newer Clang (Context, unverified); that
   is found by the assertion, not by a broken build. There is no Mull job on Windows.
5. macOS uses the Apple clang of an Xcode version pinned in `toolchains.json`, selected with `xcode-select` on a
   versioned `macos-*` label. macOS is CI-only (develop) for now (ADR 0010, ADR 0013).
6. Standard-library baseline: a C++23 library feature may be used only if every toolchain in the matrix supports it.
   `std::expected` (mandatory by ADR 0007) and `std::print` are fine once the minimum versions below hold.
   `std::ranges::to` may be used, but each first use must build in the GCC job (libstdc++ 14 is "partial" for its
   paper); the `std::from_range` container constructors of the same paper are not allowed until libstdc++ 15 is the
   minimum. `std::flat_map` and `std::flat_set` are NOT allowed until the minimum is libc++ 21, libstdc++ 15 and MSVC STL
   19.51 everywhere; until then use a project container or `std::map`. Minimum versions: GCC 14, Clang 18 (the Linux
   host Clang is newer, decision 3), NDK r30, Visual Studio 2026 with an MSVC STL of 19.37 or newer, Apple clang 16.
7. Pinning (shared with ADR 0002, ADR 0006 and ADR 0009): CI images and compilers are pinned. Workflows use
   explicit runner labels (`ubuntu-26.04`, `windows-2025-vs2026`, a versioned `macos-*`), never `*-latest`.
   `toolchains.json` at the repository root holds every version: runner labels, LLVM major and exact clang/clang-cl
   version, GCC version, MSVC toolset and Windows SDK, Xcode, NDK, Mull release, Qt version (ADR 0006). The
   workflows and CI scripts read it; CMake presets cannot read JSON (ADR 0004 decision 3), so a script
   (`tools/ci/toolchain-env`) reads `toolchains.json` and exports the compiler paths and expected versions as
   environment variables that the presets use through `$env{...}`, and `cmake/versions.cmake` fails the configure
   when `CMAKE_<LANG>_COMPILER_VERSION` differs from the expected one. A developer without the script gets a clear
   configure error, not a silently different compiler.
   Update policy: toolchains change only in dedicated PRs `build(toolchain): ...` that update `toolchains.json`, run
   the full matrix and fix (never suppress, ADR 0007) every new warning, in our code and in the forks (through the
   library ritual, ADR 0004 decision 6). Triggers: a new NDK LTS, a Mull release that
   drops our LLVM, a runner image update that changes a pinned version (the assertion fails all builds until the PR
   lands). Pins are reviewed at least once a quarter. Because
   `cmake/` and the pins trigger all platforms (ADR 0002), such a PR builds every platform.
8. Helios (separate repository) keeps its GCC/UCRT64 toolchain; nothing here touches it. `moonlight-common-c` and
   `pyrowave` are built with the toolchains above and keep their own build files.

## Alternatives considered

- GCC primary (as Helios, with MinGW/UCRT64 on Windows): the mutation gate needs Clang, and one front end on all
  clients reduces "works only on X" differences. Rejected.
- MSVC `cl.exe` on Windows: no Mull, a different warning set, and the code style forbids non-standard extensions;
  clang-cl shares the front end of the other platforms. Rejected (the MSVC STL stays).
- Stay on NDK r27 (Clang 18): `std::expected` and `std::print` work, but there is no `std::flat_map` and the compiler
  ages. Rejected.
- A self-built LLVM of one exact version on all hosts: maximum consistency, but hours per cache miss and a
  toolchain-maintenance job. Rejected; revisit if Mull needs a version the distributions lack.
- Run Mull on the NDK clang: the NDK Clang is a Google build of an LLVM snapshot, and whether the Mull plugin loads
  there was not verified (unverified). Not relied on.

## Consequences

- Positive: one front end, shared warnings and sanitizers; Mull usable on the core; a current libc++ on Android.
- Negative: raising the NDK changes every native binary of the app. It is a separate PR with the alternated A/B
  measurement required by the workspace rule for performance claims and an RC upgrade-install test.
- Negative: no mutation testing for Windows-only code (D3D11 backend and similar). That code must stay thin; its unit
  tests run in the Windows PR job, which also applies the changed-line coverage gate to it (ADR 0009 decision 3a),
  plus review.
- Negative: pinned images and compilers mean a runner image update can fail CI until a toolchain PR lands; this is
  the price of never shipping a binary from a compiler no RC used (ADR 0002 rule 12).
- Negative: GCC adds a CI job and different diagnostics; kept short by building only the core and its tests.
- Follow-up: write `toolchains.json`, `tools/ci/toolchain-env`, `cmake/versions.cmake` and the consistency check; document in
  `.github/RELEASING.md` (owner area) how a toolchain bump is released.

## Verification

- CI job `toolchain-consistency`: `ndkVersion`, `toolchains.json` and the installed compiler versions must agree; no
  workflow file contains a `*-latest` runner label; each job prints `clang --version`, `clang-cl --version`,
  `gcc --version` or `xcodebuild -version`.
- CI fails if the Linux clang job runs a different LLVM major than the installed `mull-N` (`mull-runner --version`
  reports its LLVM).
- A compile-only job per toolchain includes every C++23 library header the code uses (`<expected>`, `<print>`); using a
  feature outside decision 6 fails the matrix.
- Sources checked on 2026-12-06: GitHub docs "GitHub-hosted runners" (labels); Android NDK changelog r30
  (github.com/android/ndk/wiki/Changelog-r30) and downloads page; Mull releases (github.com/mull-project/mull/releases) and installation docs (mull.readthedocs.io); Microsoft
  Learn "Clang/LLVM support in Visual Studio projects" and the VS 2026 release notes; cppreference C++23 compiler
  support.

## Open questions

- The exact Clang/LLVM major of NDK r30 (read `clang_source_info.md` after installing it) and whether the Mull plugin
  works with the NDK clang at all; decision 3 does not depend on it.
- The exact LLVM version bundled with Visual Studio 2026 18.12.x was not confirmed; decision 4 no longer depends on
  it (clang-cl comes from the pinned LLVM release), but the oldest Clang the VS 2026 STL accepts must be checked in
  the first Windows PR.
- Mull's Ubuntu 26.04 package together with the distribution's `clang-22` on the `ubuntu-26.04` runner was not tried
  (that Ubuntu 26.04 packages `clang-22` is inferred from Mull's package, not checked);
  a one-hour spike must confirm it (plugin loads, a mutant is killed) before this ADR and ADR 0008 are Accepted.
- The Qt documentation page consulted did not label Qt 6.12 as an LTS (it listed 6.8 as the most recent LTS); the
  support end date 2031-09-30 matches the owner's note. See ADR 0012.
- Whether Android minSdk 21 is still supported by NDK r30 was not verified; the NDK upgrade PR must check it.
