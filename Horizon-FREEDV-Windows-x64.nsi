Unicode true
RequestExecutionLevel user
SetCompressor /SOLID lzma
Name "Horizon FREEDV"
OutFile "Horizon-FREEDV-1.0-Windows-x64.exe"
InstallDir "$EXEDIR\Horizon FREEDV"

VIProductVersion "1.0.0.0"
VIAddVersionKey /LANG=1036 "ProductName" "Horizon FREEDV"
VIAddVersionKey /LANG=1036 "FileDescription" "Horizon FREEDV pour Windows x64"
VIAddVersionKey /LANG=1036 "FileVersion" "1.0"
VIAddVersionKey /LANG=1036 "LegalCopyright" "Horizon FREEDV, dérivé de FreeDV GUI"

!include "MUI2.nsh"
!define MUI_ICON "contrib\horizon-freedv.ico"
!define MUI_WELCOMEPAGE_TITLE "Horizon FREEDV pour Windows x64"
!define MUI_WELCOMEPAGE_TEXT "Ce programme extrait Horizon FREEDV, ses bibliothèques et son manuel dans le dossier de ton choix."
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\Horizon FREEDV.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Ouvrir Horizon FREEDV"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_LANGUAGE "French"

Section
    SetOutPath "$INSTDIR"
    File /r "Horizon-FREEDV-1.0-Grand-Bandeau-stage\*.*"
SectionEnd
