# ADR 0010: Signing, packaging and updates

- Status: Proposed
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0001, ADR 0002, ADR 0011, ADR 0012, ADR 0013, ADR 0014

## Context

### Android today (described, not changed)

Signing and publishing are an owner-only area; this ADR records them and proposes no change.

- Signing: Android installs an update only over the same key. The keystore reaches CI as four repository secrets
  (`SELENE_KEYSTORE_BASE64`, `SELENE_KEYSTORE_PASSWORD`, `SELENE_KEY_ALIAS`, `SELENE_KEY_PASSWORD`); RC and stable builds
  fail if one is missing. Local signed builds use `SELENE_KEYSTORE_FILE` plus the same variables
  (`.github/RELEASING.md`, section Signing).
- Channels: RC from `develop` (GitHub pre-release), stable from `master` (latest release), built by `rc.yml`,
  `stable-queue.yml` and `promote.yml` on top of the reusable `build.yml`. One APK per ABI, named
  `Selene-<version>-nonRoot-<abi>.apk`.
- Google Play: package `com.eumarcodev.selene`, flavor `nonRoot_play` (same id and same key as `nonRoot_game`), AAB plus
  native debug symbols plus `mapping.txt`, uploaded by `play.yml` when the variable `PLAY_PUBLISHING` is `true`; RC goes
  to the `PLAY_RC_TRACK` (default `alpha`), stable to `production`. The Play flavor hides the link to the GitHub releases
  page (`BuildConfig.PLAY_BUILD`, `app/src/main/java/com/limelight/preferences/StreamSettings.java`, line 702) because
  Play policy forbids pointing users to another update channel.
- `versionCode` = commits x 10 (+1 for stable), see ADR 0001 and ADR 0002.

### Desktop: what is missing

Nothing exists. The desktop app (ADR 0012) is distributed outside any store at first, by the same GitHub releases, and
must be installable, updatable and verifiable by users who do not trust unsigned binaries.

External facts (checked 2026-12-06 by web search; a secondary source is marked):

- Windows code signing for an individual: Microsoft's Artifact Signing (formerly Trusted Signing) lets individual
  developers sign up only if located in the United States or Canada, with a paid (not trial) Azure subscription;
  organizations have a wider country list (Microsoft quickstart and "Code signing options for Windows app developers",
  learn.microsoft.com). Reported price: Basic 9.99 USD per month for 5,000 signatures (third-party sources; confirm on
  Microsoft's pricing page before relying on it).
- SignPath Foundation offers free signing for open-source projects (signpath.org terms): OSI-approved licence for all
  components without commercial dual licensing; releases built from source by an automated CI build; a published code
  signing policy; MFA for team members; manual approval of each signing request (per applicant reports). The publisher
  shown to the user is SignPath Foundation, not the project. Approval is not guaranteed. The terms page was reported
  as marked draft by one source: re-read the current terms before applying.
- A traditional OV certificate from a commercial CA is the fallback outside Azure's individual regions; one comparison
  puts it at roughly 310 to 510 USD per year (secondary source, unverified).
- EV (Extended Validation) code-signing certificates, the owner's lead option (checked 2026-12-06):
  - SmartScreen: Microsoft's page "SmartScreen reputation for Windows app developers" (learn.microsoft.com,
    `windows/apps/package-and-deploy/smartscreen-reputation`, dated 2026-05-04) states that EV certificates no longer
    bypass SmartScreen and that this behaviour no longer exists; EV is not justified solely for SmartScreen.
    Reputation now builds over time for EV and OV alike. (A secondary source dates the change to August 2024; not
    confirmed on a Microsoft page.)
  - Key storage: since 2023-06-01 the CA/Browser Forum Code Signing Baseline Requirements (section 6.2.7.4.2) require
    the subscriber's private key for every code-signing certificate, OV or EV, to be generated and kept in a hardware
    crypto module (FIPS 140-2 level 2 confirmed; the Common Criteria alternative not re-read). In practice: a USB token
    shipped by the CA, or a CA cloud HSM.
  - Validity: ballot CSC-31 limits code-signing certificates issued on or after 2026-03-01 to 460 days (about 15
    months), so a certificate is renewed and re-validated at least that often.
  - Eligibility: EV is issued to organizations and registered business entities; the Baseline Requirements have no EV
    category for a natural person. One CA (SSL.com) sells a "sole proprietor EV" product but its pages are
    inconsistent on whether a registered business is required: confirm with the CA before paying.
  - CI signing: CA cloud key services (for example DigiCert KeyLocker, SSL.com eSigner) let `signtool` sign in CI
    without a physical token, for OV and EV. A USB token cannot be used from GitHub-hosted runners.
  - Price: example list prices on one CA page (SSL.com eSigner page) are about 349 USD/year EV and 129 USD/year OV,
    plus the cloud-signing subscription; other pages of the same CA differ, so re-check before deciding.
  - What EV still gives over OV: a stricter, organization-level identity check shown in the certificate, and nothing
    measurable for SmartScreen today. What SignPath gives: no cost and CI integration, but the publisher shown is
    SignPath Foundation and each signing request may need manual approval.

