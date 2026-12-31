# Security policy and dependency management

The original upstream qxray project was archived on 2021-08-17. This maintained
tree carries the 2026 Qt 6 and dependency migration; there is still no guaranteed
response time or long-term support commitment. The dependency, SCA and SBOM
machinery below is provided so maintainers can keep the tree auditable. Security
reports are welcome, but fixes are best-effort.

## Dependency policy

- Third-party source is either a git submodule in `.gitmodules` or a reviewed vendored
  snapshot recorded in `tools/security/dependency-pins.json`. Submodule commits are part
  of the repository history; vendored snapshots record their upstream release/commit
  and local patches beside the source. Neither is resolved from a mutable branch at
  build time.
- **Qt 6.8** is the minimum supported Qt release. The CMake build matrix and
  Windows installer use the pinned Qt **6.12.1** toolchain (with the pinned
  CMake 4.5.1 / Ninja 1.13.2 wheels), while the Debian package workflow builds on
  Debian trixie with the distribution's Qt 6.8.2 and on Debian unstable with that
  suite's Qt. Qt 5 is no longer a supported build target.
- Windows x64 dependencies are built from the locked [vcpkg manifest](vcpkg.json)
  and [configuration](vcpkg-configuration.json), with reviewed overlays in
  `packaging/vcpkg-overlay/`. The earlier prebuilt `qxray-deps@release` bundle and
  the former prebuilt downloader under `libs/` have been removed. Windows
  dependencies come only from the manifest/overlays or an explicitly
  configured system dependency prefix; unsupported platforms fail configure.
- The verified build environments are Windows x64 with VS 2022, Qt 6.12.1 and the
  manifest dependencies recorded in `tools/security/dependency-pins.json`, and
  Debian 13 (trixie) with its Qt 6.8.2, gcc 14.2.0, CMake 3.31.6, Ninja 1.12.1
  and distribution gRPC 1.51.1 / Protobuf 3.21.12 / cURL 8.14.1 / OpenSSL 3.5.9
  packages. On Debian trixie the build, all 20 CTest targets, `dpkg-buildpackage`
  packaging, the zero-tag `lintian` checks (including pedantic),
  AppStream/desktop validation and a headless smoke launch were verified. Debian
  unstable is a CI packaging target that uses that suite's Qt (6.11.2 at the time
  of writing) and is not separately pinned; Debian unstable, macOS, cloud
  packaging and a post-change Windows rebuild were not executed in this local
  verification. The Ubuntu 22.04 package list in that file is retained as the
  labelled historical security-audit baseline; it is not a current build
  requirement. Update the pins when the active CI toolchain changes, then
  regenerate the SBOM.
- Upgrades are proposed weekly by `renovate.json` (git submodules and GitHub
  Actions). Submodule upgrades are never auto-merged: build, run `ctest`, and
  regenerate the SBOM first.

## Inventory

| Component | Pin |
|---|---|
| QNodeEditor | submodule `808a7cf0359771a474db17a82cbf631746d8735d` |
| libuv | submodule `840404ce8ba7cc0204be52389a6cfff9f2c90fb6` (v1.53.0) |
| puresource | submodule `a4872c1fb429ed70eb183c3846bcf791bda75459` |
| uvw | submodule `d32ddd297034119c57a255325f43706a11d489a6` (v3.4.0, libuv v1.48 bindings) |
| Active CI Qt | `6.12.1` (build matrix and Windows installer; base, Svg, Tools/Linguist); `6.8.2` (Debian trixie package build, distribution Qt); Debian unstable uses its distribution Qt |
| Windows runtime | [vcpkg manifest](vcpkg.json), baseline `128b6e2fda15c95abecae4d5185bdb97510e2903`, overlay `packaging/vcpkg-overlay/` |
| Verified build environment | Windows x64, VS 2022 v143, CMake 4.5.1, Ninja 1.13.2, Qt 6.12.1, vcpkg `x64-windows`; Debian 13 (trixie) x86_64, gcc 14.2.0, CMake 3.31.6, Ninja 1.12.1, Qt 6.8.2, distribution gRPC 1.51.1, Protobuf 3.21.12, cURL 8.14.1, OpenSSL 3.5.9 (`.deb` build, zero-tag `lintian`, AppStream/desktop validation and headless smoke verified) |
| Windows portable bundled cores | [packaging/windows/cores.json](packaging/windows/cores.json): Xray-core `v26.12.22` (includes `geoip.dat` and `geosite.dat`); V2Ray-core v5 is optional and not bundled |
| Historical security-audit baseline | Ubuntu 22.04 packages in `tools/security/dependency-pins.json`; retained for advisory comparison only |

Vendored source snapshots are tracked as ordinary files and independently listed in
the SBOM:

| Component | Upstream release / commit | Vendored location |
|---|---|---|
| libsemver | semver-utils `2.0.0`, commit `6ee489282f82789867d9e6a20f1ff494264c7d54` | `3rdparty/libsemver` (GPL-3.0-or-later) |
| libqrencode | `v4.1.1`, commit `715e29fd4cd71b6e452ae0f4e36d917b43122ce8` | `3rdparty/qt-qrcode/lib/libqrencode` (LGPL-2.1-or-later) |
| qt-qrcode | `master` commit `2d57d9c6e2341689d10f9360a16a08831a4a820b` | `3rdparty/qt-qrcode` (LGPL-3.0-or-later) |
| SingleApplication | `v3.5.6`, commit `a218603d76a55dddb65b84f2b49ecaa8efc074ea` | `3rdparty/SingleApplication` (MIT) |
| QJsonStruct | `dev` commit `d9970466ae6b51f623f74c54e9480300754763a8` + local Qt 6 compatibility layer | `3rdparty/QJsonStruct` (MIT) |
| QvPlugin-Interface | `interface-v5` commit `f576dcd75331da77142f4c56e73ddd9ef5e2e7f1` + local host/built-in adapters | `src/plugin-interface` (MIT) |

