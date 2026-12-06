# ADR 0003: Qt-free core, C facade, HTTP/TLS/crypto

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0001, ADR 0004, ADR 0005, ADR 0006, ADR 0007, ADR 0008, ADR 0009, ADR 0011, ADR 0012, ADR 0014

## Context

Selene is today a single Android app. All client logic lives in Java inside `app/src/main/java/com/limelight`,
next to Android UI code, and the only native code is the protocol bridge and the PyroWave player:

- Host queries and pairing: `nvstream/http/NvHTTP.java` (956 lines) and `nvstream/http/PairingManager.java`
  (356 lines). NvHTTP uses OkHttp with a custom `X509KeyManager` (client certificate) and `X509TrustManager`
  (lines 115-175): it first tries the platform trust store, then accepts a single self-signed certificate only if it
  is byte-equal to the pinned `serverCert`, and its `HostnameVerifier` accepts any hostname for that pinned
  certificate. Responses are XML, read with `XmlPullParser` by tag name (`getXmlString`, `getXmlArray`, lines 241-316).
- Pairing (`PairingManager.pair`, lines 187-316) needs: SHA-1 (host generation < 7) or SHA-256 hashing, AES-128 in
  raw ECB block mode with zero padding (`performBlockCipher`, BouncyCastle `AESLightEngine`), `SHA256withRSA`
  signing and verification (`SHA256withECDSA` accepted for verification), X.509 DER parsing of the host certificate,
  and a cryptographic RNG.
- Client identity: `binding/crypto/AndroidCryptoProvider.java` (259 lines) generates an RSA-2048 key and a
  self-signed X.509 certificate (SHA256withRSA, CN `NVIDIA GameStream Client`, 20-year validity) with BouncyCastle
  and writes `client.crt` (PEM with LF line endings, which the host requires) and `client.key` as plain files in
  `getFilesDir()` (lines 59-62, 160-175). Storage is the subject of ADR 0011.
- Protocol: `nvstream/NvConnection.java` (639) and `nvstream/jni/MoonBridge.java` (495) drive moonlight-common-c
  through `app/src/main/jni/moonlight-core/simplejni.c` (307) and `callbacks.c` (519). `callbacks.c` keeps a global
  `JavaVM`, a `pthread_key_t` to detach threads and about 20 global `jmethodID`s (lines 16-40, 82-110).
  moonlight-common-c links a prebuilt OpenSSL 1.1.1q (`moonlight-core/openssl/include/openssl/opensslv.h`), built
  by `moonlight-core/build-openssl.sh`; OpenSSL 1.1.1 reached end of life on 2023-09-11 (endoflife.date/openssl).
- moonlight-common-c holds process-global state: `src/Limelight-internal.h` declares 30 `extern` globals and
  `src/Connection.c` keeps the stage and termination callback in `static` variables. `LiStartConnection` /
  `LiStopConnection` (`src/Limelight.h` lines 553-558) take no session handle; connection-listener callbacks
  (e.g. `ConnListenerStageStarting`, line 387) carry no context pointer. Only one session per process is possible.
  `src/PlatformCrypto.c` already builds against either OpenSSL or mbedTLS (`USE_MBEDTLS`).
- PyroWave: `pyrowave-android/src/main/cpp/pyrowave_player.cpp` (1424 lines) mixes codec orchestration with
  Android specifics (`ANativeWindow`, `vkCreateAndroidSurfaceKHR` at line 553, `ANativeWindow_setFrameRate` via
  `dlsym` at line 248, a debug system property at line 540) and exports JNI symbols directly (lines 1270-1400).
- Pure logic that is not tied to Android: `preferences/AutoSetup.java` (214), `binding/video/PyroWaveBudgetController.java`
  (116), `binding/video/PresentRegularity.java` (38), bitrate selection (`preferences/PyroWaveBitrate.java`),
  profiles and settings (`profiles/`, `preferences/PreferenceConfiguration.java`, 1087).

The owner decided (2026-12-06) to build a multiplatform client: a C++23 core with no Qt types behind a stable C
facade, desktop UI in QML (ADR 0012), Android keeping its native UI and moving logic to the core module by module.
Without a written boundary, logic leaks into the Qt app or the JNI glue, the Google C++ style rules (no exceptions,
no RTTI, no `<filesystem>`, ADR 0007) are applied inconsistently at the API edge, and each app re-implements
pairing and TLS.

