# Core support

The Qv2ray executable does not embed a proxy core, and an ordinary source build
does not download or bundle one. **Xray-core is the default core**;
V2Ray-core v5 (v2fly) is the only selectable alternative. Legacy V2Ray-core v4
support has been removed from the source, settings migration, validation and
packaging.

## Bundled portable cores

The Windows x64 portable archive and the Linux x64 portable packages
(`.AppImage` / `.tar.zst`) are exceptions to the user-supplied rule. They are
built by [`packaging/windows/package-portable.mjs`](../packaging/windows/package-portable.mjs)
and [`packaging/linux/package-portable.mjs`](../packaging/linux/package-portable.mjs)
from their pinned core manifests:

| Platform | Implementation | Pinned release | Executable in the package |
|---|---|---|---|
| Windows x64 | Xray-core (default) | `v26.11.9` | `core/xray/xray.exe` |
| Windows x64 | V2Ray-core v5 (v2fly) | `v5.53.0` | `core/v2ray-v5/v2ray.exe` |
| Linux x64 | Xray-core (default) | `v26.11.9` | `usr/share/qv2ray/core/xray/xray` |
| Linux x64 | V2Ray-core v5 (v2fly) | `v5.53.0` | `usr/share/qv2ray/core/v2ray-v5/v2ray` |

Each directory also contains the matching `geoip.dat` and `geosite.dat`. The
archives are checksum-verified during packaging, and the Windows `.7z` and NSIS
installer both come from the same installed runtime tree. There is no
`core/v2ray-v4` directory and no legacy v4 entry in `cores.json`. See
[`packaging/windows/README.md`](../packaging/windows/README.md) for the selection
steps and update procedure. The Linux AppImage and `.tar.zst` come from the same
staged runtime tree as well; their core paths are relative to that tree. See
[`packaging/linux/README.md`](../packaging/linux/README.md) for the checksum
pins, package layout and update procedure. macOS, Debian packages and ordinary
source builds still need a core supplied by the user or packager.

## Defaults

For a source build or installation without bundled cores, the defaults are:

| Setting | Default |
|---|---|
| Core implementation | Xray-core |
| Core executable | `<configdir>/vcore/xray` (`xray.exe` on Windows) |
| Core assets | `<configdir>/vcore/` |

New configurations using the user-managed default location expect:

```text
<configdir>/vcore/xray
<configdir>/vcore/geoip.dat
<configdir>/vcore/geosite.dat
```

`<configdir>` is Qv2ray's configuration directory (shown in the About page).

The Linux portable workflow compiles with `-DQV2RAY_BUNDLED_CORES=ON`. With that
option, a **new** configuration defaults its core executable to
`<appdir>/usr/share/qv2ray/core/xray/xray` and its core assets to
`<appdir>/usr/share/qv2ray/core/xray/`, where `<appdir>` is the extracted tar
directory or the AppImage mount. Existing configurations are not migrated in
general. However, if a saved core or assets path points inside an AppImage's
temporary mount (`.mount_*` or `appimage_extracted_*`), startup rebases that
bundled path to the current AppImage mount and persists the update. Other saved
paths, including user-selected cores and fixed tar.zst paths, are kept
unchanged. The bundled v2fly executable can be selected
manually under **Preferences → Kernel Settings**.

## Installing Xray-core

