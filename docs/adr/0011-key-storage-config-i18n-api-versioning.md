# ADR 0011: Pairing key storage, config format, i18n, core API versioning

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0001, ADR 0002, ADR 0003, ADR 0006, ADR 0007, ADR 0008, ADR 0012, ADR 0013, ADR 0014

## Context

ADR 0003 moves pairing, config and session logic into a C++ core behind a C facade. Four things the core and every
app must agree on are not decided by that ADR:

**Client identity.** Pairing binds a host to the client's certificate; losing or regenerating the key means re-pairing
with every host. Today `app/src/main/java/com/limelight/binding/crypto/AndroidCryptoProvider.java` generates an
RSA-2048 key and a self-signed certificate and stores both as plain files in the app's private directory:
`client.crt` (PEM) and `client.key` (lines 59-62, 160-175). The key is not encrypted at rest. The client's
`uniqueid` is another plain file (`computers/IdentityManager.java`, line 15). Paired hosts and their pinned
certificates live in an SQLite database, `computers4.db`, table `Computers`
(`computers/ComputerDatabaseManager.java` lines 26-27, 62-66, 128-129), with three legacy readers
(`computers/LegacyDatabaseReader*.java`). Android backup today: `AndroidManifest.xml` lines 48-50 set
`allowBackup="true"`, `fullBackupContent="@xml/backup_rules"` and `dataExtractionRules="@xml/backup_rules_s"`; both
rule files (`res/xml/backup_rules.xml`, `res/xml/backup_rules_s.xml`, the latter for cloud backup and device
transfer) exclude only the `sharedpref` domain. So `client.key`, `client.crt`, `uniqueid` and `computers4.db` in the
app's files and databases are backed up and transferred, and pairing survives a restore or a device transfer today.
ADR 0003 decided that OpenSSL receives the key from memory
(`CURLOPT_SSLKEY_BLOB`), so the key must be readable by the core at connect time.

**Configuration.** Settings live in Android's default `SharedPreferences`: `preferences/PreferenceConfiguration.java`
(1087 lines) declares 61 `*_PREF_STRING` keys, including legacy ones it migrates in place (lines 37-69, 668-724).
Profiles (`profiles/ProfilesManager.java`, `SettingsProfile.java`) are a Gson file `files/profiles/profiles.json`
holding `profiles[]` (`uuid`, `name`, `createdUtc`, `modifiedUtc`, an untyped `options` map) and `activeProfileId`;
`getOverlayingSharedPreferences` (lines 200-207) overlays the active profile's `options` on the base preferences. The
file has no schema version. Other named preference files exist: `HiddenApps` (`AppView.java` line 92), `specialPrefs`
(`GameMenu.java` line 38), `GlPreferences` (`preferences/GlPreferences.java` line 8), `OSC`
(`VirtualControllerConfigurationLoader.java` line 20), `keyboard_axi_list`, `DecoderTombstone` and
`EvenFrameRateSuggestion`. A desktop client cannot read any of these.

**Namespace.** The spike's moonlight-qt fork stored its settings under
`HKCU\Software\Moonlight Game Streaming Project` (Qt `QSettings` default for that organization name). Sharing a store
with Moonlight would mix identities and hosts with another product and break either app on upgrade.

**i18n.** Android strings are resources: `app/src/main/res/values/strings.xml` has 758 `<string>` entries; there are
28 locale directories (`values-bg` ... `values-zh-rTW`), of which `values-ckb` and `values-fa` contain no `<string>`
entries and `values-eo` has 36 (counted with `grep -c "<string "`); `res/xml/locales_config.xml` lists 22 locales and
is wired in `AndroidManifest.xml` line 56. Core text already leaks into the UI untranslated: `MoonBridge.getStageName`
returns moonlight-common-c's English stage name (`jni/moonlight-core/simplejni.c` lines 148-151), `Game.java` appends
it to a translated string (line 3570) and even branches on it with `stage.contains("video")` (around line 3638).

