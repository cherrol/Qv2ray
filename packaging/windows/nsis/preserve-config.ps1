# Called before the previous uninstaller. Never merge into a live profile.
# The client handles Qv2ray file names and schema migration at startup.
param(
    [Parameter(Mandatory = $true)][string]$InstallDir,
    [string]$LocalData = [Environment]::GetFolderPath('LocalApplicationData')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Test-ConfigDirectory([string]$Path) {
    # Access errors must not be mistaken for a missing source.
    try { $attributes = [IO.File]::GetAttributes($Path) }
    catch [IO.FileNotFoundException] { return $false }
    catch [IO.DirectoryNotFoundException] { return $false }
    if (($attributes -band [IO.FileAttributes]::ReparsePoint) -or
        -not ($attributes -band [IO.FileAttributes]::Directory)) {
        throw "Expected an ordinary configuration directory at $Path"
    }
    return $true
}

function Test-MainConfig([string]$Path) {
    return [IO.File]::Exists((Join-Path $Path 'qxray.conf')) -or
           [IO.File]::Exists((Join-Path $Path 'Qv2ray.conf'))
}

function Publish-VerifiedTree([string]$Staging, [string]$Destination) {
    # Windows can briefly hold a handle on newly copied files. Retry the
    # same non-overwriting directory rename, never a per-file merge.
    for ($attempt = 0; ; $attempt++) {
        try {
            [IO.Directory]::Move($Staging, $Destination)
            return
        } catch [IO.IOException] {
            if ($attempt -ge 4 -or (Test-ConfigDirectory $Destination)) { throw }
            Start-Sleep -Milliseconds 100
        }
    }
}

function Copy-VerifiedTree([string]$Source, [string]$Destination) {
    if (Test-ConfigDirectory $Destination) { throw "Destination already exists at $Destination" }
    [void][IO.Directory]::CreateDirectory($Destination)
    # Include hidden files and empty directories. Do not follow links.
    foreach ($item in ([IO.DirectoryInfo]$Source).GetFileSystemInfos()) {
        $target = Join-Path $Destination $item.Name
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Cannot safely copy a link in $Source"
        }
        if ($item -is [IO.DirectoryInfo]) {
            Copy-VerifiedTree $item.FullName $target
        } else {
            [IO.File]::Copy($item.FullName, $target, $false)
            $original = Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256
            $copied = Get-FileHash -LiteralPath $target -Algorithm SHA256
            if (-not $original.Hash -or $original.Hash -ne $copied.Hash) {
                throw "Backup verification failed in $Source"
            }
        }
    }
}

if (-not [IO.Path]::IsPathRooted($LocalData) -or -not [IO.Path]::IsPathRooted($InstallDir)) {
    throw 'Missing installation or local application data path.'
}
$InstallDir = [IO.Path]::GetFullPath($InstallDir).TrimEnd('\')
$LocalData = [IO.Path]::GetFullPath($LocalData).TrimEnd('\')
if (-not (Test-ConfigDirectory $InstallDir) -or -not (Test-ConfigDirectory $LocalData)) {
    throw 'Installation or local application data directory is unavailable.'
}
$destination = Join-Path $LocalData 'qxray'
$legacy = Join-Path $LocalData 'Qv2ray'
$backups = Join-Path $LocalData 'qxray-upgrade-backups'
foreach ($path in @($destination, $legacy, $backups)) {
    if (($path + '\').StartsWith($InstallDir + '\', [StringComparison]::OrdinalIgnoreCase) -or
        ($InstallDir + '\').StartsWith($path + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw 'The upgrade requires a configuration backup outside the installation directory.'
    }
}

$source = Join-Path $InstallDir 'config'
$id = [Guid]::NewGuid().ToString('N')
if (Test-ConfigDirectory $source) {
    # Keep an independent copy even when a newer profile already exists.
    [void](Test-ConfigDirectory $backups)
    $backup = Join-Path $backups $id
    Copy-VerifiedTree $source "$backup.pending"
    Publish-VerifiedTree "$backup.pending" $backup
    Write-Output "Verified installation configuration backup at $backup"
    $source = $backup
}

$hasDestination = Test-ConfigDirectory $destination
if ($hasDestination -and (Test-MainConfig $destination)) { return }
if (-not (Test-MainConfig $source)) {
    if (-not (Test-ConfigDirectory $legacy) -or -not (Test-MainConfig $legacy)) { return }
    $source = $legacy
}
if ($hasDestination) {
    throw "Existing directory has no recognized main configuration. Review $destination before upgrading."
}

# Publish only a complete copy. A concurrent profile creation causes Move
# to fail without overwriting any files.
$staging = Join-Path $LocalData "qxray-migration-$id.pending"
Copy-VerifiedTree $source $staging
if (-not (Test-MainConfig $staging)) { throw 'The staged profile has no main configuration.' }
Publish-VerifiedTree $staging $destination
Write-Output "Migrated configuration to $destination"
