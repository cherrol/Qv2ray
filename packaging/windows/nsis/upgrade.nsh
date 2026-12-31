; qxray upgrade support for the CPack-generated NSIS installer.
;
; Preserve old configuration before running the previous uninstaller. Keep
; unknown files in the original installation directory, including user data.
Var QvOldInstallDir

; Input:  $R2 = executable path, icon path, or command line
; Output: $R1 = validated installation directory, or "" when not an install
Function QvDirectoryFromExecutable
  StrCpy $R1 ""
  StrCpy $R3 $R2
  StrCmp $R3 "" qv_dir_fail

qv_dir_trim_lead:
  StrCpy $R4 $R3 1 0
  StrCmp $R4 " " 0 qv_dir_trimmed
  StrCpy $R3 $R3 "" 1
  Goto qv_dir_trim_lead

qv_dir_trimmed:
  StrCpy $R4 $R3 1 0
  StrCmp $R4 "$\"" 0 qv_dir_locate_slash
  StrCpy $R3 $R3 "" 1
  StrCpy $R5 0

qv_dir_quote_loop:
  StrCpy $R4 $R3 1 $R5
  StrCmp $R4 "" qv_dir_fail
  StrCmp $R4 "$\"" qv_dir_quote_found
  IntOp $R5 $R5 + 1
  Goto qv_dir_quote_loop

qv_dir_quote_found:
  StrCpy $R3 $R3 $R5

qv_dir_locate_slash:
  ; The directory is everything before the last backslash. Trailing command
  ; line arguments or an icon index therefore do not become part of the path.
  StrCpy $R6 ""
  StrCpy $R7 0

qv_dir_scan:
  StrCpy $R4 $R3 1 $R7
  StrCmp $R4 "" qv_dir_scan_done
  StrCmp $R4 "\" 0 +2
    StrCpy $R6 $R7
  IntOp $R7 $R7 + 1
  Goto qv_dir_scan

qv_dir_scan_done:
  StrCmp $R6 "" qv_dir_fail
  IntCmp $R6 0 qv_dir_fail qv_dir_have_index qv_dir_have_index

qv_dir_have_index:
  StrCpy $R1 $R3 $R6

qv_dir_trim_trail:
  StrCmp $R1 "" qv_dir_fail
  StrCpy $R4 $R1 1 -1
  StrCmp $R4 "\" 0 qv_dir_check_candidate
  StrCpy $R1 $R1 -1
  Goto qv_dir_trim_trail

qv_dir_check_candidate:
  ; Refuse bare drive roots and unrelated folders that happen to be listed
  ; under an uninstall key.
  StrLen $R5 $R1
  IntCmp $R5 2 qv_dir_fail qv_dir_check_files qv_dir_check_files

qv_dir_check_files:
  IfFileExists "$R1\qxray.exe" qv_dir_success
  IfFileExists "$R1\qv2ray.exe" qv_dir_success
  ; A generic uninstaller alone does not identify a qxray installation.
  Goto qv_dir_fail

qv_dir_success:
  Return

qv_dir_fail:
  StrCpy $R1 ""
  Return
FunctionEnd

!macro QV_PROBE_EXECUTABLE ROOT KEY VALUE ID
  ReadRegStr $R2 ${ROOT} "${KEY}" "${VALUE}"
  StrCmp $R2 "" qv_probe_skip_${ID}
  Call QvDirectoryFromExecutable
  StrCmp $R1 "" qv_probe_skip_${ID}
  Goto qv_probe_found
qv_probe_skip_${ID}:
!macroend

!macro QV_PROBE_INSTALL_LOCATION ROOT KEY ID
  ReadRegStr $R2 ${ROOT} "${KEY}" "InstallLocation"
  StrCmp $R2 "" qv_probe_skip_${ID}
  StrCpy $R2 "$R2\qxray.exe"
  Call QvDirectoryFromExecutable
  StrCmp $R1 "" qv_probe_skip_${ID}
  Goto qv_probe_found
qv_probe_skip_${ID}:
!macroend

Function qxrayDetectExistingInstall
  StrCpy $QvOldInstallDir ""
  StrCpy $R1 ""

  ; The 32-bit registry view is the default for an NSIS installer and is where
  ; previous CPack builds registered qxray. Check the per-user hive first, then
  ; the per-machine hive, and also inspect the native 64-bit view.
  SetRegView 32
  !insertmacro QV_PROBE_INSTALL_LOCATION HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" hkcu32_il
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "UninstallString" hkcu32_us
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "DisplayIcon" hkcu32_di
  !insertmacro QV_PROBE_INSTALL_LOCATION HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" hklm32_il
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "UninstallString" hklm32_us
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "DisplayIcon" hklm32_di
  ; Releases before the rebrand registered themselves as Qv2ray/qv2ray.
  !insertmacro QV_PROBE_INSTALL_LOCATION HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" hkcu32_legacy_il
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "UninstallString" hkcu32_legacy_us
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "DisplayIcon" hkcu32_legacy_di
  !insertmacro QV_PROBE_INSTALL_LOCATION HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" hklm32_legacy_il
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "UninstallString" hklm32_legacy_us
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "DisplayIcon" hklm32_legacy_di

  SetRegView 64
  !insertmacro QV_PROBE_INSTALL_LOCATION HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" hkcu64_il
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "UninstallString" hkcu64_us
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "DisplayIcon" hkcu64_di
  !insertmacro QV_PROBE_INSTALL_LOCATION HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" hklm64_il
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "UninstallString" hklm64_us
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray" "DisplayIcon" hklm64_di
  !insertmacro QV_PROBE_INSTALL_LOCATION HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" hkcu64_legacy_il
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "UninstallString" hkcu64_legacy_us
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "DisplayIcon" hkcu64_legacy_di
  !insertmacro QV_PROBE_INSTALL_LOCATION HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" hklm64_legacy_il
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "UninstallString" hklm64_legacy_us
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray" "DisplayIcon" hklm64_legacy_di
  SetRegView 32
  Return

