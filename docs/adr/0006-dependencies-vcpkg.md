# ADR 0006: Dependencies: vcpkg manifest with pinned baseline

- Status: Accepted
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0002, ADR 0003, ADR 0004, ADR 0005, ADR 0009, ADR 0010, ADR 0012, ADR 0014

## Context

Native dependencies are committed as binaries today. In `app/src/main/jni/moonlight-core/` there are
`openssl/<abi>/libssl.a`, `libcrypto.a` and `libopus/<abi>/*.a` for four ABIs, with headers. `Build.txt` says they were
built from `github.com/cgutman/moonlight-mobile-deps` (AppVeyor), and `build-openssl.sh` builds `android-arm` and
`x86` with `__ANDROID_API__=16`. `openssl/include/openssl/opensslv.h` reports `OpenSSL 1.1.1q  5 Jul 2022`: that
series is out of upstream support, and its OpenSSL + SSLeay licence is not GPL-3 compatible (Selene is GPL-3). The other
native inputs are the two submodules (`third_party/pyrowave` with a partial Granite, `moonlight-common-c` with its own
`enet`) and the NDK `cpufeatures` module.

The new core needs libcurl and a TLS library (ADR 0003), the desktop app needs Qt 6.12 (owner decision), tests need
GoogleTest, and sanitizers and fuzzing need reproducible builds. CI run time was the reason PR CI was switched off
(Helios-Server#136), so dependency builds must be cached. The release train (ADR 0002) treats the dependency manifest as
a trigger for all platforms.

Facts checked on 2026-12-06:

- The vcpkg registry lists `qtbase` up to 6.11.3 (`vcpkg.io/en/package/qtbase.html`); Qt 6.12.1 exists
  (`doc.qt.io/qt-6/qt-releases.html`). A 6.12 port is not there yet, so bumping the baseline is not enough.
- vcpkg's own CI covers the triplets `arm64-android`, `arm-neon-android` and `x64-android` (also `x64-linux`,
  `arm64-osx`, `x64-windows`, `x64-windows-static-md`, among others); `x86-android` is not in that list.
- In manifest mode the vcpkg CMake toolchain file runs `vcpkg install` at configure time and forwards
  `VCPKG_OVERLAY_PORTS`. Binary caching is on by default with a `files` provider (`$HOME/.cache/vcpkg/archives`,
  `%LOCALAPPDATA%\vcpkg\archives`) and supports NuGet feeds, Azure Blob and others (Microsoft Learn, "Binary Caching").
  `VCPKG_INSTALLED_DIR` defaults to `${CMAKE_BINARY_DIR}/vcpkg_installed` in manifest mode and `VCPKG_MANIFEST_INSTALL`
  turns the configure-time install off (Microsoft Learn, "vcpkg in CMake projects").
- Licence data: a port's `vcpkg.json` has a `license` field holding an SPDX licence expression, or `null`, which
  means "read the deployed `share/<port>/copyright` file" (Microsoft Learn, "vcpkg.json reference"). For every
  installed package vcpkg writes an SPDX SBOM to `<installed_dir>/<triplet>/share/<port>/vcpkg.spdx.json`
  (Microsoft Learn, "Software Bill of Materials in vcpkg"), and the `vcpkg license-report` command prints the SPDX
  licences from those SBOMs (vcpkg release notes, July 2025). The `copyright` files are free text and cannot be
  compared reliably.

## Decision

1. Dependencies of `core/`, `platform/` and the non-Qt parts of the apps are declared in one `vcpkg.json` at the
   repository root (manifest mode) with `"builtin-baseline"` set to a vcpkg registry commit SHA, and `"version>="`
   constraints (or `"overrides"` where an exact version is needed). The vcpkg tool is a submodule or a pinned release
   of `microsoft/vcpkg` at that same commit, fetched in CI by script; "latest vcpkg" is not allowed. The baseline moves
   only in a dedicated PR `build(deps): bump vcpkg baseline` that runs the full matrix; because `vcpkg.json` is a
   manifest path, it triggers all platforms (ADR 0002).