## Decision

### Layering and dependency directions

The monorepo (ADR 0001) has three layers plus third-party code:

| Layer | Path | Contents | May depend on |
|---|---|---|---|
| core | `core/` | C++23 logic, no OS or UI headers; public C facade in `core/include/selene/*.h`, including the C service tables (`selene_*_vtable`) through which platform services are registered | C++ standard library (minus the banned headers), `third_party/` libraries listed in the ADR 0006 manifest |
| platform | `platform/<os>/` | Implementations of the core services for one OS: video decoders (ADR 0014; MediaCodec in Java), audio, input, Vulkan surface creation, key store and file locations (ADR 0011) | the C facade (vtable types and `selene_register_*`), OS SDKs |
| apps | `apps/android`, `apps/desktop`, later `apps/ios`, `apps/switch` | UI, navigation, OS integration, language bindings (JNI, Swift) | C facade; platform code of their own OS |

Rules:

- `core` must not include OS headers (`<windows.h>`, `<jni.h>`, `<android/*>`, Apple frameworks), Qt headers, or
  anything under `platform/` or `apps/`. Every OS service the core needs (decoder, audio, input, secret store, file
  access, surface) is described by a C vtable in the facade; platform code fills one and registers it.
- **One native shared library per app** (cross-ADR decision A, also in ADR 0004). The core is a static library
  linked exactly once into each app binary, together with moonlight-common-c, the PyroWave player and that OS's
  platform code. On Android this is a single `libselene.so` (core + JNI bridge + moonlight-common-c + PyroWave
  player); on desktop the core is linked into the executable. No core or moonlight-common-c global may exist in two
  binaries of one process.
- **Platform services are registered through C entry points only.** Each service has a vtable struct plus
  `void* user_data` and a registration function, e.g. `selene_register_decoder(selene_client*, const
  selene_decoder_vtable*, void* user_data)`, `selene_register_audio_renderer`, `selene_register_input_source`,
  `selene_register_secret_store` (ADR 0011). Vtables start with `uint32_t struct_size` so they can grow (ADR 0011
  versioning). No C++ SPI crosses the facade: a C++ platform implementation (D3D11VA, VA-API) fills the same C
  vtable as Java or Swift code does, so there is one binding mechanism, not two. Inside `core/` a vtable is wrapped
  once in an internal C++ adapter; that adapter is not a public type.
- The core must have no platform differences: the same `core/` sources must compile and behave identically on every
  platform and compiler. `core/` must not contain `#if`/`#ifdef` on the OS, the compiler or the architecture; the only
  exception is one portability header (e.g. `core/src/base/portability.h`), allowed only where the language forces
  it, and covered by tests on every platform. Everything that differs per OS lives in `platform/`. This is the
  condition under which mutation testing runs only on the Linux host build (owner decision 2026-12-06; ADR 0005,
  ADR 0008), and CI builds and tests the same core sources on every platform so a divergence is caught (ADR 0009).
- `platform` must not depend on `apps` nor on Qt. Platform code reaches the core only through the facade headers
  `selene/*.h`, never through core internals.
- Apps must use the C facade only. The desktop app is C++ but still includes only `selene/*.h`; this keeps Qt types
  out of the core and makes the facade the single tested contract for every app.
- Java (MediaCodec, Keystore) and Swift implementations go through a thin C shim in the app's binding layer (JNI or
  Swift C interop) that fills the same vtable; the shim lives in `apps/<os>` or `platform/<os>` and is linked into the
  one library of that app.
- The PyroWave player becomes core code behind a surface abstraction: the platform supplies a `VkSurfaceKHR`
  factory and an optional frame-rate hint; the core owns decode, swapchain and present pacing. Debug overrides
  (today a system property) become config keys, not OS calls in the core.

### Component map

