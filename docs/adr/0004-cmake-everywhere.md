# ADR 0004: CMake everywhere with presets

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0001, ADR 0002, ADR 0003, ADR 0005, ADR 0006, ADR 0007, ADR 0009, ADR 0010, ADR 0011, ADR 0013

## Context

Selene builds native code in two unrelated ways today:

- `app/build.gradle` (`externalNativeBuild { ndkBuild { path "src/main/jni/Android.mk" } }`, lines 153-157) drives
  ndk-build for `libmoonlight-core.so`. `app/src/main/jni/Application.mk` sets `APP_PLATFORM := android-21` and
  `APP_SUPPORT_FLEXIBLE_PAGE_SIZES := true`. `app/src/main/jni/moonlight-core/Android.mk` lists the sources of the
  `moonlight-common-c` submodule file by file (including its bundled `enet` and `reedsolomon`), adds the JNI glue
  (`simplejni.c`, `callbacks.c`, `minisdl.c`), links the prebuilt static `libopus`, `libssl`, `libcrypto` from
  `moonlight-core/{libopus,openssl}/<abi>/` and the NDK `cpufeatures` module, and sets
  `LOCAL_BRANCH_PROTECTION := standard`. `app/src/main/jni/evdev_reader/Android.mk` builds a helper executable for the
  `root` flavor only (`PRODUCT_FLAVOR=root` is passed per flavor, `app/build.gradle` lines 29-69, arguments on lines
  37, 50 and 67).
- `pyrowave-android/build.gradle` + `pyrowave-android/CMakeLists.txt` (Gradle module `:pyrowave`, see
  `settings.gradle`) build `libpyrowave-shared.so` with CMake. It consumes `third_party/pyrowave` and its Granite
  subset with `add_subdirectory`, forces a set of `GRANITE_*` cache options, and passes
  `-DANDROID_PLATFORM=android-24`, `-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON` and `-DCMAKE_BUILD_TYPE=Release` for
  every variant (`pyrowave-android/build.gradle` lines 20-30), with `abiFilters "arm64-v8a", "x86_64"` only. API 24 is
  needed by the NDK Vulkan headers; Vulkan itself is loaded at run time through volk. Java loads it separately
  (`System.loadLibrary("pyrowave-shared")`, `PyroWaveNative.java` line 10) from `moonlight-core`
  (`MoonBridge.java` line 170).
- AGP configures native code once per variant and ABI, each in its own `.cxx/<build type>/<hash>/<abi>/` directory
  with its own `compile_commands.json` (seen locally: two hashes x two ABIs under `pyrowave-android/.cxx/Release/`).

Facts that constrain the move:

- The app ships four ABIs through `splits.abi` (`app/build.gradle` lines 159-164: `x86`, `x86_64`, `armeabi-v7a`,
  `arm64-v8a`); PyroWave exists on two of them only.
- `moonlight-common-c` already has a `CMakeLists.txt` (target `moonlight-common-c`, enet through `add_subdirectory`,
  OpenSSL or mbedTLS via `USE_MBEDTLS`, `-Werror` on non-MSVC, shared library by default). Its own tests under
  `tests/{pyrowave,fec,rtsp}` use shell scripts, not CMake. `third_party/pyrowave/CMakeLists.txt` requires CMake 3.20
  and its Windows build expects CMake 3.27 or newer.
- The new layout (ADR 0001) adds `core/`, `platform/`, `apps/desktop` (Qt 6.12, CMake-native) and later `apps/ios` and
  `apps/switch`. Qt, vcpkg (ADR 0006), clang-tidy, sanitizers and Mull (ADR 0005, 0007, 0008) all assume CMake.
- Two native build systems for one codebase would duplicate flags, warnings policy and dependency lookup, and the core
  could not be built or tested without Gradle (ADR 0009 needs an arm64 NDK build of the core without Gradle).

## Decision

1. CMake is the only native build system for `core/`, `platform/`, `apps/desktop` and the Android native libraries.
   ndk-build (`Android.mk`, `Application.mk`) is removed by the build-system PR of decision 7. The minimum CMake
   version is fixed in the root `CMakeLists.txt` and must be at least what Qt 6.12 and the pinned vcpkg need (today's
   Android job installs `cmake;3.22.1`, `.github/workflows/build.yml`).