1. Download the release for your platform from
   [XTLS/Xray-core releases](https://github.com/XTLS/Xray-core/releases).
2. Extract `xray` (or `xray.exe`) together with `geoip.dat` and `geosite.dat`
   into `<configdir>/vcore/`.
3. Open **Preferences → Kernel Settings**, make sure **Core Implementation** is
   `Xray-core (default)`, then press **Check Core Settings**.

The release archive's binary name and the default executable name are both
`xray`; the executable does not need to be renamed. Qv2ray sets both
`XRAY_LOCATION_ASSET` and `v2ray.location.asset` when it starts a core, so geo
data next to the binary is found automatically.

On Unix-like systems the extracted binary must be executable (`chmod +x xray`).
Qv2ray refuses to launch a core without the owner execute bit, and macOS may
also require clearing the quarantine attribute for downloaded archives.

## Supported core implementations

| Core implementation | Version command | Run command | Config check command |
|---|---|---|---|
| Xray-core (default) | `--version` (`version` is also accepted) | `run -c <config>` | `run -test -c <config>` |
| V2Ray-core v5 (v2fly) | `version` | `run -c <config>` | `test -c <config>` |

The v5 command line differs from the Xray dialect: v5 uses the
`version`, `run` and `test` subcommands, so Qv2ray no longer relies on the old
compile-time `QV2RAY_USE_V5_CORE` switch. The implementation is selected at
runtime in **Preferences → Kernel Settings → Core Implementation**.

To use v2fly's new core, install the v5 release from
[v2fly/v2ray-core releases](https://github.com/v2fly/v2ray-core/releases) as
`<configdir>/vcore/v2ray` (or `v2ray.exe`), then select **V2Ray-core v5
(v2fly)**. Keep `geoip.dat` and `geosite.dat` in the same directory.

Qv2ray also validates that the version output identifies the selected
implementation. If the selected implementation and executable do not match,
**Check Core Settings** and connection startup report the mismatch instead of
launching the core with incompatible arguments.

Version probing is dialect-safe: Qv2ray probes `--version` first for Xray and
only queries the v5 `version` subcommand when `--version` is rejected. This
still distinguishes Xray from v2fly v5. Legacy v4 binaries are rejected with a
clear version-mismatch error and are never launched with a v5 command line.
The version banner of a custom or forked core must still contain `Xray` or
`V2Ray` to pass validation.

For builds that ship an executable whose filename does not contain `xray` or
`v2ray`, packagers can set `-DQV2RAY_DEFAULT_CORE_TYPE=xray` or `v2ray-v5`
together with `QV2RAY_DEFAULT_VCORE_PATH`. The default `auto`
infers the implementation from the default executable name.

## Upgrading from an older Qv2ray configuration

Configuration format version 14 is migrated to version 15 on startup. Existing
kernel paths are preserved:

- a path whose executable name contains `xray` selects Xray-core;
- a path whose executable name contains `v2ray` keeps using V2Ray-core v5;
- a missing or unrecognised path uses the new Xray-core default.

Config format 14 was in use for both legacy v4 and v5 eras, so migration maps
a `v2ray` executable to V2Ray-core v5. A v4 binary presented as v5 is rejected
by validation. Config format 15 could also persist the removed v4 selection as
the integer `2`; current builds normalize that value (and any other unknown
core value) to Xray-core and save it back on startup. Persisted values `0`
(Xray-core) and `1` (V2Ray-core v5) are unchanged.

To use Xray-core on an existing installation, install the Xray binary and select
**Core Implementation → Xray-core (default)** and the new executable path in
**Preferences → Kernel Settings**.

Configurations saved by this version use format version 15. Older Qv2ray builds
refuse to load a newer configuration format, so downgrading requires restoring
a backed-up configuration or resetting it.

## Configuration notes

Xray-core shares the V2Ray configuration format for the features Qv2ray
generates (inbounds, routing, DNS, stats/API, TLS and VMess/VLESS outbounds).
Modern Xray releases have removed legacy XTLS transports and flows:

- Use **TLS** as the stream security together with the VLESS flow
  `xtls-rprx-vision` (or `xtls-rprx-vision-udp443`); the VLESS editor offers
  these flows, and share-link import/export preserves them.
- For Xray-core, a profile stored with legacy `security=xtls` plus
  `xtls-rprx-vision` is automatically normalized to a TLS stream at generation
  time. `allowInsecure` is also disabled (set to `false`) for Xray-core because
  current Xray releases reject it; use certificate pinning for self-signed
  servers. Other legacy XTLS flows are rejected by current Xray releases;
  update those profiles to TLS/Vision before connecting.
- Recent Xray releases reject plaintext VLESS outbounds to public domains
  unless TLS/REALITY (or VLESS encryption) is configured. Loopback and private
  addresses are still allowed; use TLS for public VLESS servers.
- REALITY-specific settings are not exposed by the classic profile editors.
  Editing a REALITY profile through those editors can drop fields that Qv2ray
  does not model; keep such profiles in a JSON editor or preserve them until a
  dedicated REALITY editor is available.

v2fly V2Ray-core v5 accepts the configuration Qv2ray generates, including
legacy `security=xtls` streams and the older XTLS flows; it does not require the
Xray-specific normalization. v5 deprecates the root `fakedns` object, but
Qv2ray emits a complete non-empty object, which v5 accepts.