| Today | Target layer | Notes |
|---|---|---|
| `nvstream/http/NvHTTP.java`, `ComputerDetails.java`, `NvApp.java`, `HostBusy.java` | core (host client) | OkHttp → libcurl; XmlPullParser → pugixml |
| `nvstream/http/PairingManager.java` | core (pairing) | BouncyCastle/JCA → OpenSSL |
| `binding/crypto/AndroidCryptoProvider.java` | core generates key + certificate; platform stores them | ADR 0011 |
| `computers/IdentityManager.java`, `ComputerDatabaseManager.java` (`computers4.db`), `LegacyDatabaseReader*.java` | core (identity, host store); app keeps a one-time Android importer | ADR 0011 |
| `nvstream/NvConnection.java`, `StreamConfiguration.java`, `jni/MoonBridge.java`, `jni/moonlight-core/*.c` | core (session adapter over moonlight-common-c); JNI glue moves to `apps/android` | quit-app and busy-host logic move with it |
| `pyrowave-android/src/main/cpp/pyrowave_player.cpp` | core (player) + platform (Android surface, frame-rate hint) | |
| `binding/video/PyroWaveBudgetController.java`, `PresentRegularity.java`, `preferences/AutoSetup.java`, `PyroWaveBitrate.java`, stats/metrics | core | JUnit ported to gtest before each swap (ADR 0008) |
| `preferences/PreferenceConfiguration.java`, `profiles/*` (model and persistence) | core (config, ADR 0011) | Settings screens stay in the app |
| `binding/video/MediaCodecDecoderRenderer.java` (2566) | platform/android (Java) | |
| `binding/audio/*`, `binding/input/*` | platform/android | |
| Activities (`PcView`, `AppView`, `Game`, ...), `LanguagePreference.java`, adapters | apps/android | |

Moves follow the owner's order of work: Android logic moves last, one module at a time, with A/B measurement.

### C facade rules

- Plain C (C11), compiles as C and C++; every symbol starts with `selene_`, every macro with `SELENE_`.
  Exported functions are marked with one `SELENE_API` macro (visibility/dllexport).
- Objects are opaque handles: `typedef struct selene_client selene_client;` with
  `selene_client_create(...)` / `selene_client_destroy(selene_client*)`. Destroy accepts `NULL`. No struct with
  C++ members, no `std::` type, no exception, no RTTI type and no template crosses the facade.
- Only fixed-width integers, `bool`, `const char*` (UTF-8, NUL-terminated), `const uint8_t*` + `size_t` buffers,
  enums with explicit values, and plain structs. Input structs that may grow start with `uint32_t struct_size`
  so older callers keep working (see versioning in ADR 0011).
- Ownership is explicit and uniform: inputs are borrowed for the duration of the call; data passed to a callback is
  valid only until the callback returns; data the caller keeps is copied into a caller buffer (`buf`, `buf_len`,
  `size_t* needed`, returning `SELENE_ERR_BUFFER_TOO_SMALL`) or returned as a core-allocated object with a matching
  `selene_*_free`. The core never frees memory it did not allocate.
- Every fallible function returns `selene_result` (`int32_t`): `SELENE_OK = 0`, errors negative. Values are stable
  and never reused. An optional `selene_error*` out-parameter carries a sub-code (HTTP status, host status code,
  TLS/verification category, moonlight-common-c error code) and never human text. `selene_result_name()` returns a
  stable ASCII identifier for logs.
- Callbacks are registered as a struct of function pointers plus a `void* user_data`. Each callback's documentation
  names the thread it runs on.
- No C++ types in public headers is checked mechanically (see Verification).

### Error handling inside the core

- No C++ exceptions and no RTTI (ADR 0007). The core builds with `-fno-exceptions -fno-rtti` (clang-cl:
  exceptions disabled, `/GR-`).
- Fallible functions return `std::expected<T, core::Error>`; `core::Error` holds a `core::ErrorCode` enum plus
  structured detail (sub-code, which step failed). Errors are propagated, never swallowed; there is no `abort` on
  input from the network or from files.
- Third-party code that reports errors by exception must be configured not to (pugixml with
  `PUGIXML_NO_EXCEPTIONS`) or be rejected in ADR 0006. Errors from C libraries (curl, OpenSSL, moonlight-common-c)
  are converted to `core::Error` at the adapter that calls them.
- At the facade, `core::Error` maps to `selene_result` + `selene_error`. The core returns codes, never translated
  text; apps translate (ADR 0011).

