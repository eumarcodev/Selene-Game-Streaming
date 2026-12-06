# ADR 0014: Desktop platform stack: decode, audio, input, discovery, logging

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0003, ADR 0005, ADR 0006, ADR 0007, ADR 0010, ADR 0011, ADR 0012, ADR 0013

## Context

ADR 0003 puts protocol, pairing and config in a Qt-free core and leaves "decoder, audio, input, secret store" to the
platform layer, registered through C vtables (`selene_register_*`). ADR 0012 decides the stream window. Neither says
which libraries do the platform work on the desktop, and the independent review found these gaps before any desktop
code can be written. What Android does today (read from the repository):

- Video: `binding/video/MediaCodecDecoderRenderer.java` (2566 lines) drives the OS decoder; PyroWave decodes in
  Vulkan compute (`pyrowave-android/src/main/cpp/pyrowave_player.cpp`).
- Audio: Opus is decoded in native code with a prebuilt libopus (`app/src/main/jni/moonlight-core/libopus/`,
  `Android.mk` line 58; `callbacks.c` calls `opus_multistream_decoder_create` / `opus_multistream_decode`, lines
  214 and 259) and played with `AudioTrack` (`binding/audio/AndroidAudioRenderer.java`, 309 lines).
- Input: `binding/input/` (controller handler, keyboard translator, evdev capture, touch, virtual controller), with
  controller tables taken from SDL (`jni/moonlight-core/controller_list.h`, `minisdl.c`).
- Discovery: DNS-SD browse of `_nvstream._tcp` (`nvstream/mdns/JmDNSDiscoveryAgent.java` line 23) with jmDNS 3.6.2
  (`app/build.gradle` line 178) before Android 14 and `NsdManager` from Android 14 on
  (`discovery/DiscoveryService.java` lines 58-71). Wake-on-LAN: `nvstream/wol/WakeOnLanSender.java` (149 lines,
  UDP `DatagramSocket`).
- Settings: `androidx.preference` screens write the default `SharedPreferences` directly (9 files call
  `getDefaultSharedPreferences`); `EditProfileActivity.java` line 196 already routes a settings screen through an
  `androidx.preference.PreferenceDataStore` subclass (`InMemoryPreferenceDataStore`) for profiles.
- Logging: `LimeLog.java` wraps `java.util.logging`; there is no crash reporting library in `app/build.gradle`.

External facts checked on 2026-12-06 (sources named; anything else is marked):

- FFmpeg defines hardware device types `AV_HWDEVICE_TYPE_D3D11VA`, `VAAPI` and `VULKAN` (ffmpeg.org doxygen,
  `hwcontext.h`). Its Changelog lists "Vulkan decode hwaccel, supporting H264, HEVC and AV1" under version 6.1. The
  DXVA2/D3D11VA mode table in `libavcodec/dxva2.c` covers H.264, HEVC and AV1 (per-API support not re-checked).
  FFmpeg is LGPL-2.1-or-later unless built with `--enable-gpl` (ffmpeg.org/legal.html).
- SDL 3.2.0 is the first stable SDL3 release (January 2025, libsdl.org announcement), licence zlib. Its gamepad
  (`SDL_Gamepad`, rumble) and audio-stream APIs are from general knowledge (wiki pages not fetched; unverified).
- `DnsServiceBrowse` / `DnsServiceResolve` (windns.h) exist from Windows 10, desktop apps (Microsoft Learn).
  `mjansson/mdns` is a public-domain single-header C library (GitHub). The Avahi client API is from general knowledge.
- libcurl: `CURLSSLOPT_NATIVE_CA` makes curl with OpenSSL use the Windows CA store, Windows only, since 7.71.0;
  `CURLOPT_CAINFO_BLOB` exists since 7.77.0 (curl.se option pages).
- Qt 6.12 supported platforms (doc.qt.io/qt-6/supported-platforms.html): Linux reference platforms RHEL 9.6/10.0,
  openSUSE 16.0, SLES 15 SP6, Ubuntu 22.04/24.04, Debian 11.6/12; the page says binary packages link against glibc
  2.34 but also that the online-installer binaries are built on Ubuntu 24.04 (glibc 2.39). The two statements differ;
  which applies to the `aqtinstall` packages of ADR 0006 must be checked.