2. A single root `CMakeLists.txt` (C++23 and C11, ADR 0003, ADR 0007) with `add_subdirectory` for `core/`,
   `platform/<os>/` and the apps. Library targets are plain CMake targets with namespaced aliases: `selene::core`
   (static), `selene::core_c` (the C facade of ADR 0003, static), `selene::platform_<name>` (static),
   `selene::pyrowave`, `selene::moonlight_common_c` (static). Which binaries link them is decision 10.
3. `CMakePresets.json` (version 6 or newer) at the repository root is the only documented entry point, for developers
   and CI alike. Presets are named `<os>-<compiler>-<config>`, with hidden base presets for toolchain, vcpkg and
   warnings. Initial set: `linux-clang-debug`, `linux-clang-asan` (ASan + UBSan), `linux-clang-tsan`,
   `linux-clang-coverage`, `linux-clang-mull`, `linux-gcc-debug`, `linux-gcc-release` (second compiler, ADR 0005),
   `windows-clang-cl-debug`, `windows-clang-cl-release`, `macos-clang-debug` (CI build only, develop; macOS is not
   shipped, ADR 0010, ADR 0013), `android-arm64`, `android-x86_64`. Each has a matching build preset and, where tests
   exist, a test preset. `CMakeUserPresets.json` is git-ignored for local overrides. CI must call `cmake --preset ...`;
   a flag that is not in a preset or in a file the project itself includes (decision 5) does not exist. Presets
   cannot read arbitrary JSON (only `$env{}`/`$penv{}` and built-in macros, and `include` of other preset files,
   CMake manual "cmake-presets", checked 2026-12-06), so compiler versions from `toolchains.json` reach them as
   environment variables set by the CI scripts (ADR 0005 decision 7).
4. Warnings are set in one place (`cmake/Warnings.cmake`, ADR 0007) and applied to our targets only, never to
   third-party code. `-Werror` / `/WX` are on in every preset.
5. Android Gradle keeps packaging (manifest, Java, resources, flavors, signing, splits) and calls CMake through
   `externalNativeBuild { cmake { path ... } }` in `apps/android/app/build.gradle`. **One description of the Android
   native configuration:** every Android-specific setting (platform level, flexible page sizes, flags, the
   prebuilt or vcpkg dependency paths, `CMAKE_EXPORT_COMPILE_COMMANDS`, the cache values of decision 6) lives in one
   file, `cmake/android.cmake`, which the root `CMakeLists.txt` includes before `project()` when `ANDROID_ABI` is
   defined. Gradle and the `android-*` presets pass nothing else than what selects a build: the NDK toolchain file,
   `ANDROID_ABI`, `CMAKE_BUILD_TYPE` (explicitly `Debug` or `Release` per Gradle build type, because AGP's own default
   for release is reported to be `RelWithDebInfo`, unverified) and `SELENE_FLAVOR=root|nonRoot`, which decides
   whether the `evdev_reader` executable is built (root only). This replaces the `-C` initial-cache idea of the review:
   AGP could pass `-C`, but presets have no field for it, so the file is loaded by the project instead of the caller.
   CI builds one variant per Android ABI through Gradle and through the preset, and diffs the two
   `compile_commands.json` after normalising paths; any difference fails the job.
   vcpkg inside Gradle: AGP configures once per variant x ABI (Context), and in manifest mode each configure would run
   `vcpkg install` into its own `${CMAKE_BINARY_DIR}/vcpkg_installed` (the default of `VCPKG_INSTALLED_DIR`, Microsoft
   Learn "vcpkg in CMake projects"). To avoid that, `cmake/android.cmake` sets `VCPKG_MANIFEST_INSTALL=OFF` and points
   `find_package` at one shared installed tree (`build/vcpkg_installed/<triplet>`), which a single step installs once
   per triplet before the native build (a Gradle task that `externalNativeBuild*` tasks depend on, calling the same
   script CI uses, ADR 0006 decision 5). So dependencies are installed or restored from the binary cache once per
   triplet and baseline, not once per variant. Building the Android triplets cold on a Windows developer machine is
   not verified; it is measured in the vcpkg swap PR (ADR 0006 decision 7).
