# Stops only qxray/core processes whose executable lives under the installer
# target directory passed as the first argument (or qxray_INSTALL_DIR).
# Processes from other qxray installations are never touched, and processes
# whose path cannot be read are left running.
#
# This file is embedded into stop-processes.nsh (NSIS FileWrite lines with '$'
# escaped as '$$'). Regenerate that .nsh when this script changes.
$ErrorActionPreference = 'SilentlyContinue'
$target = if ($args.Count -gt 0) { [string]$args[0] } else { $env:qxray_INSTALL_DIR }
if ([string]::IsNullOrWhiteSpace($target)) { exit 0 }
try { $normalized = [IO.Path]::GetFullPath($target).TrimEnd('\') + '\' } catch { exit 0 }
# Refuse drive roots: stopping every same-named process on a whole volume would
# also affect other installations whose executable paths are unreadable.
if ($normalized.Length -le 3) { exit 0 }
foreach ($p in @(Get-Process -Name qxray,qv2ray,xray,v2ray,wv2ray -ErrorAction SilentlyContinue)) {
  $path = $null
  try { $path = $p.Path } catch { $path = $null }
  if ([string]::IsNullOrEmpty($path)) { continue }
  try { $full = [IO.Path]::GetFullPath($path) } catch { continue }
  if ($full.StartsWith($normalized, [StringComparison]::OrdinalIgnoreCase)) {
    try { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } catch { }
  }
}
exit 0
