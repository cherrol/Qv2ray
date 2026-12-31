; Auto-generated from stop-processes.ps1 by generate-stop-processes-nsh.mjs.
; Do not edit by hand: change the .ps1 file and re-run the generator.
;
; QV_STOP_PROCESSES_IN_DIR stops only qxray/qv2ray/xray/v2ray/wv2ray processes whose
; ExecutablePath is inside DIR, so other installations are left untouched.
; ID must be unique for every insertion site within installer/uninstaller code.
!ifndef QV_STOP_PROCESSES_NSH
!define QV_STOP_PROCESSES_NSH

!macro QV_STOP_PROCESSES_IN_DIR DIR ID
  Push $0
  Push $1
  StrCpy $0 "${DIR}"
  StrCmp $0 "" qv_sp_done_${ID}
  FileOpen $1 "$TEMP\qxray-stop-processes.ps1" w
  FileWrite $1 "# Stops only qxray/core processes whose executable lives under the installer$\r$\n"
  FileWrite $1 "# target directory passed as the first argument (or qxray_INSTALL_DIR).$\r$\n"
  FileWrite $1 "# Processes from other qxray installations are never touched, and processes$\r$\n"
  FileWrite $1 "# whose path cannot be read are left running.$\r$\n"
  FileWrite $1 "#$\r$\n"
  FileWrite $1 "# This file is embedded into stop-processes.nsh (NSIS FileWrite lines with '$$'$\r$\n"
  FileWrite $1 "# escaped as '$$$$'). Regenerate that .nsh when this script changes.$\r$\n"
  FileWrite $1 "$$ErrorActionPreference = 'SilentlyContinue'$\r$\n"
  FileWrite $1 "$$target = if ($$args.Count -gt 0) { [string]$$args[0] } else { $$env:qxray_INSTALL_DIR }$\r$\n"
  FileWrite $1 "if ([string]::IsNullOrWhiteSpace($$target)) { exit 0 }$\r$\n"
  FileWrite $1 "try { $$normalized = [IO.Path]::GetFullPath($$target).TrimEnd('\') + '\' } catch { exit 0 }$\r$\n"
  FileWrite $1 "# Refuse drive roots: stopping every same-named process on a whole volume would$\r$\n"
  FileWrite $1 "# also affect other installations whose executable paths are unreadable.$\r$\n"
  FileWrite $1 "if ($$normalized.Length -le 3) { exit 0 }$\r$\n"
  FileWrite $1 "foreach ($$p in @(Get-Process -Name qxray,qv2ray,xray,v2ray,wv2ray -ErrorAction SilentlyContinue)) {$\r$\n"
  FileWrite $1 "  $$path = $$null$\r$\n"
  FileWrite $1 "  try { $$path = $$p.Path } catch { $$path = $$null }$\r$\n"
  FileWrite $1 "  if ([string]::IsNullOrEmpty($$path)) { continue }$\r$\n"
  FileWrite $1 "  try { $$full = [IO.Path]::GetFullPath($$path) } catch { continue }$\r$\n"
  FileWrite $1 "  if ($$full.StartsWith($$normalized, [StringComparison]::OrdinalIgnoreCase)) {$\r$\n"
  FileWrite $1 "    try { Stop-Process -Id $$p.Id -Force -ErrorAction SilentlyContinue } catch { }$\r$\n"
  FileWrite $1 "  }$\r$\n"
  FileWrite $1 "}$\r$\n"
  FileWrite $1 "exit 0$\r$\n"
  FileClose $1
  nsExec::ExecToLog 'powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$TEMP\qxray-stop-processes.ps1" "$0"'
  Pop $1
  Delete "$TEMP\qxray-stop-processes.ps1"
  Goto qv_sp_exit_${ID}
qv_sp_done_${ID}:
  Pop $1
qv_sp_exit_${ID}:
  Pop $0
!macroend

!endif