6. Submodules are consumed as sources of the one build, not through their own top-level build:
   - `third_party/pyrowave` (and Granite): `add_subdirectory` with the same cache options that
     `pyrowave-android/CMakeLists.txt` forces today, moved into `cmake/PyroWave.cmake` so Android and desktop share
     them. Granite stays partial (`checkout_granite.sh`), never `--recursive`.
   - `moonlight-common-c` (at commit `3e0ae12` today): moved by the build-system PR of decision 7 from
     `app/src/main/jni/moonlight-core/moonlight-common-c` to `third_party/moonlight-common-c` (ADR 0001), then
     `add_subdirectory` of its own `CMakeLists.txt`. The submodule is not edited; anything it lacks goes upstream
     through the library PR ritual (ADR 0001). Its `CMakeLists.txt` is **not** equivalent to today's
     `moonlight-core/Android.mk`; each difference and how the parent handles it:

     | Difference (submodule file vs `Android.mk`) | Parent action |
     |---|---|
     | Library type: shared unless `BUILD_SHARED_LIBS` is defined (lines 21-25) | parent sets `BUILD_SHARED_LIBS=OFF` before `add_subdirectory`, so it is a static archive linked into the one app library (decision 10) |
     | Sources: `aux_source_directory(src)` also compiles `src/RecorderCallbacks.c`, absent from `Android.mk` | none; it is only referenced under `LC_DEBUG_RECORD_MODE` (`Connection.c` line 250), so the archive member is not linked; the symbol diff of decision 7 proves it |
     | enet: built by `enet/CMakeLists.txt`, which probes the platform (`check_function_exists`, lines 11-26) and then defines `HAS_FCNTL`, `HAS_MSGHDR_FLAGS`, `HAS_GETADDRINFO`, `HAS_INET_PTON`, etc.; today enet gets only `HAS_SOCKLEN_T=1` plus the `HAS_IOCTL`/`HAS_POLL` defaults of `enet/unix.c` lines 142-147. With the probes, non-blocking sockets use `fcntl` instead of `ioctl(FIONBIO)` (`unix.c` 410-418) and truncated datagrams return -2 (`MSG_TRUNC`, `unix.c` 738-741) | the build-system PR keeps today's behaviour: `cmake/android.cmake` pre-sets the probe results that differ (`HAS_FCNTL`, `HAS_MSGHDR_FLAGS`) to false in the cache, so the probes do not run; taking the probed values is a separate behaviour PR with its own stream test |
     | Definitions: only `HAS_SOCKLEN_T` (line 83); `Android.mk` also sets `LC_ANDROID` and `HAVE_CLOCK_GETTIME=1` | none; neither macro is referenced anywhere under `app/src/main/jni` (checked with grep), so dropping them changes nothing |
     | Debug macro: `LC_DEBUG` only when `CMAKE_BUILD_TYPE` is `Debug`, else `NDEBUG` (lines 64-75); `Android.mk` sets `LC_DEBUG` when `NDK_DEBUG=1` | Gradle passes `CMAKE_BUILD_TYPE` explicitly (decision 5); `Platform.h` lines 86-93 already define `NDEBUG` when `LC_DEBUG` is unset, so release builds match |
     | Warnings: `-Wall -Wextra -Wno-unused-parameter -Werror` (non-MSVC, line 42); with clang-cl CMake sets `MSVC`, so `/W3 /wd4100 /wd4232 /wd5105 /WX` (line 37); today's ndk-build has no `-Werror` | the parent does not strip or override them (no hidden flag removal, ADR 0007); they are `PRIVATE`, so they never reach our targets, and the submodule's `src` include is `SYSTEM PUBLIC` (line 77). Every toolchain in the matrix must build the fork cleanly: a toolchain bump PR (ADR 0005 decision 7) that makes the fork warn waits for the fix through the library ritual; our own changes in the fork meet the same warning, sanitizer and test bar on their diff (ADR 0007, ADR 0008). Its own CI is follow-up work (one issue per fork). |
     | OpenSSL: `find_package(OpenSSL 1.0.2 REQUIRED)` and the variables `OPENSSL_CRYPTO_LIBRARY`, `OPENSSL_INCLUDE_DIR` (lines 59-61), not `IMPORTED` targets | until the vcpkg swap, `cmake/android.cmake` sets `OPENSSL_ROOT_DIR`/`OPENSSL_CRYPTO_LIBRARY`/`OPENSSL_INCLUDE_DIR` to the prebuilt per-ABI files; afterwards `find_package` finds the vcpkg OpenSSL with no parent change |
     | C standard: `CMAKE_C_STANDARD 11` (line 10), i.e. `-std=gnu11`; ndk-build uses the compiler default | accepted; it shows in the `compile_commands.json` diff and is reviewed in the build-system PR |
     | Link: `Android.mk` links `-llog`, `cpufeatures`, `-Wl,--exclude-libs,ALL` and branch protection | set by the parent on the app library target (decision 10), not by the submodule |

   - The submodule tests (`tests/*/build.sh`) stay as they are; the core's CI runs them through CTest wrappers added
     in our tree. Fuzz harnesses for its parsers live in `tests/fuzz/` of this repository and build its sources
     (ADR 0007, ADR 0009).