- Windows `VERSIONINFO`: `FILEVERSION` is four 16-bit integers (Microsoft Learn, VERSIONINFO resource).

## Decision

### 1. Video decode on desktop

- Hardware decode goes through **FFmpeg's libavcodec** with hwaccel: **D3D11VA** on Windows; on Linux **VA-API**, with
  **Vulkan video** decode (FFmpeg >= 6.1) as the second path where the driver exposes it. The decoded frame stays on
  the GPU and is handed to the presenter of ADR 0012 (D3D11 texture into the D3D11 swapchain on Windows; on Linux a
  Vulkan image, either native from Vulkan video or a VA-API surface imported into Vulkan through DMA-BUF, unverified
  until the spike below).
- **Software fallback:** libavcodec's own H.264/HEVC decoders, used when no hwaccel initialises (probe at session
  start from what the OS and driver report, never by GPU model); the app tells the user it is decoding in software.
- **Codec scope:** the core vertical slice is H.264 and HEVC, 8-bit SDR. AV1, 10-bit and HDR are later work, each
  with its own A/B and acceptance (ADR 0013).
- FFmpeg is built LGPL-only (no `--enable-gpl`, no non-free parts) with only the needed decoders, parsers and
  hwaccels enabled, from the vcpkg manifest (ADR 0006; the exact port feature names are unverified and fixed in the
  PR that adds it). The decoder is a platform service: `platform/windows` and `platform/linux` fill the decoder
  vtable (ADR 0003) with an FFmpeg-based implementation; FFmpeg never appears in `core/`.
- PyroWave stays the core player of ADR 0003 (Vulkan); it is an optional core component, built only where Vulkan
  exists (not on Switch, which has no Vulkan, owner decision 2026-12-06); that is a build-time component choice, not
  an `#ifdef` in core sources.

### 2. Audio

- Opus decode moves into the core with **libopus** (the library Android already uses, now from vcpkg, ADR 0006): the
  core receives Opus packets from moonlight-common-c and hands PCM to the platform audio service.
- Desktop output uses **SDL3 audio** (one API over WASAPI on Windows and PipeWire/PulseAudio on Linux, from general
  knowledge). Android keeps `AudioTrack` behind the same audio vtable.

### 3. Input

- **Gamepads: SDL3** (`SDL_Gamepad`, rumble, the SDL controller database Android already borrows from). SDL3 is
  initialised only for gamepad, haptics and audio; it owns no window (the stream window is Qt's, ADR 0012).
- **Keyboard and mouse:** from the Qt stream window's events, translated in `apps/desktop` to the core's input calls.
  Relative mouse capture (pointer lock) is OS-specific (Windows raw input / cursor clipping; Wayland pointer
  constraints and relative-pointer protocols, from general knowledge) and lives in `platform/<os>`; the vertical-slice
  spike (ADR 0012 decision 9) must show it working on Windows, X11 and Wayland.

### 4. Host discovery and Wake-on-LAN

- Discovery is a platform service (`selene_register_discovery`) that reports `_nvstream._tcp` services (name,
  addresses, port) to the core, with OS-native backends: Android keeps today's agents (jmDNS before 14, `NsdManager`
  from 14 on); Windows uses `DnsServiceBrowse` / `DnsServiceResolve`; Linux uses Avahi through `avahi-client`. If
  the backend is missing (no Avahi daemon), discovery reports "unavailable" and the user adds the host by address,
  which every platform always offers.
- Host polling and the busy/online state machine are core logic (ADR 0003).
- Wake-on-LAN: the core builds the magic packet; a small platform network service sends the UDP broadcasts (the
  core includes no socket headers, ADR 0003).

### 5. CA trust store for libcurl

- The core's curl handles talk only to Helios hosts, with the exact-certificate pin of ADR 0003; they load **no CA
  store**.
- The only public-CA request planned, the desktop update check (ADR 0010 decision 12), is done in `apps/desktop` with
  Qt Network, which uses the TLS backend and trust store Qt is configured with on each OS (from general knowledge;
  confirmed in the PR that adds the check). The core is not involved.