### moonlight-common-c behind a core interface

- The core defines `core::StreamTransport` (start, stop, interrupt, send input, query stats, HDR/rumble/etc. events).
  The only implementation in this ADR, `MoonlightTransport`, wraps moonlight-common-c. No other core file includes
  `Limelight.h`.
- Because moonlight-common-c keeps global state and its listener callbacks have no context pointer, the adapter
  must: allow at most one active session per process and return `SELENE_ERR_SESSION_ACTIVE` for a second one;
  route the global callbacks through one trampoline to the single live session object; never start a connection
  before the previous `LiStartConnection` call returned and `LiStopConnection` completed (`Limelight.h` lines
  560-561 say starting another connection before the first `LiStartConnection` returns is not safe).
- Consequences accepted: no concurrent sessions in one process (including a test session such as AutoSetup running
  while a stream is up); unit tests and fuzzers of the adapter must run sessions serially or in separate processes.
  These are the "multiple sessions/global state" reason the owner listed for a future own protocol library; that
  library still needs a recorded reason plus a spec and conformance suite against Helios before it starts.
- Protocol changes keep going to `eumarcodev/moonlight-common-c` first (ADR 0001); the core never patches the
  submodule in place.

### HTTP, TLS and crypto: libcurl + OpenSSL 3.x LTS on every platform

What pairing and host queries need, from the code above, and how each candidate covers it:

| Need | OpenSSL 3.x | mbedTLS |
|---|---|---|
| TLS client certificate from memory in libcurl (`CURLOPT_SSLCERT_BLOB` / `CURLOPT_SSLKEY_BLOB`, libcurl ≥ 7.71.0) | Supported | Not supported for `CURLOPT_SSLKEY_BLOB` (curl docs list OpenSSL, Rustls, wolfSSL); needs files or `CURLOPT_SSL_CTX_FUNCTION` |
| Server pinning by public key (`CURLOPT_PINNEDPUBLICKEY`, `sha256//` form; independent of `CURLOPT_SSL_VERIFYPEER`) | Supported (sha256 since curl 7.44.0) | Supported (sha256 since curl 7.47.0) |
| Exact pinned-certificate comparison as today (DER equality), via `CURLOPT_SSL_CTX_FUNCTION` | Supported | Supported (callback available for OpenSSL, mbedTLS, wolfSSL) |
| AES-128-ECB raw blocks, SHA-1, SHA-256, RSA/ECDSA SHA-256 sign/verify, RNG | Yes | Yes |
| X.509 self-signed certificate generation + PEM output | Yes | Yes (`x509write`), API changed in 4.0 |
| Already used by moonlight-common-c on Android | Yes (1.1.1q, end of life, must be upgraded anyway) | Supported by `PlatformCrypto.c`, not used today |
| Support window | 3.5 LTS until 2030-04-08 (openssl-library.org) | 3.6 LTS until March 2027; 4.0 split crypto into TF-PSA-Crypto with breaking API changes; 4.1 LTS until March 2029 (trustedfirmware.org announcements) |

Decision:

- libcurl (easy API, one handle per request, version pinned in the ADR 0006 manifest, ≥ 7.71.0) with OpenSSL 3.x LTS
  as the only TLS and crypto backend on Android, Windows, Linux and macOS. The same OpenSSL serves moonlight-common-c
  (`PlatformCrypto.c`). OpenSSL 3 from vcpkg replaces the prebuilt 1.1.1q and `build-openssl.sh` in a separate PR
  after the no-behaviour-change restructure PR (ADR 0004 decision 7, ADR 0006 decision 7), with a pairing and stream
  test on a device.
- The client key and certificate are passed to curl from memory (`*_BLOB`), never written to a temporary file
  (ADR 0011).