## Decision

### Android

Unchanged. The desktop flow must not touch the Android keystore, secrets, `play.yml` or the `nonRoot_play` flavor.

### Windows packaging

1. The primary artifact is a per-user installer built with CPack (ADR 0004). The installer must not require
   administrator rights, must install to a per-user directory, and must register an uninstaller.
2. A portable ZIP is published next to the installer for every release (needed for the Ally-class handheld use case
   and for users who refuse installers); it must contain no installer-only state and must store its config as ADR 0011
   defines. "Portable" means "no installer", not "carry on a USB stick": the config is in `%LOCALAPPDATA%` and the key
   is bound to the Windows user by DPAPI (ADR 0011).
3. MSIX is not adopted at first. It would give clean install/uninstall and differential updates, but needs a signed
   package with a certificate the user's machine trusts, restricts some win32 behaviour (virtualised file and registry
   writes, driver-level features) and its sideloading flow has more friction for end users than a plain installer
   (all three points unverified here; re-check before reconsidering). Revisit after the first signed release.
4. NSIS (already used for the Helios host installer, `cpack -G NSIS`) is the first choice for the installer, to share
   know-how and CPack integration; Inno Setup is the fallback if per-user NSIS proves awkward.
   Windows binaries and the installer carry a version resource whose numeric file version orders RC -> RC -> stable
   correctly (mapping in ADR 0014); debug symbols (PDB) are kept per release as ADR 0014 defines.

### Windows code signing

5. Goal: once a signing option exists, every Windows installer and executable of an RC and a stable release is
   Authenticode-signed and timestamped, and CI verifies it (`signtool verify /pa`) before the release is published.