**API versioning.** The C facade (ADR 0003) is consumed by JNI, Qt/C++ and later Swift. Apps and core live in one
repository and one release train (ADR 0001, ADR 0002, `version.txt` is `1.20.0` today), but the facade needs its own
compatibility rule so a mismatched build fails loudly instead of corrupting memory.

## Decision

### Client identity storage

- The core owns the identity: it generates the RSA-2048 key, the self-signed certificate (same profile as today:
  SHA256withRSA, CN `NVIDIA GameStream Client`, 20-year validity, PEM with LF line endings) and the `uniqueid`. The
  certificate profile must not change without a Helios compatibility test, because the host parses it.
- Persistence goes through a platform service registered with `selene_register_secret_store` and the C vtable
  `selene_secret_store_vtable` (ADR 0003: the same C mechanism for C++, Java and Swift implementations), with
  `put(name, bytes)`, `get(name)`, `remove(name)` and `describe()` (backend id + whether it is protected). Only the
  private key (PKCS#8 DER) is a secret. The certificate, `uniqueid` and host certificates are not secret and live in
  the config directory (below).
- The key is exportable to the core by design (ADR 0003) and is protected at rest per OS:

| OS | Backend | Rule |
|---|---|---|
| Android | Android Keystore | An AES-256-GCM key generated inside Android Keystore (non-exportable) encrypts the PKCS#8 blob, which is stored in the app's private files. Needs API 23 (`KeyGenParameterSpec`) (unverified for the exact API level); on API 21-22 (`minSdk 21` in `app/build.gradle`) the fallback is the plain private file, as today. |
| Windows | DPAPI | `CryptProtectData` in user scope (no `CRYPTPROTECT_LOCAL_MACHINE`, with `CRYPTPROTECT_UI_FORBIDDEN`), blob under `%LOCALAPPDATA%\Selene`. DPAPI binds decryption to the user's logon credentials and adds a MAC (Microsoft Learn, `CryptProtectData`). |
| macOS, iOS | Keychain | Generic-password item, service `com.eumarcodev.selene`, account `client-key`; on iOS accessible after first unlock, this device only. |
| Linux | Secret Service via libsecret | Item with attributes `application=selene`, `name=client-key`. Works with GNOME Keyring, KeePassXC and KWallet (KDE Frameworks >= 5.97 exposes `org.freedesktop.secrets`). |

- Documented fallback: when the backend does not exist on this system (Linux without a Secret Service provider on
  D-Bus, Android API < 23), the core stores the PKCS#8 file in the config directory with owner-only permissions (POSIX
  `0600` file in a `0700` directory) and `describe()` reports `protected = false`. The facade exposes that state as a
  warning code so the app can tell the user once. The choice is recorded in `identity.json` (backend id), so a later
  start never switches backend on its own.
- Loading the identity distinguishes two failures, and neither ever generates a new identity silently:
  - `SELENE_ERR_SECRET_STORE_UNAVAILABLE`: the recorded backend does not answer now (Secret Service not running yet,
    Keystore service error, DPAPI call failure). Transient: the app shows "key store not available, retry" and
    retries; nothing is deleted.
  - `SELENE_ERR_IDENTITY_UNRECOVERABLE`: the backend answers, but the blob cannot be decrypted or the wrapping key is
    gone (Android `KeyPermanentlyInvalidatedException` or a missing Keystore alias, DPAPI blob from another user or
    machine, missing Keychain/Secret Service item while `identity.json` exists, PKCS#8 that does not parse or does
    not match `client.crt`). Permanent.
- Explicit user action **"Reset identity and re-pair"** (facade `selene_identity_reset`): offered by the app when
  loading fails with `SELENE_ERR_IDENTITY_UNRECOVERABLE`, and also available in settings. After a confirmation that
  names the consequence (every paired host must be paired again with a PIN), it deletes the secret, the certificate,
  the `uniqueid` and the pinned host certificates (the host list itself, names and addresses, stays, marked
  unpaired), generates a new identity and reports success. This is the only path that creates a new identity once
  one existed.
