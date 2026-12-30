# Windows x64 portable package with bundled Xray core

The normal CMake build only builds qxray itself. To produce the portable
Windows x64 package with the bundled Xray-core, use:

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
4. Extracts the pinned core into a dedicated top-level directory under
   `core/`, outside the `config/` directory:

| Core implementation | Executable in package | Assets directory |
|---|---|---|
| Xray-core (default) | `core/xray/xray.exe` | `core/xray` |

The core has its own matching `geoip.dat` and `geosite.dat`; the official
release files are kept together with their executables. The generated archive
is written to `build/artifacts/qxray-<version>-Windows-x64-Portable.7z` together with a
`.sha256` checksum file. The same `core` tree is also synchronized to
`build/deployment/core` so the local build works without an extra copy step.
The local `config` directory is reserved for settings and is never included in
the archive.

## Optional V2Ray-core v5

On Windows, new installations default to Xray-core at `core/xray/xray.exe`
relative to the qxray executable, with assets in `core/xray`. To use
V2Ray-core v5, download the official v2fly v5 release separately, place its
executable and `geoip.dat`/`geosite.dat` in a user-managed directory, then open
**Preferences → Kernel Settings**, choose **V2Ray-core v5 (v2fly)**, set
**Core Executable Path** and **Core Assets Directory**, and press **Check Core
Settings**.

V2Ray-core v5 is optional and is not bundled in the portable archive or NSIS
installer. Legacy v2fly v4 binaries are not supported; selecting one as v5 is
reported as a version mismatch by qxray.

## Updating bundled core versions

Update the version, URL, SHA-256 digest and destination in `cores.json`, then
run the packaging command again. Use the official `.dgst` file published with
each release to confirm the pinned digest. The script can use another 7-Zip
binary through the `qxray_SEVENZIP` environment variable.
