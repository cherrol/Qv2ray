# Windows x64 packages with bundled Xray core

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

Both Windows workflows extract their final package and run
`node packaging/windows/test-runtime.mjs <extracted-directory>`.
The test starts the client without Qt or build tools on the system path,
checks the installed versions and asks Xray to validate a local configuration
that uses both GEO databases. It does not install the application or start a proxy.

## Signing the Windows installer

The NSIS installer is the file checked by SmartScreen when users start setup.
Use a publicly trusted code signing identity consistently across releases.
Windows can then display the verified publisher. A new file or publisher can
still trigger a [SmartScreen reputation warning](https://learn.microsoft.com/windows/apps/package-and-deploy/smartscreen-reputation).
These steps sign the final installer only. They leave the portable archive
and bundled executables unchanged.

### Local build or existing installer

Install the Windows SDK Signing Tools and make the code signing certificate
and its private key available to the current user. A hardware token can
provide the key. Select the certificate by its thumbprint in PowerShell.

```powershell
Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
    Select-Object Subject, Thumbprint, HasPrivateKey, NotAfter
$env:QXRAY_SIGNING_THUMBPRINT = '<40 hex digits from Thumbprint>'
```

To sign an existing trusted build, keep the original `.exe` and `.exe.sha256`
together. This command checks the digest and signs a copy, with no rebuild.

```powershell
node packaging/windows/package-installer.mjs --sign-existing build/artifacts/qxray-3.0.6-Windows-x64-Installer.exe
Get-AuthenticodeSignature build/artifacts/signed/qxray-3.0.6-Windows-x64-Installer.exe
```

Distribute the executable **and its new checksum** from the adjacent
`signed/` directory. The original files stay in place. To build a new signed
installer after portable staging, run the following command.

```powershell
node packaging/windows/package-installer.mjs --require-signature
```

Setting `QXRAY_SIGNING_THUMBPRINT` enables signing automatically.
`--require-signature` also stops the build if the variable is missing.
Without either, the packager warns and produces an unsigned development build.
SignTool signs after the last NSIS pass, using SHA-256 and an RFC 3161
timestamp. Signature verification and timestamp checks must succeed before
writing the artifact and its checksum. To override SDK discovery or the
timestamp service, set `QXRAY_SIGNTOOL` to the full path to `signtool.exe`
or `QXRAY_TIMESTAMP_URL` to your provider's RFC 3161 URL.

### GitHub releases

The [installer workflow](../../.github/workflows/nsis.yml) builds unsigned
artifacts for manual runs. Only published releases and prereleases enter the
`windows-release` environment. To enable [Microsoft Artifact Signing](https://github.com/Azure/artifact-signing-action)
for that environment, restrict it to release tags and configure the following.

1. Create a **Public Trust** certificate profile. Grant the signing identity
   the **Artifact Signing Certificate Profile Signer** role on that profile.
2. [Configure Azure OIDC](https://learn.microsoft.com/azure/developer/github/connect-from-azure-openid-connect)
   for the GitHub environment `windows-release`. Set environment secrets
   `AZURE_CLIENT_ID`, `AZURE_TENANT_ID` and `AZURE_SUBSCRIPTION_ID`.
3. In GitHub Actions variables, set `QXRAY_SIGNING_ENDPOINT` to the account's regional endpoint,
   `QXRAY_SIGNING_ACCOUNT` to the account name and `QXRAY_SIGNING_PROFILE`
   to the certificate profile name. Keep private keys out of the repository.
4. Set repository variable `QXRAY_REQUIRE_SIGNATURE=true` to prevent unsigned
   releases even if the environment configuration is removed.

With all three `QXRAY_SIGNING_*` variables unset and no signature requirement,
releases continue to publish unsigned installers with a workflow warning.
A partial set of those variables, signing failure, an invalid signature or
a missing timestamp stops publication. The release job regenerates the
checksum after signing. To run the local tests without a certificate, use
`node --test packaging/windows/test-installer-signing.mjs`.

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
