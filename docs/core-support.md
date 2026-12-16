# Core support

Qv2ray ships no proxy core. The core executable and its geo data are supplied by
the user. **Xray-core is the default core**; V2Ray-core v5 (v2fly) and
V2Ray-core v4 are selectable alternatives.

## Defaults

| Setting | Default |
|---|---|
| Core implementation | Xray-core |
| Core executable | `<configdir>/vcore/xray` (`xray.exe` on Windows) |
| Core assets | `<configdir>/vcore/` |

New installations therefore expect:

```text
<configdir>/vcore/xray
<configdir>/vcore/geoip.dat
<configdir>/vcore/geosite.dat
```

`<configdir>` is Qv2ray's configuration directory (shown in the About page).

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
| V2Ray-core v4 | `--version` | `-config <config>` | `-test -config <config>` |

The v5 command line differs from both the v4 and Xray dialects: v5 uses the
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

Version probing is dialect-safe: V2Ray v4 treats a bare `version` argument as a
request to start the server, so Qv2ray probes `--version` first and only queries
the `version` subcommand when `--version` is rejected. V2Ray v5 rejects
`--version` immediately, while v4 and Xray accept it. This means selecting v4
for a v5 executable, or v5 for a v4 executable, produces a mismatch error
instead of starting the wrong command. The version banner of a custom or forked
core must still contain `Xray` or `V2Ray` to pass validation.

For builds that ship an executable whose filename does not contain `xray` or
`v2ray`, packagers can set `-DQV2RAY_DEFAULT_CORE_TYPE=xray`, `v2ray-v5`, or
`v2ray-v4` together with `QV2RAY_DEFAULT_VCORE_PATH`. The default `auto`
infers the implementation from the default executable name.

## Upgrading from an older Qv2ray configuration

Configuration format version 14 is migrated to version 15 on startup. Existing
kernel paths are preserved:

- a path whose executable name contains `xray` selects Xray-core;
- a path whose executable name contains `v2ray` keeps using V2Ray-core v5;
- a missing or unrecognised path uses the new Xray-core default.

Existing V2Ray-core v4 installations should select **V2Ray-core v4** explicitly
after upgrading. Config format 14 was in use for both the v4 and v5 eras, so
migration cannot tell them apart by filename and maps a `v2ray` executable to
V2Ray-core v5; if a v4 binary is presented as v5, validation reports the version
mismatch immediately and you can switch implementations.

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
