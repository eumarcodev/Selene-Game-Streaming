# CLAUDE.md

Guidance for Claude Code in `eumarcodev/Selene-Game-Streaming`, the Android client (Java package still `com.limelight`) paired with the Helios host
(`../Helios-Server`). Workspace-wide rules (language, bench, issue tracking) live in `../CLAUDE.md`. This file keeps only hard rules and critical commands.

## 1. Critical commands

Toolchain: JDK `C:\Users\hanre\.jdks\jbr-21.0.11` (the system `JAVA_HOME` is a JDK 25: set `JAVA_HOME` to jbr-21), NDK `27.0.12077973`.

```powershell
cmd /c "cd /d E:\projects\pessoal\network-game\Selene-Game-Streaming && E:\projects\pessoal\network-game\Selene-Game-Streaming\gradlew.bat assembleNonRoot_gameDebug"
cmd /c "cd /d E:\projects\pessoal\network-game\Selene-Game-Streaming && E:\projects\pessoal\network-game\Selene-Game-Streaming\gradlew.bat testNonRoot_gameDebugUnitTest --tests <Class>"
```

- Before unit tests: `$env:Path="C:\Users\hanre\.jdks\jbr-21.0.11\bin;C:\WINDOWS\system32;C:\WINDOWS"` (a `PATH` with spaces fails with "Could not find or load main class Files").
- Debug APKs land in `app\build\outputs\apk\nonRoot_game\debug`, one per ABI: take `app-nonRoot_game-arm64-v8a-debug.apk` by name, never "the newest file".
- In PowerShell 5.1 do not set `$ErrorActionPreference='Stop'` around Gradle: its stderr warnings become fatal.
- CI release build: `./gradlew assembleNonRoot_gameRelease -PversionName=<v> -PversionCode=<n>`; local builds default to `0.0.0-dev` / 1.
- Install: `adb` at `/e/projects/android-sdk/platform-tools/adb.exe` with `export MSYS_NO_PATHCONV=1`, Windows-style paths (`E:/...apk`) and `-s <serial>`
  when more than one device is connected. Debug package: `com.eumarcodev.selene.debug`.

## 2. Hard rules

- **IMPORTANT: no device-specific code.** The app is open source: NEVER add model/vendor checks or constants measured on the bench devices; decide from what the OS reports at runtime.
- **IMPORTANT: any flow that opens a test session must never quit an app another client is streaming** (`NvConnection` quits the running app on the host in some paths).
- **The version file is `version.txt`, never `VERSION`.** `versionCode` = commits × 10, +1 for stable (stable is built from the RC's commit).
- PyroWave 4:2:0 needs even stream sizes: keep the rounding to even.
- On Mali, GPU timestamps under-report when frames overlap: measure decode as wall-clock time per frame with the GPU saturated and the surface sized like the stream.
- After restoring a C/C++ file with `Copy-Item`, `touch` it (ndk-build skips old timestamps). Files written from PowerShell 5 must be UTF-8 **without BOM** (a BOM breaks javac).
- Branches: `feature/*` from `develop` (the default branch), PR to `develop`. **No `release/*`, `hotfix/*` or nightly.** Never commit directly to `develop`
  or `master`: the `master-develop` ruleset rejects direct pushes, force-pushes and deletion of both. Never use closing keywords (`Fixes #N`).
- Pull requests are not built in CI: build and run the unit tests locally before opening one. Test each change by hand on a real device; back performance
  claims with an alternated A/B measurement.
- Conventional Commits, one commit per logical phase, temporary debug logs out of commits. Change only what the task needs; unrelated findings become a new
  issue in `eumarcodev/Helios-Server` (component label `selene`).
- Protocol or codec changes go first to `eumarcodev/moonlight-common-c` or `eumarcodev/pyrowave`, then a separate submodule bump PR here.
- Each merge to `develop` publishes an RC; stable only through the `develop` → `master` PR. After a stable, merge the `chore: start X.Y.0` PR before the next
  merge into `develop`. Follow every run to the end before calling the work done (`.github/RELEASING.md`).
- After any stream test on a device: Back → "Quit Session" → "SIM", and restore the debug prefs. Do not force-stop mid-session.
- In adb scripts wait for the element (`uiautomator dump`) before every tap and verify the result; after ONE failed step take a screenshot and diagnose, never repeat it blindly.

## 3. Out of scope

Do not change without being asked:
- **Signing and Play publishing**: the `SELENE_KEYSTORE_FILE` signing setup, the `nonRoot_play` flavor, `play.yml` and the release workflows.
- **`master`**: it only moves through the `develop` → `master` PR.
- **Submodules** `third_party/pyrowave` and `app/src/main/jni/moonlight-core/moonlight-common-c`: never edit in place; change the fork, then bump.
- **README lineage and credits** (Moonlight, Artemis, ClassicOldSong).
- **The user's uncommitted state** in this checkout (modified `third_party/pyrowave` submodule, `.vscode/`, `local.properties`): do not commit, discard or stash it.

## 4. More context: ai-memory

Architecture map, flavors, release details and history live in ai-memory (workspace `game-streaming`, project `selene-game-streaming`):
`concepts/selene-repo-guide`, `procedures/selene-release-and-signing`, `decisions/selene-multiplatform-architecture` (ADRs in `docs/adr`), `gotchas/`;
release flow in `network-game:procedures/dev-release-workflow`.
