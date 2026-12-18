# Dependency upgrade evaluation and completed migration (2026-12)

This note began as the `security/2026-12-hardening` evaluation of the remaining
vendored dependencies: the Qv2ray-maintained forks, `libuv`, `uvw` and
`SingleApplication`. The migration has since been completed on Windows x64 with
Qt 6.12.1 and validated for the Linux build, test and Debian package baseline on
Debian 13 (trixie) with Qt 6.8.2; `SECURITY.md` and `sbom.cdx.json` remain the
authoritative current inventory. Earlier interim evaluations on Qt 5 are retained
here only as historical rationale.

## Outcome

| Component | Previous pin | Current revision | Result |
|---|---|---|---|
| SingleApplication | `e99b8df` (v3.1.5 era) | `a218603` / v3.5.6 | Upgraded and vendored as a reviewed source snapshot |
| libuv | `e9f29cb` / v1.48.0 | `840404c` / v1.53.0 | Upgraded; built and tested with uvw 3.4.0 |
| uvw | `58b299e` / v2.9.0 | `d32ddd2` / `v3.4.0_libuv_v1.48` | Call sites migrated; build and runtime tests pass |
| QNodeEditor (custom fork) | `808a7cf` | `808a7cf` (master) | Already at the newest upstream commit; no change |
| PureSource (custom fork) | `a4872c1` | `a4872c1` (master) | Already at the newest upstream commit; no change |
| QJsonStruct (custom fork) | `0241689` (master) | `d9970466` (`dev`) + local compatibility layer | Adopted with Qt 6; legacy model API and serialization semantics preserved; see below |
| QvPlugin-Interface (custom fork) | `911c4ad` (`interface-v3`) | `f576dcd7` (`interface-v5`) + local adapters | Host and both built-in plugin families ported; ABI change documented below |
| qt-qrcode | `2d57d9c` | `2d57d9c` with libqrencode `v4.1.1` | Vendored snapshots; local fixes and upstream pins are recorded beside the source |
| libsemver | in-tree snapshot | semver-utils `2.0.0` (`6ee4892`) | Vendored snapshot; prerelease handling fixes are recorded beside the source |
| QCodeEditor | `3271969` | - | Removed; the unused submodule was not part of the build |
| qt-android-cmake | not initialized | - | Not used by the Linux/CI build; out of scope |

The "custom forks" are maintained under the Qv2ray organisation. QNodeEditor
and PureSource were already current; QJsonStruct and QvPlugin-Interface could
not be used by simply changing a pin, so both were completed as compatibility
projects alongside the move to Qt 6.

## uvw and libuv

`libuv` keeps a stable 1.x C ABI, so the bundled copy remains at v1.53.0 while
`uvw` moves to v3.4.0 (`v3.4.0_libuv_v1.48`, whose release targets libuv 1.48).
The v3 migration was validated against the bundled libuv 1.53.0.

`uvw` 3.x is **not** a pin-only bump. Between v2 and v3.4.0 the project renamed
the whole public surface and reworked events:

- `uvw::Loop` / `uvw::TimerHandle` / `uvw::PollHandle` became
  `uvw::loop` / `uvw::timer_handle` / `uvw::poll_handle`.
- Event types moved to the new lowercase scheme (`uvw::TimerEvent` ->
  `uvw::timer_event`, `uvw::PollEvent` -> `uvw::poll_event`, ...).
- The `Flags<>` helper used by `src/components/latency/RealPing.cpp` was
  replaced.
- The 2.9.0 -> 3.4.0 diff touches 110 files and is not source-compatible.

Qv2ray uses uvw in `src/components/latency/` (`DNSBase`, `TCPing`, `RealPing`,
`ICMPPing`, `LatencyTestThread`) and in `test/src/components/latency/`. Those call
sites now use lowercase handles, resource handles created by the owning loop,
typed event flags and the v3 close/reset lifetime rules. The latency tests run
local TCPing and HTTP-proxy RealPing checks on a real uvw event loop.

## Completed compatibility migrations

### QJsonStruct

The `dev` branch (`d9970466`, 2021-04-23) is a Qt 6 rewrite around `Q_GADGET`
and the new `QJS_Prop<T>` property type. Its header rejects Qt versions older
than 6. If it were used directly, the model layer would have to be rewritten:
`QJS_PLAIN_JSON` does not preserve the legacy `A`/`B` options, default-value
omission or unknown-field retention used throughout Qv2ray.

The migration keeps the existing model declarations working while selecting the
dev code base. A local compatibility layer in `3rdparty/QJsonStruct` provides
the legacy property/registration API and serialization behaviour on Qt 6, and
also retains the fixes for dangling JSON indexing and string-literal object
keys. The new `QJS_*` API is available to future model code. The separately
added compatibility test covers legacy macro registration, default omission,
raw/unknown-field handling and round trips.

### QvPlugin-Interface

The plugin interface is an ABI contract. `interface-v3` (`911c4ad`) was what the
old host and built-in protocol/subscription plugins compiled against.
`interface-v5` (`f576dcd7`) removes the old processor base, reorganises headers,
changes plugin metadata, component/handler interfaces and editor ownership, and
is the line that merged into the upstream Qv2ray rework.

The host, built-in protocol plugin and built-in subscription adapters were
ported together. The host converts plugin calls at the v5 boundary to the
existing internal model and settings formats. Built-in editors use a compatibility
base layer, and subscription adapters expose both the v5 provider interface and
the legacy decoder result for existing configuration handling. These adapters
do not make v3 binaries compatible: third-party plugins must be rebuilt against
the v5 headers and ABI.

### QNodeEditor and PureSource

