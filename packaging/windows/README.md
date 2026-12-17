# Windows x64 portable package with bundled cores

The normal CMake build only builds Qv2ray itself. To produce the portable
Windows x64 package that includes every core implementation supported by the
application, use:

```powershell
node packaging/windows/package-portable.mjs
```

The script:

1. Reads the pinned core versions, download URLs and SHA-256 digests from
   [`cores.json`](cores.json).
2. Downloads any missing official Windows x64 archives into
   `build/core-downloads` and verifies their SHA-256 before use.
3. Copies the runtime from `build/deployment` into a clean staging directory,
   excluding `config` and logs so private profiles never enter the archive.
4. Extracts all supported cores into dedicated top-level directories under
   `core/`, outside the `config/` directory:

| Core implementation | Executable in package | Assets directory |
|---|---|---|
| Xray-core (default) | `core/xray/xray.exe` | `core/xray` |
| V2Ray-core v5 (v2fly) | `core/v2ray-v5/v2ray.exe` | `core/v2ray-v5` |

Each core has its own matching `geoip.dat` and `geosite.dat`; the official
release files are kept together with their executables. The generated archive
is written to `build/artifacts/Qv2ray-<version>-Windows-x64.7z` together with a
`.sha256` checksum file. The same `core` tree is also synchronized to
`build/deployment/core` so the local build works without an extra copy step.
The local `config` directory is reserved for settings and is never included in
the archive.

## Selecting a bundled core

On Windows, new installations default to Xray-core at `core/xray/xray.exe`
relative to the Qv2ray executable, with assets in `core/xray`. To use
V2Ray-core v5, open
**Preferences → Kernel Settings**, choose the matching **Core Implementation**,
set **Core Executable Path** to the executable in the table above and
**Core Assets Directory** to that core's directory, then press **Check Core
Settings**.

The bundled V2Ray executable is v2fly v5. Legacy v2fly v4 binaries are not
supported; selecting one as v5 is reported as a version mismatch by Qv2ray.

## Updating bundled core versions

Update the version, URL, SHA-256 digest and destination in `cores.json`, then
run the packaging command again. Use the official `.dgst` file published with
each release to confirm the pinned digest. The script can use another 7-Zip
binary through the `QV2RAY_SEVENZIP` environment variable.