7. Migration order (owner decisions 2026-12-06 and the orchestrated decision on the restructure scope):
   1. **Restructure PR** (ADR 0001 decision 6, ADR 0002 rule 18): moves files only; ndk-build, `Android.mk`, the
      `:pyrowave` module, both `.so` names and the four ABIs stay as they are.
   2. **32-bit ABI drop** (decision 9), its own PR.
   3. **Build-system PR**: replaces ndk-build with CMake, dissolves `:pyrowave`, moves `moonlight-common-c` to
      `third_party/`, produces the single library of decision 10 and changes the two `System.loadLibrary` calls to it.
      The prebuilt static OpenSSL (1.1.1q, `moonlight-core/openssl/include/openssl/opensslv.h`) and `libopus` archives
      are consumed unchanged, with today's flags reproduced (`-DHAS_SOCKLEN_T=1`, `LC_DEBUG` in debug,
      `-Wl,--exclude-libs,ALL`, branch protection standard, 16 KB page sizes). It is validated by: (a) `llvm-readelf`
      per ABI: the dynamic symbols exported by the new library equal the union of the JNI symbols exported by
      `libmoonlight-core.so` and `libpyrowave-shared.so` of the previous RC, and its `DT_NEEDED` set is a subset of
      their union; (b) the `compile_commands.json` diff of decision 5, reviewed line by line against the table in
      decision 6; (c) the RC installed as an upgrade over the previous RC on a real device, with a stream; (d) an
      alternated A/B (base, new, new, base, 60 s each) of FEC recovery and decode time, since compiler flags change.
   4. **NDK r30** (ADR 0005 decision 2) and **vcpkg swap** (ADR 0006 decision 7): separate PRs after 3.
8. The Qt desktop app uses `qt_add_executable` / `qt_add_qml_module` from Qt 6.12 and `find_package(Qt6 ...)` (how Qt
   is provided is ADR 0006). The core must not link Qt (ADR 0003); the CMake graph enforces it (no `Qt6::` in `core/`).
9. Android ABIs (owner decision 2026-12-06): Selene ships only 64-bit ABIs, `arm64-v8a` and `x86_64`; `armeabi-v7a`
   and `x86` are dropped, because a device that runs only 32-bit code is too weak for this client. This is a behaviour
   change, so it is a separate PR, after the restructure and before the build-system PR (decision 7). That PR removes
   the two ABIs from `splits.abi` (today `app/build.gradle` lines 159-164) and from the prebuilt directories, and
   states in its release notes that 32-bit devices no longer receive updates. Afterwards PyroWave and the core are built for
   the same two ABIs, which the single library of decision 10 needs.
