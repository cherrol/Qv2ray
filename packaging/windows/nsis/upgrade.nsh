; Qv2ray upgrade support for the CPack-generated NSIS installer.
;
; An existing Qv2ray installation is detected before the directory page. Its
; directory becomes the default target, its configuration is copied to the
; current user's %LOCALAPPDATA%\Qv2ray directory, and the old installation tree
; is removed before the new payload is written.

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
  IfFileExists "$R1\qv2ray.exe" qv_dir_success
  IfFileExists "$R1\Uninstall.exe" qv_dir_success
  IfFileExists "$R1\unins000.exe" qv_dir_success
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
  StrCpy $R2 "$R2\qv2ray.exe"
  Call QvDirectoryFromExecutable
  StrCmp $R1 "" qv_probe_skip_${ID}
  Goto qv_probe_found
qv_probe_skip_${ID}:
!macroend

Function Qv2rayDetectExistingInstall
  StrCpy $QvOldInstallDir ""
  StrCpy $R1 ""

  ; The 32-bit registry view is the default for an NSIS installer and is where
  ; previous CPack builds registered Qv2ray. Check the per-user hive first, then
  ; the per-machine hive, and also inspect the native 64-bit view.
  SetRegView 32
  !insertmacro QV_PROBE_INSTALL_LOCATION HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" hkcu32_il
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "UninstallString" hkcu32_us
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "DisplayIcon" hkcu32_di
  !insertmacro QV_PROBE_INSTALL_LOCATION HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" hklm32_il
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "UninstallString" hklm32_us
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "DisplayIcon" hklm32_di

  SetRegView 64
  !insertmacro QV_PROBE_INSTALL_LOCATION HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" hkcu64_il
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "UninstallString" hkcu64_us
  !insertmacro QV_PROBE_EXECUTABLE HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "DisplayIcon" hkcu64_di
  !insertmacro QV_PROBE_INSTALL_LOCATION HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" hklm64_il
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "UninstallString" hklm64_us
  !insertmacro QV_PROBE_EXECUTABLE HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray" "DisplayIcon" hklm64_di
  SetRegView 32
  Return

qv_probe_found:
  SetRegView 32
  StrCpy $QvOldInstallDir $R1
  ; Keep an explicitly selected /D directory, but replace the default target
  ; with the detected installation so an upgrade never creates a second copy.
  StrCmp $INSTDIR "$PROGRAMFILES64\Qv2ray" 0 qv_probe_keep_target
  StrCpy $INSTDIR $QvOldInstallDir
qv_probe_keep_target:
  Return
FunctionEnd

Function Qv2rayPrepareInstall
  StrCmp $QvOldInstallDir "" qv_prepare_none
  DetailPrint "Existing Qv2ray installation found at: $QvOldInstallDir"

  ; Never discard an existing configuration. The installer runs elevated, but
  ; $LOCALAPPDATA still belongs to the user who launched the upgrade.
  StrCpy $R0 "$LOCALAPPDATA\Qv2ray"
  StrCmp $LOCALAPPDATA "" 0 +2
    StrCpy $R0 "$PROFILE\AppData\Local\Qv2ray"

  IfFileExists "$R0\Qv2ray.conf" qv_prepare_config_ready
  IfFileExists "$QvOldInstallDir\config\*.*" 0 qv_prepare_config_ready

  DetailPrint "Migrating Qv2ray configuration to: $R0"
  nsExec::ExecToStack 'xcopy /E /I /H /Y /Q "$QvOldInstallDir\config" "$R0"'
  Pop $R1
  Pop $R2
  StrCmp $R1 "0" qv_prepare_copy_ok
  DetailPrint "Configuration migration failed (xcopy exit code $R1)."
  Goto qv_prepare_migration_failed

qv_prepare_copy_ok:
  IfFileExists "$R0\Qv2ray.conf" qv_prepare_config_ready

qv_prepare_migration_failed:
  IfSilent qv_prepare_abort
  MessageBox MB_OK|MB_ICONSTOP "Qv2ray could not move your existing configuration to:$\n$R0$\n$\nThe old installation was not changed. Please check folder permissions and free disk space, then run Setup again."
  Goto qv_prepare_abort

qv_prepare_config_ready:
  ; Remove shortcuts from the previous installation. They are recreated below
  ; according to the choices made in this upgrade.
  Delete "$DESKTOP\Qv2ray.lnk"
  Delete "$SMPROGRAMS\Qv2ray\Qv2ray.lnk"
  Delete "$SMPROGRAMS\Qv2ray\Uninstall.lnk"
  RMDir "$SMPROGRAMS\Qv2ray"

  ; Clean every old file, including files that are no longer part of the new
  ; package. User configuration now lives outside this directory.
  DetailPrint "Removing previous Qv2ray installation files..."
  RMDir /r "$QvOldInstallDir"
  IfFileExists "$QvOldInstallDir\*.*" qv_prepare_cleanup_failed qv_prepare_clean

qv_prepare_cleanup_failed:
  IfSilent qv_prepare_abort
  MessageBox MB_OK|MB_ICONSTOP "Some files in the previous Qv2ray installation could not be removed:$\n$QvOldInstallDir$\n$\nClose Qv2ray and any running core, then run Setup again."
  Goto qv_prepare_abort

qv_prepare_clean:
  ; Remove stale uninstall data in all supported registry views. The new
  ; registration is written by the CPack install section immediately below.
  SetRegView 32
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray"
  DeleteRegKey HKLM "Software\Qv2ray Development Group\Qv2ray"
  DeleteRegKey HKCU "Software\Qv2ray Development Group\Qv2ray"
  SetRegView 64
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Qv2ray"
  DeleteRegKey HKLM "Software\Qv2ray Development Group\Qv2ray"
  DeleteRegKey HKCU "Software\Qv2ray Development Group\Qv2ray"
  SetRegView 32

  CreateDirectory "$INSTDIR"
  SetOutPath "$INSTDIR"
  DetailPrint "Previous version removed; installing the new files..."
  Return

qv_prepare_abort:
  SetErrorLevel 2
  Quit

qv_prepare_none:
  Return
FunctionEnd
