# ADR 0007: Language standard, code style, static analysis, warnings policy

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0003, ADR 0004, ADR 0005, ADR 0006, ADR 0008, ADR 0009

## Context

Selene today is Java (Android UI, `app/src/main/java/com/limelight/`, MediaCodec renderer of about 2.5k lines) plus
a small amount of C/C++ (`app/src/main/jni/`, `pyrowave-android/src/main/cpp/pyrowave_player.cpp`) built with
ndk-build and Gradle CMake. There is no written C++ style, no formatter, no linter and no warning policy for the
native code. The multiplatform plan (ADR 0003) moves the logic into a C++ core shared by Android, Windows and later
other platforms, so the core will be the largest body of code in the repository and must be held to one standard.

Without a decision, each contributor and each toolchain would pick its own rules, warnings would accumulate until
nobody reads them, and sanitizer or fuzzer findings would arrive late. The parsers that face the network (RTSP,
depacketizer) are exactly the code where memory-safety bugs are most costly.

Facts checked about the style guide (https://google.github.io/styleguide/cppguide.html, read 2026-12-06):

- It currently targets C++20 and says code "should not use C++23 features".
- Exceptions are not used; `std::exception_ptr` and `std::nested_exception` are banned.
- `typeid` and `dynamic_cast` are to be avoided (acceptable in unit tests, or where guaranteed to succeed).
- `<ratio>`, `<cfenv>`/`<fenv.h>` and `<filesystem>` may not be used.
- C++20 modules are not allowed; coroutines only through libraries approved by the project leads.
- Non-standard extensions are prohibited.
- Naming: lowercase file names with underscores or dashes (`.cc`/`.h`); `PascalCase` types and functions;
  `snake_case` variables and namespaces; class data members `snake_case_` with trailing underscore (struct members
  without); constants and enumerators `kName`; macros ALL_CAPS with a project prefix.
- Header guards `<PROJECT>_<PATH>_<FILE>_H_`; include order: related header, C system, C++ standard, other
  libraries, project headers, each group separated by a blank line and sorted. (The 80-column and 2-space
  formatting rules were not in the portion of the page I could read: unverified here, but they are what
  `clang-format -style=Google` implements.)

## Decision

### Language and style

1. The core and all other new C++ is written in **C++23**. This is the **single, recorded exception** to the Google
   C++ Style Guide, which otherwise applies in full. No other deviation is allowed without a new ADR.
2. Concretely, the guide means for this codebase:
   - **No C++ exceptions.** `-fno-exceptions` (clang/GCC) and no `/EHsc` for MSVC-ABI targets where the toolchain
     allows it. Fallible functions return `std::expected<T, Error>` (C++23, the reason for the exception above).
     `noexcept` is used where it reflects that failure would be fatal. Third-party code that throws (for example
     the standard library allocating) is handled at the boundary; the core is built so that an escaping exception
     is a bug. `std::exception_ptr` and `std::nested_exception` must not be used.
   - **No RTTI.** `-fno-rtti`; no `typeid`, no `dynamic_cast` (tests may use them). Use virtual methods or visitors.
   - **Banned headers:** `<filesystem>`, `<ratio>`, `<cfenv>`, `<fenv.h>`. File access goes through the platform
     layer (ADR 0003), which also owns per-OS storage.
   - **No C++ modules.** **Coroutines** only through a library approved by the owner in an ADR; no hand-written
     promise or awaitable types.
   - **No non-standard extensions** in our code (no `__attribute__` or `__declspec` outside a small, reviewed
     portability header; no VLAs; no GNU statement expressions).
   - **No platform differences in the core** (ADR 0003): no `#if`/`#ifdef` on OS, compiler or architecture in
     `core/`, except in the single tested portability header where the language forces it; per-OS code lives in
     `platform/`. This keeps the Linux-only mutation run (ADR 0005, ADR 0008) valid for every platform.
   - **Naming and layout** as the guide: `snake_case.cc`/`.h` files, `PascalCase` types and functions,
     `snake_case` variables, `member_` members, `kConstant` constants and enumerators, guards `SELENE_<PATH>_H_`,
     include order as above. C facade symbols (ADR 0003) use a `selene_` prefix, plain C names.
   - **Qt exception by inheritance:** overrides of Qt APIs (virtuals, slots, signals, `QObject` property names) keep
     Qt's names, because renaming them breaks the framework. Our own Qt-facing code otherwise follows the guide.
   - **Java and QML** are outside the guide: Java keeps the existing Android conventions (and the Java checks in
     ADR 0008); QML gets `qmllint` in CI (unverified that the exact check set is stable; chosen when ADR 0012 lands).
3. Third-party and generated code (`third_party/`, vcpkg ports, submodules, Qt-generated sources) is not
   reformatted and not linted. What counts as generated, and how it is isolated, is fixed in "Generated and
   third-party code" below; nothing else qualifies.
4. Our own changes in the forks (`eumarcodev/moonlight-common-c`, `eumarcodev/pyrowave`) are our code: the diff we
   write there must meet the same bar (warnings as errors with the flag list below, sanitizers, tests for the change),
   checked in that repository's PR. The forks' CI is follow-up work, one issue per fork (cross-ADR decision B); until
   it exists the author runs the fork's tests (`tests/{pyrowave,fec,rtsp}/build.sh` for moonlight-common-c) and pastes
   the result in the fork PR.

### Tooling (all enforced in CI, see ADR 0009 for the run-time budget)

- **`.clang-format`** at the repo root with `BasedOnStyle: Google` and `Standard: c++23` (verify the key accepts
  `c++23` on the pinned clang-format version when the file is added; `Latest` is the fallback). CI runs
  `clang-format --dry-run --Werror` on changed files; the formatting is never a review topic.
- **`cpplint`** (the guide's own checker) on changed C++ files, with a `CPPLINT.cfg` that sets the repo root and header
  guard prefix. Only filters that are provably wrong for C++23 constructs may be switched off, each with a written
  reason in `CPPLINT.cfg` (same rule as the warnings policy below).
- **`clang-tidy`** with `WarningsAsErrors: '*'` and a `.clang-tidy` whose check set starts as
  `bugprone-*`, `cert-*`, `clang-analyzer-*`, `concurrency-*`, `cppcoreguidelines-*` (subset),
  `google-*`, `misc-*`, `modernize-*`, `performance-*`, `portability-*`, `readability-*`. Checks that conflict with
  the Google guide or with this ADR (for example `google-readability-todo` format, `modernize-use-trailing-return-type`,
  `cppcoreguidelines-pro-bounds-pointer-arithmetic` in the C facade) are removed by name in `.clang-tidy`, each with a
  comment giving the reason. `HeaderFilterRegex` covers our headers only. The check list is finalised in the PR that
  adds the file, by running it over the core and recording what was excluded and why.
- **Compiler warnings** (all warnings are errors, see the policy below), set once in a CMake function that every
  target of ours must use (ADR 0004):
  - **clang (NDK, Apple clang, Linux) and GCC:** `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
    -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wnull-dereference -Wdouble-promotion -Wformat=2
    -Wimplicit-fallthrough -Wcast-align -Wunused -Werror`, plus `-fno-exceptions -fno-rtti`.
    The clang reference page confirms `-Wall`, `-Wextra`-family and `-Wconversion`; the others are long-standing flags
    in both compilers, but each must be confirmed against the pinned compilers when the function is written, and any
    flag a compiler does not know is fixed, not dropped silently (`-Wunknown-warning-option` is itself an error).
    GCC-only additions: `-Wuseless-cast -Wduplicated-cond -Wlogical-op`. Clang-only additions:
    `-Wthread-safety` (with Abseil-style annotations where we have shared state).
  - **clang-cl (Windows):** `/W4 /WX /permissive- /GR-`, without any `/EH` option (exceptions stay disabled). To
    keep one flag list, the clang-only flags above are also passed to clang-cl (clang-cl accepts clang `-W` flags
    through `/clang:`; the exact spelling per flag is unverified and is confirmed on the pinned clang-cl when the
    CMake warning function is written).
- **Sanitizers** (ADR 0009 puts them on Linux, where all are supported): **ASan + UBSan** on the full core test suite
  for every PR touching `core/`, `third_party/` or `cmake/`; **TSan** on the targets that use threads (session,
  network, metrics queues), as a separate Linux job that runs in PR CI in parallel with the others whenever the core
  changes (owner decision 2026-12-06; job in ADR 0009), because TSan cannot be combined with ASan. UBSan runs with
  `-fno-sanitize-recover=all` so a finding fails the test. Sanitizers instrument the code that runs in our tests,
  including the submodule sources we compile (moonlight-common-c, enet, the PyroWave player), so a finding in them is
  fixed in the fork (library ritual, ADR 0001) and bumped, never suppressed. The only allowed suppression file is
  `cmake/sanitizers/tsan-thirdparty.supp`, for races reported inside **uninstrumented prebuilt** libraries (vcpkg
  binaries, the system C library, GPU drivers) where TSan cannot see the synchronisation: every entry names a library
  object (`called_from_lib:` or a function inside that library), never a function or file of ours or of the
  submodules we build, and carries a written justification reviewed like a warning exception. There is no ASan or
  UBSan suppression file; vcpkg dependencies that trip ASan/UBSan are rebuilt instrumented through a custom
  sanitizer triplet (ADR 0006) instead.
- **Fuzzing** (cross-ADR decision B): the RTSP parser and the depacketizer are C code in the moonlight-common-c
  submodule (`src/RtspParser.c`, `src/VideoDepacketizer.c`, `src/RtpVideoQueue.c`), with process globals, not core
  code. The harnesses therefore live in Selene under `tests/fuzz/` (one directory per target, with its seed corpus
  in `tests/fuzz/<target>/corpus/`, small files only; real captures are trimmed and contain no user data). They are
  built from the submodule sources with libFuzzer + ASan/UBSan (`-fsanitize=fuzzer,address,undefined`), compile the
  needed `.c` files directly (reaching internal functions through the submodule's own internal headers, e.g.
  `src/Limelight-internal.h`) and reset the library's globals between inputs. They run in Selene's PR CI when the
  submodule pointer or `tests/fuzz/**` changes: first each target over its corpus as a regression, then fuzzing for a
  fixed time per target (ADR 0009). A crash is fixed in `eumarcodev/moonlight-common-c` (PR to its `develop`, then
  `develop` -> `master`), then a bump PR here adds the crashing input to the corpus. The core's own parsers (host XML
  of ADR 0003, config JSON of ADR 0011) get harnesses under `tests/fuzz/` too; those take a byte span and return
  `std::expected`, with no I/O inside.

### Warnings policy (owner's rule, verbatim in intent)

- **Warnings are errors.** `-Werror` and `/WX` are on for every target we own, in every configuration, locally and
  in CI. clang-tidy findings are errors too.
- A warning may stay only with an **excellent written justification**, **reviewed** by the owner, recorded **next to
  the code** and **in the PR description**. "Noisy", "false positive without analysis", "legacy" and "third party
  needs it" are not justifications. The justification states why the code is correct, why the warning cannot be
  removed by changing the code, and what would make it removable.
- We **must not** look for ways to disable warnings: no lowering of warning levels, no `-Wno-*` flags, no
  `#pragma ... diagnostic ignored/disable`, no `[[gnu::...]]`/`__attribute__` used to silence, no `// NOLINT`
  without the written justification, no hidden flags in presets, environment variables, IDE settings or per-target
  overrides. A reviewer must reject any such change that lacks the written justification.
- Where an exception is granted, it is the narrowest possible (one line or one declaration), carries the
  justification comment on the same spot, and is listed in `docs/quality/accepted-warnings.md` (to be created with the
  first exception) so the owner can audit them all in one place.
- **Third-party code isolation without weakening ours:** dependencies from vcpkg and submodules are consumed as
  `SYSTEM` includes (`target_include_directories(... SYSTEM ...)`, `-isystem`, `/external:I`) so that warnings from
  *their headers* are not reported against us, and our warning function is simply not applied to the targets we do
  not own (they build with their own flags). This is a statement about code we did not write. **It is not a loophole:**
  our own headers and sources must never be marked `SYSTEM`, placed under `third_party/`, or excluded from the warning
  function; a reviewer must reject any change that moves our code to make a warning disappear. The warning function
  and the `SYSTEM` rule live in one reviewed CMake module (ADR 0004).
### Generated and third-party code

This is the complete rule; anything not listed here is our code and gets the full flag list.

- **Qt-generated sources** (`moc_*.cpp`, `qmlcachegen` output, `qmltyperegistrations`, `rcc` resources, and any
  other file CMake's Qt integration writes into the build directory) are compiled in a separate CMake object library
  per app target, created by one function in the reviewed warnings module (ADR 0004), which applies the Qt-required
  flags but not our warning function. The function picks files by **location**: only files under
  `${CMAKE_CURRENT_BINARY_DIR}` that Qt's tools generated. A file under `apps/`, `core/` or `platform/` can never be
  placed in that library.
- **Why it is not a loophole:** generated files are rewritten on every build, so a warning there cannot be fixed in
  them; the fix belongs in our source that generated it (a `Q_OBJECT` class, a QML file), and those sources stay
  under the full flag list and clang-tidy (`HeaderFilterRegex` covers our headers, which moc output includes). The
  headers that `moc` output includes are ours and warn in our own translation units first. A CI check lists the
  object library's sources and fails if any path is outside the build directory.
- **Third-party sources we compile** (moonlight-common-c, enet, PyroWave, Granite parts) keep their own flags (they
  are separate CMake targets) and are included through `SYSTEM`; third-party code reached through vcpkg is prebuilt
  and only its headers are seen (`SYSTEM`). A third-party source is not edited in place to silence a warning: the
  change goes to the fork (ADR 0001). Our changes in the forks meet our bar (Language and style, item 4).
- **RTTI and exceptions vs Qt headers:** `apps/desktop` code is compiled with `-fno-rtti` and exceptions off where
  Qt's headers allow it; if a Qt header requires RTTI or exceptions on, only the generated-sources library and the
  thinnest possible Qt-facing translation units get them, listed in the warnings module with the reason, and our
  code there still must not throw, catch or use `dynamic_cast`/`typeid` (open question, settled in the vertical
  slice).

- Existing Java/C code outside the new core is not retro-fitted by this ADR; the existing `app/src/main/jni` code stays
  as it is until it moves to the core, and files that move must be warning-clean on arrival.

## Alternatives considered

- **C++20 only, to follow the guide literally:** rejected. `std::expected` is the guide-compatible replacement for
  exceptions and needs C++23; this is the one exception the owner accepted.
- **C++ exceptions and RTTI allowed:** rejected. They enlarge binaries, complicate the C facade and the JNI boundary,
  and the guide's reasoning applies even more to a library used from several languages.
- **A bespoke style or LLVM/Mozilla style:** rejected. A widely documented guide with an official checker (cpplint) and
  a built-in clang-format preset costs the least to maintain.
- **`-Wall -Wextra` only, or warnings as non-fatal with a baseline:** rejected by the owner. Non-fatal warnings
  erode; a baseline file is a hidden suppression list.
- **Suppress third-party warnings with `-Wno-*` per target:** rejected in favour of `SYSTEM` includes, which affect
  only headers we do not own.
- **No fuzzing, rely on unit tests:** rejected. Network-facing parsers need adversarial input; libFuzzer is built into
  clang, which is already the primary compiler (ADR 0005).

## Consequences

- Positive: one style, one flag list, no warning debt; memory bugs in parsers found before release; reviewers stop
  discussing format.
- Negative: stricter than most Android/Qt projects; third-party headers that do not compile warning-clean through
  `SYSTEM` may still need a wrapper; `-fno-exceptions` limits some libraries (checked per dependency in ADR 0006).
  Fuzzing and sanitizers add CI time (estimated in ADR 0009).
- Follow-up: add `.clang-format`, `.clang-tidy`, `CPPLINT.cfg`, the CMake warning module and the fuzz targets in the
  restructure and core vertical-slice PRs; write `docs/quality/accepted-warnings.md` when the first exception appears.
- Requires Clang on every platform (ADR 0005): Mull runs only on the Linux host build, with a host Clang matching
  Mull's LLVM major (ADR 0005, ADR 0008); the current NDK `27.0.12077973` ships Clang 18 and is raised to r30 in its
  own PR (ADR 0005).

## Verification

- CI jobs: clang-format check, cpplint, clang-tidy (errors), build with the full flag list on clang, GCC and clang-cl,
  ASan/UBSan (and TSan) test jobs, fuzz regression plus time-boxed fuzzing.
- A CI grep step fails the build on `-Wno-`, `#pragma .*diagnostic`, `NOLINT` without a following justification
  marker, and on any `SYSTEM` use for paths under `core/`, `platform/`, `apps/`.
- CI checks: the Qt generated-sources object library contains only build-directory files; the only sanitizer
  suppression file is `cmake/sanitizers/tsan-thirdparty.supp` and each entry names a prebuilt third-party library and
  has a justification comment; fuzz harnesses exist under `tests/fuzz/` for the RTSP parser and the depacketizer.
- Fork PRs (moonlight-common-c, pyrowave) carry the build and test output of the changed code until each fork has its
  own CI (follow-up issues).
- Review checklist item: "no new warning exceptions, or exception justified in code, PR and the accepted-warnings
  list".
- Metric: number of accepted-warning entries (target 0, tracked over time).

## Open questions

- Exact clang-tidy check set and the exact flag spellings for clang-cl: settled when the files are added (see above).
- Mixed `-fno-exceptions` and Qt: Qt builds with exceptions on by default; the desktop UI target links Qt, so the rule
  applies to the core and to our code, and the Qt-facing layer must not let exceptions cross the core boundary.
  Needs confirmation in the vertical-slice PR.
- Does vcpkg's libcurl/OpenSSL stay warning-free through `SYSTEM` includes on all three compilers? Checked in ADR 0006's
  baseline PR.
- Whether Qt's headers compile with `-fno-rtti` and exceptions off for our `apps/desktop` targets (see "Generated
  and third-party code"): confirmed in the vertical-slice PR.
- Cost of `-Wthread-safety`: it needs an annotated mutex wrapper (libstdc++'s `std::mutex` is not annotated, from
  general knowledge, unverified) and attribute macros in the portability header; written with the first shared state.
- With clang-cl, `-Wall` maps to clang's `-Weverything` (from general knowledge, unverified); the clang-cl flag list
  must therefore be built from `/W4` plus the explicit `-W` flags above, not from `-Wall`.
