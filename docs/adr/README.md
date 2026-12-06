# Architecture decision records

An architecture decision record (ADR) is a short document that states one decision about how Selene is built, the forces
behind it, the alternatives that were rejected and how we will know it is followed. ADRs are written in English and live
in this folder, one file per decision, named `NNNN-kebab-title.md`. Numbers are never reused.

## Statuses

- **Proposed**: written and under review by the owner; not binding yet.
- **Accepted**: approved by the owner; the Decision section is the rule for new work.
- **Superseded**: replaced by a later ADR, which is named in the header; the old file is kept for history.

## How to add or change one

1. Copy the template below into `docs/adr/NNNN-title.md` with the next free number and status `Proposed`.
2. Ground every claim about the code in real paths, and mark any external fact you could not verify as `(unverified)`.
3. Open a pull request to `develop` that changes only `docs/` (it does not queue a release candidate).
4. When the owner approves, set the status to `Accepted` in the same or a follow-up pull request.
5. To change a decision, write a new ADR, set the old one to `Superseded by ADR NNNN`, and link them both ways.

```markdown
# ADR NNNN: <title>

- Status: Proposed
- Date: YYYY-MM-DD
- Deciders: <names>
- Issue: <issue>
- Related: ADR NNNN, ...

## Context
## Decision
## Alternatives considered
## Consequences
## Verification
## Open questions
```

## Index

| ADR | Title | Status |
|---|---|---|
| [0001](0001-monorepo-scope.md) | Monorepo scope and repository rule | Accepted |
| [0002](0002-release-train.md) | Release train | Accepted |
| [0003](0003-core-and-c-facade.md) | Qt-free core, C facade, HTTP/TLS/crypto | Accepted |
| [0004](0004-cmake-everywhere.md) | CMake everywhere with presets | Accepted |
| [0005](0005-toolchains.md) | Toolchains | Accepted |
| [0006](0006-dependencies-vcpkg.md) | Dependencies: vcpkg manifest with pinned baseline | Accepted |
| [0007](0007-language-style-analysis-warnings.md) | Language standard, code style, static analysis, warnings policy | Accepted |
| [0008](0008-testing-strategy.md) | Testing strategy | Accepted |
| [0009](0009-pull-request-ci.md) | Pull-request CI and its run-time budget | Accepted |
| [0010](0010-signing-packaging-updates.md) | Signing, packaging and updates | Accepted |
| [0011](0011-key-storage-config-i18n-api-versioning.md) | Pairing key storage, config format, i18n, core API versioning | Accepted |
| [0012](0012-stream-window-and-qml-ui.md) | Stream window vs QML UI, Qt version policy | Accepted |
| [0013](0013-acceptance-hardware.md) | Acceptance hardware | Accepted |
| [0014](0014-desktop-platform-stack.md) | Desktop platform stack: decode, audio, input, discovery, logging | Accepted |