`git ls-remote` showed no commit newer than the current pin on the maintained
branch of these repositories. `QNodeEditor` has no newer tag than the checked-out
`master` tip. No source change was required.

### Additional vendored snapshots

`qt-qrcode`, `libsemver`, `SingleApplication`, `QJsonStruct` and
`QvPlugin-Interface` are tracked as reviewed vendored source snapshots rather
than mutable submodule checkouts. Their upstream release or commit, license
and local changes are recorded beside the sources and in
`tools/security/dependency-pins.json`. The unused QCodeEditor and
qt-android-cmake submodule references were removed.

## Follow-up cleanup: V2Ray-core v4 and prebuilt libs

After the Qt 6 and dependency migration, the obsolete runtime and repository-local
prebuilt libraries were removed:

- The persisted core setting now accepts only Xray-core and V2Ray-core v5.
  Removed v4 values (including the integer `2`) and other unknown values are
  normalized to Xray-core and saved on the next successful settings load.
  Version validation rejects a v4 executable presented as v5 instead of launching
  it with incompatible arguments. Configuration format version remains 15.
- Source branches, translatable UI choices, tests, the metainfo document, Windows
  core manifest, security inventory and SBOM generator no longer include v4.
  `packaging/windows/cores.json` is the single source for bundled core versions;
  the SBOM now records its pinned Xray-core and v2fly v5 entries with their
  source URLs, SHA-256 digests and install paths instead of the former generic
  “external runtime” note.
- The obsolete `libs/setup-libs.sh`, `libs/deps-checksums.txt`, `libs/deps`,
  `libs/tools`, `libs/x64-windows` and `libs/Qt` trees were deleted. The CMake
  Windows fallback to `libs/x64-windows` and stale Android path definitions for
  `libs/tools` were removed. Windows dependencies come only from the locked vcpkg
  manifest/overlays or an explicitly configured dependency prefix; no download or
  build step recreates the old libraries.
- Stale `v2ray-v4` copies under `build/` and old `pre.1`/`pre.2` artifacts were
  removed. The refreshed portable archive contains 107 entries and only
  `core/xray/xray.exe` and `core/v2ray-v5/v2ray.exe` as proxy core executables.
  The updated Windows installer workflow now adds the same verified `core`
  directory to the CPack staging tree and checks the installer payload before
  publishing it.

## Verification and remaining validation

The final Windows x64 build was configured from scratch with Qt 6.12.1 (Core,
Gui, Network, Widgets, Svg and Tools/Linguist), vcpkg runtime dependencies,
CMake 4.5.1, Ninja 1.13.2 and VS 2022. The main executable, both built-in v5
plugins and the test targets built successfully. All **18 CTest targets** passed,
including the QJsonStruct compatibility, VLESS parsing, real latency-loop and
Clash subscription tests. A real GUI launch loaded both "Builtin Protocol
Support" and "Builtin Subscription Support" adapters and initialized the
config/gRPC components. Windows test runs need the Qt and vcpkg DLL directories
on `PATH`; the local run also used an isolated short `TEMP`/`TMP` directory
because `QTemporaryDir` failed in the user-level temp directory.

After the v4 and prebuilt-library cleanup, the Windows x64 tree was incrementally
rebuilt, installed and tested again: all 18 CTest targets passed. The portable
archive was regenerated and its file list inspected; the generated SBOM records
both bundled cores and passes `dependency_audit.py check-sbom`. The archival package
smoke launch predates this cleanup; the post-cleanup evidence is the successful
build/install, tests and archive inspection.

The Qt 6 requirement is now enforced by `CMakeLists.txt`, with **Qt 6.8** as the
minimum supported release. The CMake build matrix and Windows installer remain
pinned to Qt 6.12.1 with the vcpkg Windows runtime, while the restored Debian
package workflow builds natively on Debian trixie (Qt 6.8.2) and Debian unstable
(Qt 6.11.2) with each distribution's Qt; Ubuntu 24.04's Qt 6.4 is too old and is
not targeted. The obsolete Azure Pipelines recipe pinned to macOS 10.14 and
Qt 5.15.1 was removed instead of leaving a second, incompatible build path; the
CMake Qt 5 fallback branches were removed as well.

On Debian 13 (trixie) the tree was configured with Qt 6.8.2, gcc 14.2.0,
CMake 3.31.6, Ninja 1.12.1 and the distribution gRPC 1.51.1 / Protobuf 3.21.12 /
cURL 8.14.1 / OpenSSL 3.5.9 packages. The test-enabled build compiled 365 targets
and the packaging build compiled 282 targets, both with 0 errors; all 20 CTest
targets passed in 2.75 s (Linux adds `kernel_validation` and
`icmp_sequence` to the 18 Windows tests). This environment also required the GCC
conformance fix moving `Q_DECLARE_METATYPE` out of the plugin-interface namespace
and CMake fallbacks from CONFIG to the built-in `FindCURL`/`FindProtobuf` modules
for the Debian packages. `dpkg-buildpackage -us -uc -b` produced
`qv2ray_3.0.0~pre.4-1_amd64.deb` (1.8 MB) and its automatically generated
debug-symbol package; `lintian` reported zero tags (including pedantic),
`appstreamcli validate-tree --no-net` and `desktop-file-validate` passed, and a
headless smoke run printed `qv2ray 3.0.0-pre.4`, loaded both built-in v5 plugins
and translations, created its configuration and exited cleanly. The Debian
unstable build, the Linux/macOS build matrices (Qt 6.12.1), cloud packaging, the
Windows rebuild after these changes and a fresh OSV audit against the updated pins
were **not executed** as part of this local verification. See
[`build-toolchain.md`](build-toolchain.md) for reproducible commands.