- Server trust for a paired host (HTTPS) must be enforced by OpenSSL itself, so that a mismatch aborts the
  handshake:
  1. Inside `CURLOPT_SSL_CTX_FUNCTION` the core calls `SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr)` and
     `SSL_CTX_set_cert_verify_callback(ctx, PinnedVerify, pin)`. `PinnedVerify` replaces OpenSSL's chain building:
     it takes the peer chain with `X509_STORE_CTX_get0_untrusted`, accepts only if that chain holds exactly one
     certificate and its DER encoding is byte-equal to the stored host certificate, and returns 0 otherwise.
     This is the semantics of `NvHTTP.java` lines 146-149 (`certs.length == 1` and `equals(serverCert)`).
  2. Why this exact form (checked 2026-12-06): with `CURLOPT_SSL_VERIFYPEER = 0` curl configures the context with
     `SSL_VERIFY_NONE`, and the OpenSSL man page of `SSL_CTX_set_cert_verify_callback` says that under
     `SSL_VERIFY_NONE` the callback's return value is ignored, so a "verify callback" with peer verification off
     would not stop the handshake. curl's `lib/vtls/openssl.c` (`Curl_ossl_ctx_init`) calls `SSL_CTX_set_verify`
     before it calls the `CURLOPT_SSL_CTX_FUNCTION` callback, so the mode set in the callback is the one used.
     `CURLOPT_SSL_VERIFYPEER` stays 0 only so curl does not load a CA store it would not use; the effective mode is
     `SSL_VERIFY_PEER` with our callback. `CURLOPT_SSL_VERIFYHOST = 0` (the host is addressed by IP and the
     certificate has no matching name; the exact-DER pin is stronger than a name check).
  3. `CURLOPT_PINNEDPUBLICKEY` with the `sha256//` hash of the stored certificate's public key is set as a second,
     independent layer (curl documents it as independent of `CURLOPT_SSL_VERIFYPEER`; `sha256//` with OpenSSL since
     curl 7.44.0). It is never the only check.
  4. A host with no stored certificate is never contacted over HTTPS by the core (see the unpaired path below).
- The "try the system trust store first" branch of `NvHTTP.java` (lines 140-143) is not ported: Helios issues
  self-signed certificates. See Open questions.
- Unpaired path (today's behaviour, kept and written down): `serverinfo` of a host with no pinned certificate and
  the pairing phases run over plain HTTP (`NvHTTP.java` lines 386-389, 815-818); the host certificate arrives in the
  first pairing response (`PairingManager.java` lines 231-246), is held in memory for the session and is trusted
  because the host's signature over the PIN-derived secret verifies with it (lines 281-296). Only the final
  `pairchallenge` uses HTTPS with that in-memory pin (line 309). The certificate is written to the host store only
  after `pair` returns `PAIRED` (today `PcView.java` line 543). A failed or cancelled pairing writes nothing. Plain
  HTTP is allowed only for `serverinfo` (unpaired or after a pin mismatch, as today lines 354-384), `pair` and
  `unpair`; every other call (`applist`, `launch`, `resume`, `cancel`, `appasset`) must use HTTPS with the pin and
  fails with `SELENE_ERR_NOT_PAIRED` otherwise.
- curl hardening on every handle: `CURLOPT_PROTOCOLS_STR = "http,https"` (curl >= 7.85.0, which the ADR 0006 pin
  satisfies), `CURLOPT_FOLLOWLOCATION = 0` (curl's default, set explicitly), `CURLOPT_PROXY = ""` (curl documents
  that an empty string disables proxies even when `http_proxy` and similar environment variables are set; hosts are
  on the LAN), explicit `CURLOPT_CONNECTTIMEOUT_MS` and `CURLOPT_TIMEOUT_MS` per call type (today's OkHttp values in
  `NvHTTP.java` are the starting point), and `CURLOPT_NOSIGNAL = 1` because the core runs curl on worker threads.
- All crypto goes through a core `crypto::Provider` interface (hash, AES-ECB, sign, verify, X.509 generate/parse,
  RNG). OpenSSL is its only implementation now; a second backend is allowed only for a platform where OpenSSL cannot
  be built, recorded in a new ADR.
- XML: pugixml (MIT) built with `PUGIXML_NO_EXCEPTIONS` and `PUGIXML_NO_XPATH`, wrapped in one core parser module
  that returns `std::expected`. The host-response parser is a fuzzing target together with the RTSP parser and the
  depacketizer (ADR 0007, ADR 0008).

### Threading model

- Every facade function is safe to call from any thread on a given handle, except the ones listed in
  `selene/threading.h` (the list starts as: `*_destroy`, `selene_session_stop`); each listed function states its
  thread rule in its header comment. Each facade function has a TSan test that calls it concurrently with the
  others on the same handle (ADR 0008, TSan job of ADR 0009). Long operations (server info, app list,
  pairing, launch, session start) are asynchronous: they return immediately and report through a completion
  callback; each has a cancel function. Blocking `_sync` variants may exist for tests and CLI tools only.
- The core owns its threads: HTTP/pairing requests run on a core worker pool with at most one in-flight request per
  host, so an offline host's timeout never stalls polling of the others (today `ComputerManagerService` polls each
  host separately). Each request is cancellable: the worker uses a `CURLOPT_XFERINFOFUNCTION` that aborts when the
  request's cancel flag is set, so cancel returns within one progress interval instead of waiting for a timeout.
  Sessions use the threads moonlight-common-c creates for a session (control, video, audio, input). Callbacks run on those
  threads, never on the app's UI thread; apps marshal to their UI thread (Qt queued signal, Android `Handler`).