10. **One native shared library per app.** Each app binary links the core exactly once: Android ships a single
    `libselene.so` (core + C facade + JNI bridge + `moonlight-common-c` + the PyroWave player); the desktop app links
    the same static libraries into its executable. No static library is linked into two shared objects of one app, so
    no global state (moonlight-common-c's process globals, core singletons) is duplicated. Apps reach the core only
    through the C facade; platform implementations (decoder, audio, input, secret store) are registered through C
    entry points `selene_register_*` taking C vtables, so no C++ interface crosses the facade (ADR 0003). The
    PyroWave sources need the API 24 NDK headers while the rest targets API 21 (Context); the build-system PR must
    show that `libselene.so` built for API 21 with the PyroWave sources still loads on an API 21-23 device (no
    unresolved symbol at load; Vulkan stays loaded at run time through volk), or that open question is decided first.

## Alternatives considered

- Keep ndk-build for Android and CMake for desktop: two descriptions of the same sources, the core could not be built
  on a host runner without the NDK, and Mull, sanitizer and coverage presets could not be shared. Rejected.
- Gradle as the top level for everything: the core and the desktop app would depend on the Android toolchain, and a PR
  touching only `core/` could not run without Gradle. Rejected.
- Bazel or Meson: Qt 6 and vcpkg integrate with CMake first; a new tool for a one-person team. Rejected.
- Keep `:pyrowave` as a separate Gradle module with its own CMake project: two CMake roots cannot share one toolchain,
  vcpkg configuration or preset, and the PyroWave player is meant to move into the core (ADR 0003). Rejected.
- Consume `moonlight-common-c` as a pre-built package: breaks the library PR ritual (library and app change together
  through a bump PR). Rejected for now.
- Keep a second source list for `moonlight-common-c` in our tree to reproduce `Android.mk` exactly: no surprises from
  its `CMakeLists.txt`, but two descriptions again and upstream additions silently missing. Rejected; the deltas are
  listed and handled in decision 6 instead.
- Strip the fork's `-Werror` in the parent (or per-target flags) to survive toolchain bumps: it would be a hidden
  warning suppression, which ADR 0007 forbids. Rejected; the fork is fixed through the ritual.
- One `-C cmake/android.cmake` initial-cache file passed by both callers: presets have no way to pass `-C`. Rejected
  in favour of the project including the file itself (decision 5), which leaves the callers nothing to diverge on.
- Two shared libraries on Android (`libmoonlight-core.so`, `libpyrowave-shared.so`, as today) with the static core
  in each: duplicated globals and a C++ ABI across `.so` files. Rejected (decision 10).
- Restructure and build-system change in one PR: one RC instead of two, but the riskiest change (new compiler flags,
  new source set) would hide inside a move. Rejected (decision 7).

## Consequences

- Positive: one description of flags and warnings; the core builds and tests on any host with CMake, a compiler and
  vcpkg; CI and developers run the same preset.
- Positive: the per-file source list for `moonlight-common-c` disappears; upstream additions to its `CMakeLists.txt`
  are picked up automatically.
- Negative: the build-system PR is delicate. Gradle `externalNativeBuild` with `splits.abi` and flavors must be
  reproduced exactly; a regression ships a broken APK. The checks in decision 7 are mandatory.
- Negative: Android build time can change (CMake configures per ABI and variant). It must be measured before and after
  and reported in the build-system PR (no number is claimed here). The shared vcpkg tree of decision 5 keeps
  dependency installs out of that per-variant cost.
- Negative: the fork's `-Werror` makes every toolchain bump wait for a fork fix when the new compiler warns there
  (three PRs: fork `develop`, fork `master`, bump).
- Negative: one library means the PyroWave code is loaded on every device, also where PyroWave is not usable; the
  load-on-API-21 check of decision 10 is mandatory.
- Negative: the root `CMakeLists.txt` and `cmake/` trigger all platforms (ADR 0002).
- Follow-up: `.github/workflows/build.yml` installs `cmake;3.22.1` and reads `ndkVersion` from `app/build.gradle` with
  grep; the restructure PR changes their paths and the build-system PR their content (owner-only area, not changed by
  this ADR). `evdev_reader` (root flavor, not published) needs a CMake target. One issue per fork for its own CI.

## Verification

- CI builds every preset of decision 3 that applies to the runner (matrix by path filter, ADR 0009).
- A CI check fails if an `Android.mk`, `Application.mk` or `jni/` source list exists outside the submodules, or if a
  workflow calls `cmake` or `ninja` with flags instead of `--preset`.
- The `.so` symbol/`DT_NEEDED` comparison of decision 7 runs on the build-system PR and is stored as a CI artifact;
  the RC upgrade-install test and the A/B numbers are recorded in the PR description.
- A CI job builds one Android variant per ABI through Gradle and through the `android-*` preset and fails on any
  difference between the normalised `compile_commands.json` files (decision 5).
- A CI check fails if an APK contains more than one Selene native library (`libselene.so`; the root-only
  `evdev_reader` executable excepted), or if any target outside the app library links `selene::core` into a shared
  library (decision 10).
- No CMake file of ours contains `-Wno-error`, `/WX-` or a `COMPILE_OPTIONS` change on a submodule target.
- `grep -rn "Qt6" core/` in CI must find nothing.

## Open questions

- Exact minimum CMake version (depends on the Qt 6.12 and vcpkg pins, ADR 0006).
- Single library vs API levels (decision 10): PyroWave's NDK Vulkan headers need API 24 while the app's minSdk is 21.
  If a `libselene.so` that contains the PyroWave sources cannot load on API 21-23, the options are raising minSdk to
  24 (ADR 0011 already asks whether to keep API 21-22) or an exception to the one-library rule for PyroWave. Decided
  before the build-system PR.
- Whether AGP lets the project replace its toolchain file was not verified; decision 5 does not rely on it (vcpkg is
  consumed through `find_package` paths on Android, not through the vcpkg toolchain).