- **Android backup excludes the identity.** The rule files must exclude the identity and the host pins from cloud
  backup and device transfer (`backup_rules.xml` and both sections of `backup_rules_s.xml`): the Keystore-wrapped key
  file, `identity.json` and `hosts.json` (its pins belong to the paired identity), and during the import window also
  the legacy `client.key`, `client.crt`, `uniqueid` and `computers4.db`. Reason: a Keystore key never leaves the
  device, so a restored blob is always undecryptable, and a restored `uniqueid` + certificate without a working key is
  a dead end. Settings and profiles (`config.json`) may be backed up (open question). The rule-file change ships in
  the same release as the Keystore wrapping, not before (before it, today's plain files restore correctly).
- Accepted regression: after this change, pairing no longer survives an Android backup restore or device transfer;
  the user pairs again (on a new device the app starts with a new identity, no error). This is the price of an
  encrypted, non-exportable wrapping key and is stated in the release notes of that version.
- The identity is per device, never synchronised: it stays in local (non-roaming) storage.
- CNG with a non-exportable key, Secure Enclave and Android Keystore RSA keys used directly for TLS signing are not
  used now (they would need an OpenSSL provider that forwards signatures, see ADR 0003 open questions).

### Config and profile format

- One format for every client: UTF-8 JSON files owned and validated by the core. Apps never write them directly; they
  use facade functions (get/set typed keys, list/edit profiles, import). On Android the `androidx.preference`
  screens keep working through a `PreferenceDataStore` bridge onto those facade functions (ADR 0014).
- Files in the config directory: `config.json` (settings, profiles, active profile, UI state), `hosts.json` (paired
  hosts: uuid, name, addresses, MAC, pinned certificate PEM, per-host flags such as hidden apps), `identity.json`
  (`uniqueid`, client certificate PEM, secret-store backend id). Device-capability caches (decoder probes, today
  `GlPreferences`, `DecoderTombstone`, `EvenFrameRateSuggestion`) go to `cache/` and are re-created, never migrated.
- Every file starts with `"schema": <integer>`. The core holds an ordered list of migrations `N -> N+1`, each a pure
  function on the JSON tree with fixture tests (ADR 0008). Before migrating, the core writes `<file>.v<N>.bak`. Writes
  are atomic (write temp file, flush, rename) through the platform file service (a C vtable registered via the facade,
  ADR 0003), since `<filesystem>` is banned in the core (ADR 0007).
- A file with a schema newer than the core supports is opened read-only and writes fail with
  `SELENE_ERR_CONFIG_TOO_NEW`; unknown keys are preserved on rewrite. A file that fails to parse is moved aside
  (`<file>.corrupt-<timestamp>`) and the error is reported, never silently replaced with defaults.
- Settings are declared once in a core key registry (name, type, default, range, platforms). Platform-only keys use
  a prefix (`android.`, `desktop.`); UI-only state uses `ui.<app>.` and is opaque to core logic. Defaults that depend on
  the device are computed at run time from what the OS reports, never stored as constants (workspace rule).
- Profiles keep today's model: base `settings` plus `profiles[]` with `id`, `name`, `created`, `modified` and an
  `overrides` object using registry keys; the effective value is override, else base, else registry default.
- Own namespace, no sharing with Moonlight or any other product:

| OS | Config directory | Secrets |
|---|---|---|
| Android | app-private `files/selene/` of `com.eumarcodev.selene` (debug: `com.eumarcodev.selene.debug`) | Android Keystore |
| Windows | `%LOCALAPPDATA%\Selene` (config, hosts, identity, cache; all local, nothing roams) | DPAPI |
| macOS | `~/Library/Application Support/Selene` | Keychain |
| Linux | `$XDG_CONFIG_HOME/selene` (default `~/.config/selene`), cache in `$XDG_CACHE_HOME/selene` | Secret Service |

  The desktop app must not use the Windows registry for settings and must not use a default-constructed `QSettings`;
  anything the UI needs to remember goes through the core config (`ui.desktop.*`). Nothing reads or imports Moonlight's
  stores (registry key above, Moonlight config files).
- Migration from today's Android data runs once, in `apps/android`, on the first start of the version that switches
  to the core config: the Java importer reads the default `SharedPreferences`, `profiles/profiles.json`, the named
  preference files listed in Context, `computers4.db` and the identity files, and passes typed key/value pairs and
  blobs to a facade import function. The core maps legacy keys to registry keys with a table that has a test per key.
  The importer must reuse the existing `client.key`/`client.crt` and `uniqueid` (never regenerate, or every host
  needs re-pairing), encrypt the key into the Keystore-backed store, verify it loads, and only then stop reading the
  old files. Old stores are left in place, unused, for at least one stable release and removed in a later change.

### i18n

- The core never returns user-visible text. It returns codes: `selene_result`, connection stage enums, warning codes
  and structured values (numbers with a unit enum). English text from the core goes only to the log callback.
- Android keeps Android string resources (`res/values*/strings.xml`) and per-app language settings
  (`locales_config.xml`, `preferences/LanguagePreference.java`). Each core code maps to a resource named
  `core_<enum>_<NAME>` (for example `core_result_SESSION_ACTIVE`, `core_stage_VIDEO_START`).
- Desktop uses Qt's translation system: `qsTr()` in QML, `.ts` sources compiled to `.qm` and embedded with
  `qt_add_translations` (available since Qt 6.2; Qt 6.12 per ADR 0012). Core codes map to strings in one QML/C++
  translation context, `CoreMessages`.
- UI logic must branch on codes, never on text (today's `stage.contains("video")` in `Game.java` is replaced when that
  module moves to the core).
- Translations are per app in the native format; there is no shared catalog now. Seeding the desktop `.ts` files from
  existing Android translations is follow-up work, not a requirement.

### Core API versioning

- The C facade has its own semantic version, `SELENE_CORE_API_VERSION_MAJOR/MINOR/PATCH` in `selene/version.h`,
  independent of the product version in `version.txt`. `selene_core_api_version()` returns the runtime value.
  - MAJOR: any removal or incompatible change of a function, struct layout, callback signature, enum value or error
    code value.
  - MINOR: additions (functions, enum values, error codes, fields appended to `struct_size`-prefixed structs).
  - PATCH: no change to the header contract.
- Compatibility rule: `selene_client_create` receives the version the app was compiled with (`SELENE_CORE_API_VERSION`)
  and fails with `SELENE_ERR_API_MISMATCH` unless app MAJOR == core MAJOR and app MINOR <= core MINOR. The JNI and
  Swift bindings pass their own compiled constant, so a stale binding is caught at start-up.
- In the monorepo every app is built against the core of the same commit; the rule protects against partial
  rebuilds, stale caches and stale bindings, not against intentional mixing. Apps must not ship a core from another
  commit.
- Until the first released app uses the core, the facade stays at `0.y.z` and a MINOR bump may break; `1.0.0` is set
  in the PR that makes a released app depend on it. Config `schema` numbers and error code values are part of the
  contract from `1.0.0` on.

## Alternatives considered

- **Keep the key as a plain file everywhere.** Rejected. Threat model, stated honestly: user-scope DPAPI, an unlocked
  Secret Service collection and the Android Keystore do **not** protect against malware running as the same user,
  which can ask the backend to decrypt just as Selene does. What they protect is copies at rest: a backup, a synced
  or copied profile folder, a disk image or a stolen file. One copied plain file impersonates the client to every
  paired host; an encrypted blob copied without the user's logon secret (DPAPI) or the device (Keystore) does not.
- **Non-exportable OS keys (CNG, Keystore RSA, Secure Enclave) for TLS.** Stronger, but OpenSSL would need a provider
  that forwards signatures to each OS, per OS; deferred (ADR 0003 open questions). Secure Enclave keys are EC only,
  and the host side's acceptance of EC client certificates is unverified.
- **One global password-derived key.** Rejected: a prompt on every start for a game-streaming client.
- **Qt `QSettings` / registry for desktop config.** Rejected: not usable from Android, ties the core to Qt, and its
  defaults are what put the spike under the Moonlight registry key.
- **SQLite for everything.** Rejected for config and profiles: harder to diff, inspect and attach to a bug report;
  the data is small. Hosts could use it, but one format and one migration mechanism is simpler.
- **TOML or INI.** Viable, but JSON is what profiles use today (Gson), has mature no-exception parsers, and nested
  profiles map directly. ADR 0006 lists the JSON parser as a dependency with the requirement of a non-throwing API;
  the library is chosen in the PR that adds it.
- **Core returns translated text (gettext or similar in the core).** Rejected: two translation systems per app, the
  core would need locale state, and Android's per-app language would have to be forwarded.
- **Version the facade with the product version.** Rejected: every release would look like a break or none would;
  ABI compatibility needs its own signal.

## Consequences

- Positive: the identity, hosts and settings survive the move to the core without re-pairing; desktop and Android
  share one schema and one migration code path; Selene never collides with Moonlight's stores.
- Positive: Android key at rest becomes encrypted on API >= 23 devices.
- Negative: Linux without a Secret Service provider and Android API 21-22 keep an unencrypted key file; this is
  documented and reported in the UI, not hidden.
- Negative: an Android Keystore key can be lost (for example after some lock-screen changes, unverified for which
  events); the identity is then unrecoverable (`SELENE_ERR_IDENTITY_UNRECOVERABLE`) and the user resets and re-pairs
  through the explicit action above. Pairing no longer survives backup restore or device transfer (accepted).
- Negative: "portable" on Windows (ADR 0010) means "no installer", not "carry on a USB stick": the config is in
  `%LOCALAPPDATA%` and the key is bound to the Windows user by DPAPI.
- Negative: two translation formats (Android XML, Qt `.ts`) must be kept in step for core codes.
- Cost / follow-up: write the key registry and legacy-key mapping table with tests; write the Android importer and
  test it as an upgrade install from the last stable (ADR 0002); implement four `SecretStore` backends plus the file
  fallback; add the API version header and check; remove the old Android stores in a later release.

## Verification

- gtest: every migration step has before/after fixtures, including a `profiles.json` exported from today's app and a
  file with a newer `schema` (must stay read-only); legacy-key mapping has one test per key.
- gtest: identity load never regenerates on `SECRET_STORE_UNAVAILABLE` nor on `IDENTITY_UNRECOVERABLE`; only
  `selene_identity_reset` creates a new identity and it clears the host pins; fallback sets `protected = false`.
- Unit test on Android (Robolectric or instrumented): the backup rule files exclude the identity paths in all three
  places (full backup, cloud backup, device transfer); a script check fails if a new identity path is added
  without a matching exclusion.
- Manual test on a real device before the importer ships: delete the Keystore alias (debug build hook), start the
  app, see the unrecoverable state, run "Reset identity and re-pair", pair again with Helios.
- Upgrade test on a real device (ADR 0013): install the release that switches stores over the previous stable; the
  device must still be paired to Helios without entering a PIN, and settings/profiles must match.
- CI check: core sources contain no user-facing string literals in the facade results (review checklist), and every
  public enum value in the facade has a matching `core_*` Android resource and a `CoreMessages` entry (script).
- CI check: a script compares `core/include/selene/*.h` with the last tag and fails if the contract changed without a
  matching `SELENE_CORE_API_VERSION` bump.
- CI check: grep forbids `QSettings()` default construction and registry APIs in `apps/desktop`, and the string
  `Moonlight Game Streaming Project` anywhere outside docs.

## Open questions

- Android Keystore key loss events other than backup/transfer (lock-screen change, OS update) need a check of current
  Android behaviour before the importer ships; behaviour is unverified here. The decision above already handles them
  (unrecoverable state + reset), so this only affects how often users will see it.
- Whether to keep Android API 21-22 support at all is a product decision outside this ADR; dropping it would remove
  the unencrypted fallback on Android.
- Whether `config.json` (settings, profiles) is included in Android backup: today `sharedpref` is excluded because it
  "often contains device-specific data" (comment in both rule files); profiles in `files/profiles/` are backed up.
  Not decided here; the identity exclusion above is decided.