6. The signing option is the **single open question** of this ADR and an owner-only credential area. Candidates:
   1. **EV certificate** (owner's lead option, being evaluated): facts in Context. Signing must happen in CI through
      the CA's cloud HSM service, never with a token on a personal machine, so the stable stays built from the
      promoted commit (ADR 0002). Requires the owner to qualify as an organization or sole proprietor for the CA.
   2. **OV certificate** from a commercial CA, same hardware/cloud-HSM requirement, lower price, same SmartScreen
      behaviour as EV today.
   3. **SignPath Foundation** (free for OSS; publisher shown is the Foundation; manual approval per request can make the
      stable run wait for a human).
   4. **Azure Artifact Signing**, only if the owner is eligible (individuals: United States or Canada only).
7. **Until signing exists, unsigned desktop builds still ship** in both RCs and stables (owner decision 2026-12-06):
   - the files are named normally (no `-unsigned` suffix on desktop artifacts), and ADR 0002's stable check does not
     reject desktop artifacts for being unsigned; the `-unsigned` rejection keeps applying to Android APKs only, where
     it means a missing keystore (ADR 0002);
   - every release lists the SHA-256 of every file (a `SHA256SUMS.txt` asset plus the list in the notes);
   - the release notes and the desktop README say the Windows build is not code-signed yet, why Windows shows the
     SmartScreen warning, and how to check the SHA-256;
   - when signing lands, the same promote step starts signing and verifying (decision 5), and from then on an
     unsigned Windows binary fails the stable.
8. Private keys and tokens must never be committed, logged or printed; they live in the CI secret store of the signing
   provider, and no workflow step outside the release workflows may read them.

### SmartScreen

9. An unsigned executable downloaded from the internet triggers the "Windows protected your PC" screen, and the user must
   choose "More info" then "Run anyway" (from general knowledge). A signed executable removes the "unknown publisher"
   aspect, but SmartScreen reputation still builds over downloads for every certificate type, EV included (Microsoft,
   see Context). The README must explain this and must not tell users to disable SmartScreen or antivirus.

### Linux

10. AppImage first (single file, no installation); Flatpak after the first stable desktop release, because it needs a
    manifest, runtime pinning and a store listing (Flathub) and sandbox permissions for input devices and the network.
    Both must be built in CI from the promoted commit (the RC's commit, `rc-sha`, ADR 0002). AppImage provides no
    built-in update signing (unverified): publish checksums (and a detached signature once a signing key exists). The
    glibc/distribution baseline of the AppImage is fixed in ADR 0014.
    Linux builds are published now **without hardware acceptance** (owner decision 2026-12-06, tiers in ADR 0013): the
    README and every release note label them "not tested on hardware" until the owner's dual-boot laptop becomes the
    Linux acceptance machine.

### macOS (later)

11. Not in scope until a Mac is available for acceptance (ADR 0013). When added: a Developer ID signed and notarized
    application (requires the paid Apple developer programme; notarization rules unverified here), distributed as a
    DMG.

### Updates

12. The desktop app may check the GitHub releases API of this repository for a newer version, at most once per start
    and only when the user enabled the check (default off until the owner reviews LGPD; ADR 0011 for storage of the
    setting). The check sends no identifier, no installed-component list and no telemetry.
13. The app must never download or install an update without an explicit user action. It shows the new version, its
    release notes and a link to the release page; downloading the installer stays a browser action at first.
14. Android keeps its behaviour: Play updates the Play flavor; the GitHub flavor links to the releases page.
15. RC builds are shown only to users who opted into the RC channel in settings.

## Alternatives considered

- **MSIX only.** Rejected for now: see Decision 3.
- **Portable ZIP only.** Rejected: no uninstaller, no shortcuts, harder updates; kept as a second artifact.
- **Self-signed certificate.** Rejected: users would have to import it into their trust store, which is worse security
  advice than a SmartScreen warning.
- **Auto-updater with silent install.** Rejected: violates the consent rule and widens the attack surface; an
  unattended updater needs a signature check the project cannot yet guarantee.
- **Telemetry-based update or crash reporting.** Rejected until LGPD review; the preferred idea is a local report the
  user can attach to an issue.
- **Distribute only through stores (Microsoft Store, Flathub).** Rejected for now: review latency and policy risk for a
  streaming client with virtual input devices; may be revisited.

## Consequences

- Positive: a clear, consent-based update path; no change to the owner-only Android area.
- Negative: until signing exists users see SmartScreen warnings on RC and stable desktop builds; after signing they
  still may, until reputation builds (also with EV). The signing choice depends on the owner's eligibility (EV needs an
  organization or sole-proprietor validation) and, for SignPath, on an external approval.
- Negative: the stable's artifact check differs per platform until signing exists (Android rejects `-unsigned`,
  desktop does not); ADR 0002 records the same rule.
- Cost: possible recurring fee (Azure or OV certificate) or a dependency on SignPath Foundation; CI work for the
  installer, verification step and per-platform artifacts; a release page that explains warnings.
- Follow-up: a Linux build job, a Flathub manifest, macOS work after a Mac is available.
- Out of scope here, not open questions of this ADR: a Microsoft Store listing (not planned), iOS distribution and the
  GPL-3 versus App Store question (postponed, ADR 0001), and the LGPD review that must precede any update check enabled
  by default (decision 12 keeps it off).

## Verification

- Until signing exists: CI step that fails the release if `SHA256SUMS.txt` is missing or does not match the assets,
  and a release-notes check for the "not code-signed" and Linux "not tested on hardware" notes.
- After signing exists: CI step that fails the release if an installer or executable is unsigned
  (`signtool verify /pa`) or lacks a timestamp.
- Release checklist: SHA-256 list present; installer installs, upgrades and uninstalls without administrator rights on a
  clean Windows user profile (ADR 0013).
- A test or review rule that the update check makes exactly one HTTPS request, to the GitHub API, with no query
  parameters other than those the API needs, and only when enabled.
- `git diff` shows no change to `SELENE_KEYSTORE_*` handling, `play.yml` or the `nonRoot_play` flavor in desktop PRs.

## Open questions

- Which Windows signing option (the single open question of this ADR): the owner is evaluating an EV certificate.
  To confirm with the chosen CA before buying: whether the owner qualifies (organization or sole proprietor), the
  price with the cloud-HSM signing service, and that the service works from GitHub-hosted runners. OV, SignPath
  Foundation and Azure Artifact Signing (US/Canada individuals) remain the alternatives.
