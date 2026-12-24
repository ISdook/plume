; Plume installer (NSIS 3, Modern UI 2)
Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"

!define APPNAME "Plume"
!define VERSION "2.2.0"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Plume"

Name "${APPNAME}"
OutFile "build\PlumeSetup-${VERSION}.exe"
InstallDir "$PROGRAMFILES64\Plume"
InstallDirRegKey HKLM "${UNINSTKEY}" "InstallLocation"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "Plume ${VERSION}"
VIProductVersion "2.0.0.0"
VIAddVersionKey "ProductName" "Plume"
VIAddVersionKey "FileDescription" "Plume Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "MIT License"

!define MUI_ICON "res\plume.ico"
!define MUI_UNICON "res\plume.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "res\wizard.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "res\wizard.bmp"
!define MUI_HEADERIMAGE
!define MUI_HEADERIMAGE_RIGHT
!define MUI_HEADERIMAGE_BITMAP "res\header.bmp"
!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_NODESC

!define MUI_WELCOMEPAGE_TITLE "Welcome to Plume"
!define MUI_WELCOMEPAGE_TEXT "Plume is a lightweight app for Logitech mice, keyboards and racing wheels: DPI, polling rate, buttons, macros, lighting, G-keys, wheel rotation and automatic game profiles. Each device keeps its own settings.$\r$\n$\r$\nIt talks to the devices directly, so G HUB isn't needed. Quit G HUB before you start Plume.$\r$\n$\r$\nClick Next to continue."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Open Plume now"
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchPlume

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Plume needs 64-bit Windows 10 or 11."
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

Function LaunchPlume
  ; start un-elevated (as the normal user), not as the installer's admin process
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\Plume.exe"'
FunctionEnd

Function CloseRunning
  nsExec::Exec 'taskkill /IM Plume.exe'
  Sleep 1500
  nsExec::Exec 'taskkill /F /IM Plume.exe'
  Sleep 300
FunctionEnd

Section "Plume (required)" SecMain
  SectionIn RO
  Call CloseRunning
  SetOutPath "$INSTDIR"
  File "build\Plume.exe"
  Delete "$INSTDIR\autostart.off"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayName" "Plume"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTKEY}" "Publisher" "Plume"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\Plume.exe"
  WriteRegStr HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "EstimatedSize" 1400
SectionEnd

Section "Start menu shortcut" SecStart
  CreateShortcut "$SMPROGRAMS\Plume.lnk" "$INSTDIR\Plume.exe" "" "$INSTDIR\Plume.exe" 0
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\Plume.lnk" "$INSTDIR\Plume.exe" "" "$INSTDIR\Plume.exe" 0
SectionEnd

Section "Start with Windows" SecAuto
SectionEnd

Function .onInstSuccess
  ; icons may have changed: have Explorer reload them (SHCNE_ASSOCCHANGED). Plume moves older shortcuts itself.
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  ; silent install = update started from inside Plume: start it again (as the normal user)
  IfSilent 0 +2
    Exec '"$WINDIR\explorer.exe" "$INSTDIR\Plume.exe"'
  ${IfNot} ${SectionIsSelected} ${SecAuto}
    FileOpen $0 "$INSTDIR\autostart.off" w
    FileClose $0
    DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "Plume"
  ${EndIf}
FunctionEnd

Section "Uninstall"
  SetRegView 64
  nsExec::Exec 'taskkill /IM Plume.exe'
  Sleep 1500
  nsExec::Exec 'taskkill /F /IM Plume.exe'
  nsExec::Exec 'schtasks /Delete /F /TN "Plume"'
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "Plume"
  Delete "$INSTDIR\Plume.exe"
  Delete "$INSTDIR\autostart.off"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Plume.lnk"
  Delete "$DESKTOP\Plume.lnk"
  DeleteRegKey HKLM "${UNINSTKEY}"
  IfSilent done
  MessageBox MB_YESNO|MB_ICONQUESTION "Also delete your Plume settings (profiles and macros)?" IDNO done
    RMDir /r "$APPDATA\Plume"
  done:
SectionEnd