- Hot-path callbacks (decode unit, audio sample) must not allocate or lock a mutex shared with the UI.
- A callback must not call `*_destroy` on the handle that is invoking it; destroy waits for in-flight callbacks to
  return before releasing the handle. Therefore callbacks must not block waiting on the thread that owns the handle
  (for example a synchronous hop to the UI thread that may be inside `*_destroy`): they post and return.
- `selene_session_stop` and `*_destroy` must not be called from a moonlight-common-c thread (`LiStopConnection`
  joins those threads); the facade detects it and returns `SELENE_ERR_WRONG_THREAD`.
- Coroutines are not used unless a library is approved under ADR 0007.

## Alternatives considered

- **Keep Java as the logic layer and share nothing.** Rejected: every new client re-implements pairing, TLS, config
  and PyroWave, which is the patchwork the owner ruled out.
- **Expose a C++ API (no C facade).** Rejected: C++ has no stable ABI across compilers (clang-cl vs MSVC STL, NDK
  libc++), Swift and JNI need a C surface anyway, and C++ types at the boundary invite Qt or STL types to leak.
- **Qt in the core (QNetworkAccessManager, QSslSocket, QXmlStreamReader).** Rejected by the owner's decision: Android
  and Switch would carry Qt, and the core would depend on the UI toolkit's release cycle (ADR 0012).
- **Platform-native TLS (Schannel, Secure Transport/Network.framework, Android `HttpsURLConnection` via JNI).**
  Rejected: three code paths for client-certificate auth and pinning, three sets of bugs, and no shared tests.
- **mbedTLS as the single backend.** Rejected for now: libcurl cannot load the client key from memory with it,
  3.6 support ends March 2027, and 4.x requires migrating to the PSA API. It stays a possible second backend behind
  `crypto::Provider` (e.g. if Switch homebrew needs it, unverified).
- **Hand-written HTTP over raw sockets.** Rejected: HTTP/1.1 + TLS edge cases are exactly what libcurl already
  tests; the saving in size does not justify the risk.
- **tinyxml2 or libexpat instead of pugixml.** Viable; pugixml was chosen for a small DOM API that matches today's
  tag lookups. Not a strong preference: ADR 0006 may swap it if packaging favours another.
- **Own protocol library now.** Rejected: the owner requires a recorded reason, a spec and a conformance suite first.

## Consequences

- Positive: one implementation of pairing, TLS, config and session logic for every client; the facade is a single
  contract that gtest, fuzzers and sanitizers (ADR 0008/0009) exercise; Qt never reaches Android or the core.
- Positive: OpenSSL 1.1.1q (end of life, and under the OpenSSL/SSLeay licence that ADR 0006 records as not GPL-3
  compatible) leaves the Android build; OpenSSL 3.x is Apache-2.0.
- Note for ADR 0006: the core also needs a JSON parser with a non-throwing API (ADR 0011) besides pugixml.
- Negative: OpenSSL makes the core larger than mbedTLS would and must be built for every ABI (vcpkg, ADR 0006).
- Negative: one session per process until moonlight-common-c loses its globals or an own library exists.
- Negative: every platform service, even a C++ one, goes through a C vtable and `selene_register_*`; this costs some
  boilerplate per service but leaves one binding mechanism and no C++ ABI at any boundary. JNI glue is rewritten
  against the facade instead of `MoonBridge` statics.