2. Initial dependency set (each must justify itself in the PR that adds it): `curl` with the OpenSSL backend, `openssl`
   3.x (LTS, owner decision 2026-12-06), `opus`, `gtest`, `pugixml` as the XML parser (ADR 0003), and a JSON parser with
   a non-throwing API for the config files (ADR 0003, ADR 0011; the library is still to be chosen, in the PR that adds
   it, against the no-exceptions rule of ADR 0007). `moonlight-common-c` keeps its own `enet` and Reed-Solomon sources
   inside the submodule; PyroWave and Granite stay submodules (ADR 0001, 0004). Desktop only, chosen in ADR 0014:
   `ffmpeg` (LGPL build) for video decoding with D3D11VA, VA-API and Vulkan video hardware acceleration plus a software
   fallback (only the `avcodec`/`avutil` parts and the features the decoders need, no `gpl`, `nonfree` or encoder
   features; a custom triplet or overlay port if the port cannot be trimmed enough); `sdl3` for audio output and for
   gamepad/input (audio decoding stays `opus`); host discovery uses the native mDNS API of each OS (DnsServiceBrowse on
   Windows, Avahi on Linux, a system library, not a vcpkg port); the update check uses Qt Network (Qt, decision 4). Each
   enters this list, the licence allowlist and the cache key of decision 5 in the PR that first uses it. FFmpeg's cold
   build time per triplet is not known (unverified) and must be measured in that PR, because it lands in every cold
   cache (ADR 0009).
3. Triplets: `x64-linux`, `x64-windows-static-md`, `arm64-osx`, and `arm64-android`, `x64-android` for the Android
   ABIs. Selene ships only 64-bit Android ABIs (owner decision 2026-12-06, ADR 0004 decision 9), so no 32-bit Android
   triplet (`arm-neon-android`, `x86-android`) is used. Custom triplets and overlay ports live in
   `cmake/vcpkg/triplets` and `cmake/vcpkg/ports` and are added only when a standard one cannot be configured, with a
   comment saying why. On Android the app's CMake configure does not run vcpkg: one script (`tools/ci/vcpkg-install`,
   also called by a Gradle task before the native build) installs each triplet once into a shared installed tree,
   and every variant x ABI configure only consumes it (ADR 0004 decision 5). The Android triplets use the NDK
   pinned by ADR 0005 through the vcpkg Android toolchain chaining (`VCPKG_CHAINLOAD_TOOLCHAIN_FILE` with
   `ANDROID_NDK_HOME`); the API level and 16 KB page size support of the app are set in the triplet and verified with
   `llvm-readelf` on the result.
4. Qt is not obtained from vcpkg (owner decision 2026-12-06). Desktop CI and developers use the official Qt binaries
   of the newest release (6.12 today, ADR 0012) installed by `aqtinstall` (pinned to an exact Qt version, for example
   6.12.1; the official online installer for local use), with `CMAKE_PREFIX_PATH` set by the preset. Verified
   2026-12-06: `aqtinstall` 3.3.0 fails on Qt 6.12 because download.qt.io now splits the 6.12 repository per
   architecture; CI needs an `aqtinstall` release that supports it or the official installer run unattended with a
   Qt account token (see Open questions). Reasons: vcpkg has no Qt 6.12 port yet (above); building Qt from source is
   much slower than downloading binaries (no number measured here; the vcpkg feature-test baseline marks `qtwebengine`
   as skipped because it takes about 3 hours per feature, which gives the order of magnitude for large Qt modules), and
   binary caching only helps after the first build; and the official binaries are what the Qt Company tests. The Qt
   version is pinned in `toolchains.json` and bumped like a compiler (ADR 0005), following the Qt version policy of
   ADR 0012. Android keeps its native UI (ADR 0003), so Qt for Android is not needed now.
