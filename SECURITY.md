# Security policy and dependency management

Qv2ray is archived since 2021-08-17 (`README.md`). There are no regular releases and
no guaranteed response time. The dependency, SCA and SBOM machinery below is
provided so a fork/maintainer can keep the tree auditable without redesigning the
project. Security reports are still welcome, but fixes are best-effort.

## Dependency policy

- Third-party source is pinned through the git submodules in `.gitmodules`. Submodule
  commits are part of the repository history; they are never resolved from a mutable
  branch at build time.
- CI toolchain versions are pinned in the workflow files (`Qt 5.15.2` / `Qt 6.5.3`).
- The Windows prebuilt dependency bundle is fetched from the `Qv2ray-deps` release
  tag `release` and every archive is checked against `libs/deps-checksums.txt`.
  CI runs the download with `QV2RAY_DEPS_REQUIRE_CHECKSUMS=1`.
- The local verification build uses Ubuntu 22.04 and the package versions recorded
  in `tools/security/dependency-pins.json`. Update that file when the build image
  or CI toolchain changes, then regenerate the SBOM.
- Upgrades are proposed weekly by `renovate.json` (git submodules and GitHub
  Actions). Submodule upgrades are never auto-merged: build, run `ctest`, and
  regenerate the SBOM first.

## Inventory

| Component | Pin |
|---|---|
| QCodeEditor | submodule `ed1196a91dd6415c5ad6d0e85a90630e9b3b9f6c` |
| QJsonStruct | submodule `02416895f2f1fb826f8e9207d8bbe5804b6d0441` |
| QNodeEditor | submodule `808a7cf0359771a474db17a82cbf631746d8735d` |
| SingleApplication | submodule `a218603d76a55dddb65b84f2b49ecaa8efc074ea` (v3.5.6) |
| libuv | submodule `840404ce8ba7cc0204be52389a6cfff9f2c90fb6` (v1.53.0) |
| puresource | submodule `a4872c1fb429ed70eb183c3846bcf791bda75459` |
| qt-qrcode | submodule `2d57d9c6e2341689d10f9360a16a08831a4a820b` |
| uvw | submodule `3db9e8f75a4351325e1ea00e17586af2b00cf1ea` (v2.12.1) |
| QvPlugin-Interface | submodule `911c4adbb7b598435162da245ab248d215d3f018` |
| CI Qt5 / Qt6 | `5.15.2` / `6.5.3` |
| Windows dependency bundle | `Qv2ray-deps@release`, SHA-256 in `libs/deps-checksums.txt` |
| Build/verification | Ubuntu 22.04, package versions in `tools/security/dependency-pins.json` |

The V2Ray/Xray core is **not** bundled or pinned by this repository; the user
installs it at runtime and it is outside this SBOM.

The 2026-12 dependency evaluation, including the uvw 3.x deferral and the
QJsonStruct/QvPlugin-Interface compatibility constraints, is recorded in
[`docs/dependency-upgrade-evaluation.md`](docs/dependency-upgrade-evaluation.md).

## SBOM

`sbom.cdx.json` is a deterministic CycloneDX 1.5 document generated from the
project commit, the submodule pins and `tools/security/dependency-pins.json`.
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
  for the pinned Ubuntu packages and each submodule commit. It writes an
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

1. Update the submodule pointer(s) or the CI version(s).
2. Build with the verification container and run the test suite; submodule
   upgrades must keep at least the Linux Qt5 build and `ctest` green.
3. Update `tools/security/dependency-pins.json` and the inventory above when the
   build environment changes.
4. Regenerate `sbom.cdx.json`; update `libs/deps-checksums.txt` together with any
   change to the prebuilt dependency bundle.
5. Run the OSV audit, review new findings, and record accepted risks in the PR.

## SCA baseline (2026-12-09)

An OSV audit of the pins above (26 queries: Ubuntu build/verification packages
plus every submodule commit) reported **no findings in the runtime libraries**
(Qt, OpenSSL, libcurl, gRPC, protobuf, zlib, libqrencode). Seven Ubuntu CVE
candidates were reported for build-only tooling (`cmake`, `git`); these are not
shipped in Qv2ray build artifacts and must be triaged against the Ubuntu security
notices for the exact package revisions. The full report is produced by the
command above and uploaded by the `security.yml` workflow.

OSV data reflects upstream advisories and can lag distribution backports; a
finding is a triage candidate, not a confirmed exploitable defect.
