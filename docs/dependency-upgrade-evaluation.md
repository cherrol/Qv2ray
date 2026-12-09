# Dependency upgrade evaluation (2026-12-09)

This note records the `security/2026-12-hardening` evaluation of the remaining
vendored dependencies: the Qv2ray-maintained forks, `libuv`, `uvw` and
`SingleApplication`. It is the evidence behind the pins in `SECURITY.md` and
`sbom.cdx.json`.

## Outcome

| Component | Previous pin | Evaluated revision | Decision |
|---|---|---|---|
| SingleApplication | `e99b8df` (v3.1.5 era) | `a218603` / v3.5.6 | Upgraded on this branch; build and tests pass |
| libuv | `e9f29cb` / v1.48.0 | `840404c` / v1.53.0 | Upgraded on this branch; build and tests pass |
| uvw | `58b299e` / v2.9.0 | `3db9e8f` / v2.12.1 | Upgraded on this branch; build and tests pass |
| uvw 3.x | - | `v3.4.0_libuv_v1.48` | Deferred: breaking API rewrite, see below |
| QNodeEditor (custom fork) | `808a7cf` | `808a7cf` (master) | Already at the newest upstream commit; no change |
| PureSource (custom fork) | `a4872c1` | `a4872c1` (master) | Already at the newest upstream commit; no change |
| QJsonStruct (custom fork) | `0241689` (master) | `d997046` (`dev`) | Not usable with the default Qt5 build; see below |
| QvPlugin-Interface (custom fork) | `911c4ad` (`interface-v3`) | `59d72bd` (`interface-v4`), `f576dcd` (`interface-v5`) | Not a drop-in: plugin ABI changes; see below |
| qt-qrcode | `2d57d9c` | `2d57d9c` (master) | Already at the newest upstream commit; no change |
| QCodeEditor | `3271969` | `ed1196a` (master) | Upgraded (4 upstream commits, C++17 build fixes); the submodule is unused by the build |
| qt-android-cmake | not initialized | - | Not used by the Linux/CI build; out of scope |

The "custom forks" maintained under the Qv2ray organisation (`QNodeEditor`,
`PureSource`, `QJsonStruct`, `QvPlugin-Interface`) are therefore either already
current or cannot be moved without a deliberate compatibility project. No
security fixes were found in the branches that cannot be adopted.

## uvw and libuv

`libuv` keeps a stable 1.x C ABI, so the bundled copy can move within 1.x while
`uvw` 2.x continues to wrap the same API. The evaluated combination is
`libuv` v1.53.0 with `uvw` v2.12.1 (the last 2.x release, built against
libuv 1.44.1).

`uvw` 3.x is **not** a pin bump. Between 2.12.1 and 3.4.0 the project renamed
the whole public surface and reworked events:

- `uvw::Loop` / `uvw::TimerHandle` / `uvw::PollHandle` became
  `uvw::loop` / `uvw::timer_handle` / `uvw::poll_handle`.
- Event types moved to the new lowercase scheme (`uvw::TimerEvent` ->
  `uvw::timer_event`, `uvw::PollEvent` -> `uvw::poll_event`, ...).
- The `Flags<>` helper used by `src/components/latency/RealPing.cpp` was
  replaced.
- The 2.9.0 -> 3.4.0 diff touches 110 files and is not source-compatible.

Qv2ray uses uvw in `src/components/latency/` (`DNSBase`, `TCPing`, `RealPing`,
`ICMPPing`, `LatencyTestThread`) and in `test/src/components/latency/`. Moving to
3.x would mean rewriting those files, and is tracked as a separate follow-up
rather than folded into the security pin update.

### Verification

A fresh out-of-tree build was configured against the new pins:

```bash
docker run --rm -v "$PWD":/src -w /src qv2ray-build:22.04 \
  cmake -S . -B build-eval -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON -DUSE_SYSTEM_LIBUV=OFF
docker run --rm -v "$PWD":/src -w /src qv2ray-build:22.04 \
  cmake --build build-eval -j"$(nproc)"
docker run --rm -v "$PWD":/src -w /src/build-eval qv2ray-build:22.04 ctest --output-on-failure
```

Result: the build completed and all 9 CTest cases passed
(`parse_ss_url`, `parse_vmess_url`, `parse_vless_url`, `generation`, `qjsonio`,
`realping`, `startup_arguments`, `redaction`, `icmp_sequence`).

Ubuntu 22.04's shared gRPC package does not pull in `libprotobuf` through its
pkg-config `--libs` for direct protobuf symbols. The local verification build
therefore also passes `-DCMAKE_EXE_LINKER_FLAGS=-lprotobuf` and
`-DCMAKE_CXX_STANDARD_LIBRARIES=-lprotobuf`; this is a link-flag detail of the
verification container, not a consequence of the uvw/libuv bump.

## Why the remaining custom forks stay pinned

### QJsonStruct

The `dev` branch (`d997046`, 2021-04-23) is a rewrite around `Q_GADGET` and the
new `QJS_Prop<T>` property type. Its header starts with:

```cpp
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#error "QJsonStruct does not support Qt version lesser than 6.0.0."
#endif
```

The default build is Qt5 (`QV2RAY_QT6=OFF`), and the core serialization models
use the old `JSONSTRUCT_REGISTER` / `JADD` API. The `dev` branch cannot be
adopted without also moving the build to Qt6 and rewriting the model layer.
`master` (`0241689`) is still the newest Qt5-compatible commit.

### QvPlugin-Interface

The plugin interface is an ABI contract. `interface-v3` (`911c4ad`) is what the
core and the built-in protocol/subscription plugins compile against. The newer
`interface-v4` and `interface-v5` branches change that contract; `interface-v5`
is the line that merged into the upstream Qv2ray rework. Bumping the submodule
would require rebuilding every plugin against the new ABI, so it is a separate
migration.

### QNodeEditor, PureSource, qt-qrcode

`git ls-remote` shows no commit newer than the current pin on the maintained
branch of any of these repositories. `QNodeEditor` additionally has no newer
tag than the checked-out `master` tip. There is nothing to upgrade.

### QCodeEditor

The upstream `master` tip (`ed1196a`, 2023-03-20) is four commits ahead of the
old pinned `cpeditor-v6.4` branch head; those commits move the project to C++17
and apply small API/build cleanups. The submodule is not referenced by any
source file or CMake target in this tree, so the update has no build impact.
It was still moved to `master` so the remaining submodule pins are not years
behind their upstream branch. Removing the unused submodule is a possible
future cleanup.

## Follow-ups

1. Port `src/components/latency/` and the latency tests to the uvw 3.x API, then
   move `uvw` to 3.4.0 (or newer) and re-run the full build/test matrix.
2. Consider removing the unused `QCodeEditor` submodule.
3. When the project moves to Qt6, evaluate the QJsonStruct `dev` rewrite and the
   `interface-v5` plugin ABI together.