5. Binary caching in CI: `VCPKG_BINARY_SOURCES` points to a cache that is writable on `develop` only and read-only on
   pull requests, so PR runs do not build dependencies from scratch (ADR 0009). The first provider is the `files`
   provider on a directory restored and saved by `actions/cache`. One key, used verbatim by ADR 0009 decision 6:
   `vcpkg-<os>-<triplet>-<hash of the toolchains.json compiler entries>-<hash of vcpkg.json and
   vcpkg-configuration.json>`, with `restore-keys` falling back to the same key without the manifest hash. The
   fallback is useful because the `files` provider stores one archive per package ABI hash: after a manifest change
   only the changed ports (and what depends on them) build cold, the rest restore. The compiler version is part of
   the key, since vcpkg's ABI hash includes it. GitHub cache size limits were not checked (unverified); a NuGet feed on
   GitHub Packages is the fallback if the size limit bites.
6. Licensing: Selene is GPL-3, so a dependency may be added only if its licence is GPL-3 compatible (MIT, BSD,
   Apache-2.0, Zlib, LGPL, GPL-3 or compatible). Planned set, per each project's published licence (to be re-checked in
   the PR that adds it): curl (curl licence, MIT-like), OpenSSL 3.x (Apache-2.0; OpenSSL 1.1.1 is not compatible), opus
   (BSD-3-Clause), GoogleTest (BSD-3-Clause), pugixml (MIT), Qt (LGPL-3 or GPL-3 in the open-source edition), enet
   (MIT), PyroWave (MIT); FFmpeg (LGPL-2.1-or-later without the `gpl` feature, FFmpeg's default licensing, not
   re-checked here; the expression the vcpkg port records was not checked, unverified) and the libraries of ADR 0014
   (SDL3, Avahi) are checked when added; the JSON parser's licence is checked when it is chosen. A CI step reads the
   SPDX licence expression of every installed package from `<installed_dir>/<triplet>/share/<port>/vcpkg.spdx.json` (or
   from `vcpkg license-report`) and evaluates it against an allowlist of SPDX identifiers in
   `docs/licenses/allowlist.txt` (an `OR` expression passes if one branch passes, an `AND` expression only if every
   identifier passes). A package without a usable expression (the port's `license` is `null`, or the SBOM carries none
   or `NOASSERTION`; how vcpkg writes a `null` licence into the SBOM was not checked) fails the job unless the allowlist
   has a reviewed entry for that exact port and version, written after reading its `copyright` file. `nonfree` features
   are never allowed (not redistributable). Third-party licences are listed in the app's about screen and the release
   notes.
7. The prebuilt OpenSSL 1.1.1q is migrated to OpenSSL 3 (LTS) from vcpkg (owner decision 2026-12-06, ADR 0003). The
   prebuilt `libssl.a`, `libcrypto.a` and `libopus` archives are deleted from the tree when their vcpkg
   replacements land, in a PR separate from and after the restructure (ADR 0004 decision 7): replacing OpenSSL 1.1.1q
   with 3.x changes
   TLS and crypto behaviour of `moonlight-common-c` (pairing included) and needs a pairing and stream test on a device.
8. Nintendo Switch (later): dependencies come from devkitPro portlibs (`dkp-pacman`), not vcpkg; its CMake preset uses
   the devkitPro toolchain file with the same source tree. Whether vcpkg can serve that platform was not checked
   (unverified). Nothing is built for it now.

## Alternatives considered

- Conan: comparable features. vcpkg is chosen for its CMake toolchain integration, the registry coverage of the
  planned libraries and the single baseline SHA to pin; this does not mean Conan is worse. Rejected.
- Keep committing prebuilt binaries: not reproducible, an unsupported OpenSSL, no sanitizer runs on dependencies, large
  binaries in git. Rejected.