The semver snapshot includes prerelease parsing/comparison fixes, qt-qrcode includes
the binary QR matrix length fix, and SingleApplication's vendored build metadata is
corrected to the `v3.5.6` tag. QJsonStruct and QvPlugin-Interface include the local
Qt 6 compatibility and interface adaptations recorded beside their sources.
See the `UPSTREAM.md` beside the first three snapshots for provenance details.
The unused QCodeEditor and qt-android-cmake submodules are no longer part of the build
or dependency inventory.

qxray itself does not embed a proxy core, and ordinary source builds leave the
runtime to the user. Windows, macOS, Linux portable and Bundled.deb packages
use the official Xray-core archives listed in `packaging/windows/cores.json`,
`packaging/macos/cores.json` and `packaging/linux/dependencies.json`.
Their versions, source URLs, SHA-256 checksums and paths are in the SBOM. V2Ray-core v5 is
supported only as an optional user-supplied core and is not bundled; the removed
`v2ray-v4` entry is neither supported nor packaged. Bundled executables and GEO
data are redistributed under their upstream terms; consult the corresponding
Xray-core and v2fly release notes for those terms and runtime advisories.

The 2026-12 dependency evaluation, including the original uvw 3.x deferral and the
QJsonStruct/QvPlugin-Interface compatibility constraints, is recorded as historical
background in [`docs/dependency-upgrade-evaluation.md`](docs/dependency-upgrade-evaluation.md).
The migration has since updated uvw to v3.4.0, adopted QJsonStruct `dev` through a
compatibility layer that preserves legacy serialization behaviour, and adopted
QvPlugin-Interface v5 with adapted host and built-in plugins. Third-party binary
plugins built for the old v3 ABI must be rebuilt against v5. The inventory above
and the SBOM are authoritative for the current tree.

## SBOM

`sbom.cdx.json` is a deterministic CycloneDX 1.5 document generated from the
project commit, the submodule pins, `tools/security/dependency-pins.json`
(toolchain, vcpkg runtime components, build packages and vendored upstream pins)
and `packaging/windows/cores.json` (bundled Windows portable cores).
Regenerate it after changing any pin:

```bash
python3 tools/security/dependency_audit.py sbom
python3 tools/security/dependency_audit.py check-sbom  # fails when the dependency inventory is stale
```

CI regenerates the SBOM from the checked-out commit and publishes both the
repository SBOM and a Syft-generated `sbom.syft.cdx.json` artifact. `check-sbom`
validates the dependency inventory (submodule pins, CI toolchain and build
packages); it deliberately ignores the recorded project commit and serial
number, because an SBOM committed into the tree necessarily records the parent
commit. Run it before or after committing to confirm the pins are current.

## SCA

- `tools/security/dependency_audit.py osv` queries the public [OSV API](https://osv.dev/)
  for the pinned Ubuntu packages, each submodule commit, and each vendored
  component's upstream commit. Bundled core binaries are recorded in the SBOM
  rather than queried by this local script. It writes an
  `osv-report.json` artifact (paths, versions, severity and references) and is
  read-only: no repository content is uploaded.
- `.github/workflows/security.yml` runs the OSV audit and Trivy
  (`vuln,secret,misconfig`, HIGH/CRITICAL) on every push to `dev`/`master` and
  `security/**` branches, on pull requests, weekly, and on demand. Trivy results
  are uploaded as SARIF.
- OSV/Ubuntu advisories can lag Ubuntu's backported fixes. Treat findings as
  triage candidates: confirm against the Ubuntu security notice for the exact
  package revision before escalating.

Local run (requires network access to `api.osv.dev`):

```bash
python3 tools/security/dependency_audit.py osv --output .cache/security/osv-report.json
```

## Updating dependencies

1. Update the submodule pointer(s), the `vendored_components` source pin(s), or the CI
   version(s); refresh a vendored snapshot's `UPSTREAM.md` and local patches together.
2. Build with a supported Qt 6.8+ toolchain (currently Windows x64 with Qt 6.12.1
   and Debian 13 trixie with Qt 6.8.2 are the locally verified configurations) and
   run the test suite; submodule upgrades must keep the build and `ctest` green.
3. Update `tools/security/dependency-pins.json` and the inventory above when the
   build environment changes.
4. Regenerate `sbom.cdx.json`; for Windows runtime changes update the vcpkg
   manifest/overlay and the `windows_runtime_components` entries together.
5. Run the OSV audit, review new findings, and record accepted risks in the PR.

## Historical SCA baseline (2026-12-09)

An OSV audit of the then-current pins (26 queries: Ubuntu build/verification packages
plus every submodule commit) reported **no findings in the runtime libraries**
(Qt, OpenSSL, libcurl, gRPC, protobuf, zlib, libqrencode). Seven Ubuntu CVE
candidates were reported for build-only tooling (`cmake`, `git`); these are not
shipped in qxray build artifacts and must be triaged against the Ubuntu security
notices for the exact package revisions. The full report is produced by the
command above and uploaded by the `security.yml` workflow.

This baseline predates the Qt 6 and vcpkg migration and is not evidence for the
new pins; rerun `dependency_audit.py osv` after dependency changes.

OSV data reflects upstream advisories and can lag distribution backports; a
finding is a triage candidate, not a confirmed exploitable defect.