- If the core ever needs a public endpoint, it must use the OS store: `CURLSSLOPT_NATIVE_CA` on Windows; on Linux a
  CA file path found at run time by `platform/linux` among the distribution locations and passed as `CURLOPT_CAINFO`;
  on Android the system CA directory supplied by the platform (location to be verified then). A CA bundle copied into
  the repository or the package is not allowed (it goes stale).

### 6. Logging, diagnostics and crash symbols

- The core logs only through a facade log callback (level, component, message, English). It writes no files.
- Apps write a size-capped rotating log: Windows `%LOCALAPPDATA%\Selene\logs`, Linux `$XDG_STATE_HOME/selene/logs`
  (default `~/.local/state/selene/logs`), Android the app's private files plus logcat as today.
- Redaction is enforced at the core's log formatter: never the private key, certificates, PIN, AES keys or pairing
  secrets; the `uniqueid` is truncated. A gtest checks that pairing and session logs contain none of these.
- **Local diagnostic report** (the owner's preferred idea, no telemetry): a menu action writes a ZIP the user can
  attach to an issue by hand: logs, app and core API versions, OS, GPU and decoder capabilities, the config without
  the identity and host pins. Nothing is uploaded.
- **Crash dumps:** on Windows a minidump is written to `%LOCALAPPDATA%\Selene\crashes` (`MiniDumpWriteDump` from an
  unhandled-exception filter, from general knowledge) and the diagnostic report includes the newest one; on Linux the
  system's core-dump handling is used. Nothing is sent automatically.
- **Symbols:** every desktop release publishes its symbols as a separate asset, `Selene-<version>-symbols-windows.zip`
  (PDB) and `Selene-<version>-symbols-linux.tar.xz` (split debug info), kept with the release forever; shipped
  binaries are stripped. Android keeps its native debug symbols upload to Play (ADR 0010).

### 7. Linux baseline for the AppImage

- One C++ standard library on Linux: **libstdc++**, for every Linux job including the clang ones, because the
  official Qt binaries are built with GCC and libstdc++ (from general knowledge; to confirm on the Qt page). The vcpkg
  `x64-linux` dependencies are built against the same standard library.
- The AppImage is built on the **oldest Ubuntu LTS runner image on which the pinned Qt binaries run**, and its glibc is
  the published floor. Target: Ubuntu 22.04 (glibc 2.35, from general knowledge); if the `aqtinstall` Qt packages need
  glibc 2.39 (Qt's page above), the image is Ubuntu 24.04 and the floor is 2.39. The README and release notes state
  the floor and the distributions it implies.
- libstdc++: if the build needs a newer libstdc++ than the floor distribution ships (C++23 `std::expected` needs a
  recent one), the AppImage bundles it; decided and documented in the PR that adds the AppImage.

### 8. Windows file version

- Every Windows executable, DLL of ours and the installer carry a `VERSIONINFO` resource. `FILEVERSION` and
  `PRODUCTVERSION` are `X,Y,Z,N` where `N` is the RC number for `vX.Y.Z-rc.N` (1 to 65534) and `65535` for the stable
  `vX.Y.Z`; local builds are `0,0,0,0`. Then `1.20.0-rc.1 < 1.20.0-rc.2 < 1.20.0 < 1.21.0-rc.1` compare correctly as
  four numbers. The string fields carry the full version text from `version.txt` and the tag.
- The installer refuses a downgrade by this number unless the user confirms it.
- Windows ARM64 is not built (no acceptance hardware, ADR 0013).

### 9. Android settings bridge

- When config moves to the core (ADR 0011), the `androidx.preference` screens keep their layouts and switch storage
  to a `PreferenceDataStore` subclass (`CoreSettingsDataStore`) that maps each preference key to the core's typed
  get/set facade calls (registry keys of ADR 0011), set on each settings fragment's `PreferenceManager`. The existing
  `InMemoryPreferenceDataStore` (`EditProfileActivity.java` line 196) is the precedent and is replaced by the same
  bridge pointed at a profile.
- Code that reads settings directly (the 9 files calling `getDefaultSharedPreferences`, and the 2 using
  `OnSharedPreferenceChangeListener`) moves to the facade and its change callback in the same module move.
- This is real work counted in the Android move (ADR 0003 order of work), one settings screen at a time, each with
  the shared fixture vectors of ADR 0008.

## Alternatives considered

- **Decode: own parser + D3D11 Video / VA-API directly.** Rejected: the bitstream parsing, reference-frame management
  and error concealment are what libavcodec already does and tests; doing it per API is months of work.
- **Decode: Media Foundation (Windows) and GStreamer (Linux).** Rejected: two different frameworks with their own
  pipelines and buffering; less control over latency and over the output texture; GStreamer adds a large runtime.
- **Decode: vendor SDKs (NVDEC, AMF, oneVPL).** Rejected: vendor-specific code paths, against the generic-code rule;
  D3D11VA, VA-API and Vulkan video reach the same hardware through the OS.
- **Decode: Vulkan video only.** Rejected for now: driver support varies, so it is the second Linux path, not the only
  one; Windows uses D3D11VA because the presenter there is D3D11 (ADR 0012).
- **Audio: Qt Multimedia `QAudioSink`.** Rejected: platform code must not depend on Qt (ADR 0003). **miniaudio**:
  viable (single file); not chosen because SDL3 is already needed for gamepads. **Raw WASAPI + PipeWire**: two
  backends to own for no gain.
- **Input: Qt for gamepads.** Rejected: Qt 6 has no gamepad module (Qt Gamepad was not ported, from general
  knowledge). **Windows GameInput/XInput + Linux evdev directly:** rejected, per-OS controller mapping that SDL3
  already maintains.
- **Discovery: one portable mDNS implementation in the core (`mjansson/mdns`).** Rejected as the default: it needs
  multicast sockets per interface (OS-specific) and competes with the system responder on port 5353 (Avahi, Windows
  DNS client); kept as the fallback if a native backend proves unreliable. **jmDNS on desktop:** Java only.
- **CA bundle shipped with the app (curl's `cacert.pem`).** Rejected: stale roots and an update duty per release.
- **Crash reporting service (Sentry, Crashpad upload server).** Rejected until the LGPD review (owner decision).
- **Linux: build on the newest Ubuntu.** Rejected: raises the glibc floor and excludes older LTS users silently.
- **Windows version from the commit count (`commits x 10`, like Android).** Rejected: a 16-bit field overflows at
  6553 commits; today's count is 3917 (`v1.19.0`).

## Consequences

- Positive: each gap has one named library and owner layer; Android and desktop share the core's Opus, discovery
  state machine and logging rules.
- Negative: FFmpeg, SDL3 and libopus join the vcpkg manifest (build time and licence entries, ADR 0006); FFmpeg's
  build for three triplets is the largest new dependency (cold-build time not measured).
- Negative: Linux depends on Avahi for discovery and on the glibc floor; Linux stays "not tested on hardware"
  (ADR 0013).
- Cost / follow-up: the decode, audio and input parts of the vertical slice; a DMA-BUF import spike on Linux; the
  `CoreSettingsDataStore` bridge per settings screen; the diagnostic report action; the symbols assets in the release
  workflows (owner-only area, described here, changed later).

## Verification

- CI: `core/` contains no FFmpeg, SDL, Avahi, windns or socket includes (include check of ADR 0003); the licence check
  of ADR 0006 lists FFmpeg as LGPL and fails if its build enables GPL or non-free parts.
- gtest: the log formatter redacts keys, PIN, certificates and secrets; WoL packet bytes; discovery records parsed into
  hosts with several addresses.
- Release check: symbols assets exist for each desktop platform; Windows files have a `FILEVERSION` matching the tag
  by the mapping above; the AppImage's required glibc (highest `GLIBC_` symbol version) does not exceed the published
  floor.
- Manual acceptance (ADR 0013): hardware decode is active (logged decoder path), audio plays, a gamepad with rumble
  and keyboard/mouse with pointer capture work, the host is discovered without typing its address.

## Open questions

- Which glibc floor the `aqtinstall` Qt 6.12 packages actually require (Qt's page gives 2.34 and 2.39).
- VA-API to Vulkan DMA-BUF import versus Vulkan video only on Linux: decided by the vertical-slice spike.
- Whether SDL3 audio meets the latency of today's Android path on the desktop (A/B in the vertical slice).