- Submodules or `FetchContent` per library: no binary cache, every CI run compiles everything, each library needs its
  own flags. Rejected for libraries vcpkg has; still used for the protocol and codec forks, which are ours.
- Qt from vcpkg: the pinned baseline gives reproducibility, but Qt 6.12 is missing and source builds are slow
  (decision 4). Rejected by the owner (2026-12-06).
- System packages (apt, brew): versions differ by runner image, so builds are not reproducible. Rejected, except for
  tools (compilers, CMake, Ninja).
- mbedTLS instead of OpenSSL: smaller, and supported by `moonlight-common-c` (`USE_MBEDTLS`), but libcurl and Qt TLS
  backends are best tested with OpenSSL. Rejected as the single backend in ADR 0003; a second backend behind
  `crypto::Provider` needs a new ADR.

## Consequences

- Positive: native dependencies are reproducible from two pins (vcpkg baseline, Qt version); one place lists what ships
  and under which licence.
- Positive: the unsupported, GPL-incompatible OpenSSL 1.1.1q leaves the app.
- Negative: the first build of a new baseline on each triplet is slow. The cold-cache time must be measured and
  reported in ADR 0009's run-time estimate (no figure stated here).
- Negative: two dependency sources (vcpkg and the Qt installer) to keep in step with the compiler pins.
- Negative: every `vcpkg.json` change builds all platforms of the release train (ADR 0002).
- Negative: the desktop decoder (FFmpeg) is the largest dependency and its cold build is unmeasured; trimming it to
  the needed decoders may need an overlay port.
- Follow-up: write `vcpkg.json`, `toolchains.json`, `tools/ci/vcpkg-install`, the licence allowlist and the
  licence-check script. The PR that
  drops the 32-bit ABIs (ADR 0004 decision 9) should land before the Android vcpkg swap of decision 7, so no 32-bit
  triplet is ever needed.
- Follow-up (owner request, not done by this ADR): a later cleanup PR removes the remaining loose prebuilt libraries
  and vendored dependencies from the tree (for example `app/src/main/jni/moonlight-core/openssl/`, `libopus/`,
  `build-openssl.sh` and `Build.txt`), each replaced by a vcpkg port or a submodule, or removed when unused.

## Verification

- CI configures every preset with the manifest; on a warm cache a PR run must finish `vcpkg install` without building
  from source (the job counts "Restored" versus "Building" lines in the log and reports them).
- The licence job fails for any installed package whose SPDX expression does not evaluate to allowed, for a package
  without a usable expression and without a reviewed per-version entry, and for any `nonfree` feature. A test fixture
  with a deliberately disallowed licence proves the check can fail.
- On Android, the vcpkg install step runs once per triplet per build (its log is checked in the build-system PR), not
  once per variant x ABI.
- A check fails the PR if `builtin-baseline` is missing, or if `vcpkg.json` changed without a matching update of
  `toolchains.json` where Qt or compiler pins are affected.
- After the dependency swap PR, `llvm-readelf` on each Android `.so` confirms 16 KB page alignment and the expected
  `DT_NEEDED` set.

## Open questions

- Qt 6.12 in CI: the owner installed it locally with the official installer because `aqtinstall` 3.3.0 cannot read
  the per-architecture repository layout of Qt 6.12; how CI runners obtain Qt 6.12 must be settled in the first
  desktop CI PR.
- Cache backend and size limits (GitHub Actions cache versus NuGet on GitHub Packages) need measuring.
- Whether `x64-windows-static-md` is the right triplet when Qt is dynamic (mixing CRT and linkage must be tested).
- Building the Android triplets (OpenSSL needs Perl) on a Windows developer machine was not tried; if it does not work,
  developers build Android natives under WSL or read a binary cache published by `develop` CI.
- The vcpkg port features of `ffmpeg` and `sdl3` needed for ADR 0014 (trimmed FFmpeg, SDL3 without video
  subsystems the app does not use) and their cold build times.
