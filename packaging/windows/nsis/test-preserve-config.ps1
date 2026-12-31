# Standalone Windows PowerShell 5.1 tests. All profiles are synthetic.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$helper = Join-Path $PSScriptRoot 'preserve-config.ps1'
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\..')).Path
$root = Join-Path $repo ('.tmp\upgrade-test-' + [Guid]::NewGuid().ToString('N'))

function New-TestDirectory([string]$Path) {
    [void][IO.Directory]::CreateDirectory($Path)
}

function Assert-Content([string]$Path, [string]$Expected) {
    if ([IO.File]::ReadAllText($Path) -cne $Expected) { throw "Unexpected content in $Path" }
}

function Assert-UpgradeRejected([string]$Source, [string]$Target) {
    try { & $helper -InstallDir $Source -LocalData $Target }
    catch { return }
    throw "Unexpected upgrade success for $Source"
}

$old = Join-Path $root 'old install'
$data = Join-Path $root 'local data'
New-TestDirectory $old
New-TestDirectory $data
& $helper -InstallDir $old -LocalData $data
if (Test-Path -LiteralPath "$data\qxray") { throw 'Empty install created a profile.' }

# An existing legacy profile is migrated only when the destination is absent.
New-TestDirectory "$data\Qv2ray"
[IO.File]::WriteAllText("$data\Qv2ray\Qv2ray.conf", '{"legacy":true}')
& $helper -InstallDir $old -LocalData $data
Assert-Content "$data\qxray\Qv2ray.conf" '{"legacy":true}'
Assert-Content "$data\Qv2ray\Qv2ray.conf" '{"legacy":true}'

# An install-local profile is independently backed up even when the destination
# is in use. Include a hidden file and a path with wildcard-like characters.
New-TestDirectory "$old\config\profiles [1]"
[IO.File]::WriteAllText("$old\config\qxray.conf", '{"old":true}')
$nested = "$old\config\profiles [1]\entry.json"
[IO.File]::WriteAllText($nested, '{"node":1}')
[IO.File]::SetAttributes($nested, [IO.FileAttributes]::Hidden)
& $helper -InstallDir $old -LocalData $data
Assert-Content "$data\qxray\Qv2ray.conf" '{"legacy":true}'
if (Test-Path -LiteralPath "$data\qxray\qxray.conf") { throw 'Merged two profiles.' }
$backups = @(Get-ChildItem -Directory -LiteralPath "$data\qxray-upgrade-backups")
if ($backups.Count -ne 1) { throw 'Expected one backup.' }
$saved = $backups[0].FullName
Assert-Content "$saved\qxray.conf" '{"old":true}'
Assert-Content "$saved\profiles [1]\entry.json" '{"node":1}'

# Installation profile takes precedence over the older per-user fallback.
$clean = Join-Path $root 'clean'
New-TestDirectory "$clean\Qv2ray"
[IO.File]::WriteAllText("$clean\Qv2ray\Qv2ray.conf", '{"legacy":true}')
& $helper -InstallDir $old -LocalData $clean
Assert-Content "$clean\qxray\qxray.conf" '{"old":true}'
Assert-Content "$clean\qxray\profiles [1]\entry.json" '{"node":1}'
[IO.File]::WriteAllText("$clean\qxray\qxray.conf", '{"new":true}')
& $helper -InstallDir $old -LocalData $clean
Assert-Content "$clean\qxray\qxray.conf" '{"new":true}'
Assert-Content "$old\config\qxray.conf" '{"old":true}'

# A locked nested file must prevent publication even with a readable main file.
$blocked = Join-Path $root 'blocked'
New-TestDirectory $blocked
$lock = [IO.File]::Open($nested, 'Open', 'Read', 'None')
try { Assert-UpgradeRejected $old $blocked }
finally { $lock.Dispose() }
if (Test-Path -LiteralPath "$blocked\qxray") { throw 'Published an incomplete profile.' }
if (Get-ChildItem -LiteralPath "$blocked\qxray-upgrade-backups" -Directory | Where-Object { $_.Name -notlike '*.pending' }) {
    throw 'Marked an incomplete backup as verified.'
}
Assert-Content $nested '{"node":1}'

# An unrecognized destination or an overlapping backup root must stay intact.
New-TestDirectory "$blocked\qxray"
[IO.File]::WriteAllText("$blocked\qxray\notes", 'keep me')
Assert-UpgradeRejected $old $blocked
Assert-Content "$blocked\qxray\notes" 'keep me'
Assert-UpgradeRejected $old $old
Write-Output 'Windows upgrade preservation checks passed.'
