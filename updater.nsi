; Plume offline updater: updates an installed Plume to this version without GitHub.
; Keeps settings, shortcuts and the start-with-Windows choice. Build: makensis updater.nsi
Unicode true
!include "x64.nsh"
!include "LogicLib.nsh"

!define VERSION "1.7.7"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Plume"

Name "Plume ${VERSION} update"
Caption "Plume ${VERSION} update"
OutFile "build\PlumeUpdate-${VERSION}.exe"
Icon "res\plume.ico"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "Plume ${VERSION}"
ShowInstDetails show
AutoCloseWindow true
VIProductVersion "1.7.7.0"
VIAddVersionKey "ProductName" "Plume"
VIAddVersionKey "FileDescription" "Plume Update"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "MIT License"

Page instfiles

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Plume needs 64-bit Windows 10 or 11."
    Abort
  ${EndIf}
  SetRegView 64
  ReadRegStr $INSTDIR HKLM "${UNINSTKEY}" "InstallLocation"
  ${If} $INSTDIR == ""
  ${OrIfNot} ${FileExists} "$INSTDIR\Plume.exe"
    MessageBox MB_ICONEXCLAMATION "Plume isn't installed on this PC, so there's nothing to update.$\r$\n$\r$\nRun PlumeSetup-${VERSION}.exe to install it."
    Abort
  ${EndIf}
FunctionEnd

Section "Update"
  DetailPrint "Updating Plume in $INSTDIR"
  DetailPrint "Closing Plume..."
  nsExec::Exec 'taskkill /IM Plume.exe'
  Sleep 1500
  nsExec::Exec 'taskkill /F /IM Plume.exe'
  Sleep 300
  SetOutPath "$INSTDIR"
  ClearErrors
  File "build\Plume.exe"
  ${If} ${Errors}
    MessageBox MB_ICONSTOP "Couldn't replace Plume.exe (is it still running?). Close Plume from the tray and run this again."
    Abort
  ${EndIf}
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  DetailPrint "Done"
SectionEnd

Function .onInstSuccess
  ; start Plume again as the normal user; it opens "What's new" by itself
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\Plume.exe"'
  MessageBox MB_ICONINFORMATION "Plume is updated to ${VERSION}. Your settings are kept."
FunctionEnd