qv_probe_found:
  SetRegView 32
  StrCpy $QvOldInstallDir $R1
  ; An upgrade always stays in the original installation directory, even when
  ; a different default or /D directory was supplied.
  StrCpy $INSTDIR $QvOldInstallDir
  Return
FunctionEnd

; MUI page callback: hide the directory page during an in-place upgrade. New
; installations keep the normal directory selection page.
Function qxraySkipDirectoryPageForUpgrade
  StrCmp $QvOldInstallDir "" qv_directory_page_ready
  StrCpy $INSTDIR $QvOldInstallDir
  Abort
qv_directory_page_ready:
FunctionEnd

Function qxrayPrepareInstall
  StrCmp $QvOldInstallDir "" qv_prepare_none
  StrCpy $INSTDIR $QvOldInstallDir
  DetailPrint "Existing installation found at: $QvOldInstallDir"

  ; A separate verified backup must be outside the previous installer's reach.
  ; The helper only publishes into a missing profile. Failure (including a
  ; missing PowerShell runtime) stops the upgrade before any uninstall.
  InitPluginsDir
  ClearErrors
  File "/oname=$PLUGINSDIR\preserve-config.ps1" "${QXRAY_CONFIG_SCRIPT}"
  IfErrors qv_prepare_config_failed
  nsExec::ExecToLog '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PLUGINSDIR\preserve-config.ps1" -InstallDir "$QvOldInstallDir"'
  Pop $R1
  StrCmp $R1 "0" qv_prepare_config_done
qv_prepare_config_failed:
  MessageBox MB_OK|MB_ICONSTOP "Could not safely preserve your configuration. The previous installation has not been uninstalled. Check the installer details and your local qxray profile before retrying." /SD IDOK
  SetErrorLevel 1
  Abort "Configuration backup or migration failed."

qv_prepare_config_done:
  ; The install section ran SetOutPath "$INSTDIR" before this call. Leave that
  ; directory before uninstalling so our process does not lock the old tree.
  SetOutPath "$TEMP"

  ; Uninstall the original package first and wait for it to finish. The
  ; uninstaller runs in place (_?=), so it cannot delete its own executable and
  ; may return a non-zero exit code even though it removed the package files.
  ; That result is informational only: installation always continues.
  IfFileExists "$QvOldInstallDir\Uninstall.exe" 0 qv_prepare_after_uninstall
  DetailPrint "Uninstalling the previous qxray package..."
  ExecWait '"$QvOldInstallDir\Uninstall.exe" /S _?=$QvOldInstallDir' $R1
  DetailPrint "Previous uninstaller finished (exit code $R1). Continuing installation in $QvOldInstallDir."

qv_prepare_after_uninstall:
  ; Remove the in-place uninstaller now that its process has exited, so the
  ; new package can write its own uninstaller at the same location.
  Delete "$QvOldInstallDir\Uninstall.exe"
  Delete "$QvOldInstallDir\unins000.exe"

  ; Remove shortcuts left by the previous installation. They are recreated
  ; below according to the choices made in this upgrade.
  Delete "$DESKTOP\qxray.lnk"
  Delete "$SMPROGRAMS\qxray\qxray.lnk"
  Delete "$SMPROGRAMS\qxray\Uninstall.lnk"
  RMDir "$SMPROGRAMS\qxray"
  Delete "$DESKTOP\Qv2ray.lnk"
  Delete "$SMPROGRAMS\Qv2ray\Qv2ray.lnk"
  Delete "$SMPROGRAMS\Qv2ray\Uninstall.lnk"
  RMDir "$SMPROGRAMS\Qv2ray"

  ; Remove stale uninstall data left in any supported registry view; the new
  ; registration is written by the CPack install section immediately below.
  SetRegView 32
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray"
  DeleteRegKey HKLM "Software\qxray Development Group\qxray"
  DeleteRegKey HKCU "Software\qxray Development Group\qxray"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray"
  SetRegView 64
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qxray"
  DeleteRegKey HKLM "Software\qxray Development Group\qxray"
  DeleteRegKey HKCU "Software\qxray Development Group\qxray"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\qv2ray"
  SetRegView 32

  ; Leave unknown files and the original config directory untouched.
  ; Never let an uninstaller/cleanup error flag leak into the CPack payload
  ; step or the installer's exit status.
  ClearErrors

  CreateDirectory "$INSTDIR"
  SetOutPath "$INSTDIR"
  DetailPrint "Installing the new qxray files into the original location: $INSTDIR"
  Return

qv_prepare_none:
  Return
FunctionEnd