- Negative: Android moves from two native libraries (`libmoonlight-core.so`, `libpyrowave-shared.so`) to one,
  `libselene.so`. That change belongs to the later CMake PR of ADR 0004 (decision C), not to the no-behaviour-change
  restructure PR, and is validated there by a `.so` symbol/`DT_NEEDED` diff and an RC upgrade install.
- Cost / follow-up: write `core/include/selene/selene.h` with the error enum and handle types first (vertical slice:
  pairing + HEVC session on desktop); port NvHTTP + PairingManager with gtest vectors captured from today's Java
  (same salt/PIN → same AES key, same signature checks); port `callbacks.c` into the session adapter; split
  `pyrowave_player.cpp` into core player + Android surface provider.

## Verification

- CMake target graph (ADR 0004): `selene_core` links no Qt, no OS UI library and no target under `platform/` or
  `apps/`; a configure-time check fails the build if it does.
- CI header check: every file in `core/include/selene/*.h` compiles as C11 with `-Werror`, and a script rejects
  `#include <` of any C++ header, `std::`, `class`, `template`, `namespace` or `throw` in those headers.
- CI include check: files under `core/src` must not include `<jni.h>`, `<windows.h>`, `<android/`, `<Q...>`,
  `<filesystem>`, `<ratio>`, `<cfenv>`; only `core/src/transport/moonlight/` may include `Limelight.h`.
- CI platform-difference check: a script rejects OS, compiler and architecture macros (`_WIN32`, `__ANDROID__`,
  `__APPLE__`, `__linux__`, `_MSC_VER`, `__clang__`, `__GNUC__`, `__aarch64__`, ...) in `core/` outside the single
  portability header; the same core sources are built and tested on Linux and Windows and built for arm64 with the
  NDK in PR CI (ADR 0009).
- Build flags: `-fno-exceptions -fno-rtti` on core targets; clang-tidy (ADR 0007) with warnings as errors.
- Tests: gtest for every facade function's error codes; a test that a second session start returns
  `SELENE_ERR_SESSION_ACTIVE`; pairing tests against recorded Helios exchanges; fuzzing of the XML parser module.
- CI facade check: the script above also rejects any `.hpp` under `core/include/`; each `selene_*_vtable` has a
  matching `selene_register_*` and a gtest that registers a fake implementation through the C entry point.
- CI link check (ADR 0004): each app produces one native library or executable that contains the core; on Android a
  check on the APK fails if more than one `.so` exports or contains `Li*`/`selene_*` symbols.
- TLS negative tests (gtest against a local TLS test server with generated certificates), each must fail the request
  before any HTTP byte is sent: (1) wrong certificate (same subject, different key); (2) no pinned certificate on an
  HTTPS call (`SELENE_ERR_NOT_PAIRED`, no connection attempted); (3) the pinned leaf presented with an extra
  certificate in the chain (chain length 2); (4) a certificate signed by a CA in the system store but not the pin.
  Positive test: the pinned certificate succeeds with a non-matching hostname/IP. A test with `PinnedVerify` returning
  0 under `SSL_VERIFY_NONE` documents why the mode is set (the request must succeed there, proving the trap).
- curl hardening test: with `http_proxy` set in the environment to an unreachable address, a request to the test
  server still succeeds; a `302` response is not followed.
- Review checklist item: any new vtable names its threading and ownership in the header comment.

## Open questions

- Hardware-backed keys (Android Keystore, CNG, Secure Enclave) do not export the private key, but the decision above
  passes the key to OpenSSL from memory. ADR 0011 keeps the key exportable but encrypted at rest; binding OpenSSL to
  a non-exportable key (OpenSSL 3 provider forwarding the signature to the OS store) is possible but not planned.
- Switch homebrew: whether OpenSSL 3 builds there or mbedTLS is required is unverified; decide when `apps/switch`
  starts.
- Host certificates today are self-signed; the "try the system trust store first" branch of `NvHTTP.java`
  (lines 140-143) is deliberately not ported (see Decision). If Helios ever offers CA-issued certificates, that needs
  a new decision.
