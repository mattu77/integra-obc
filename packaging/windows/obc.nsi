; Integra OBC installer: makensis -DVERSION=x.y.z -DPAYLOAD=<dir> packaging/windows/obc.nsi
; Silent (/S): the database is created only when OBC_DB_ADMIN_PASSWORD is in the environment.
Unicode true
!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "Sections.nsh"

Name "Integra OBC ${VERSION}"
OutFile "IntegraOBC-${VERSION}-setup.exe"
InstallDir "$PROGRAMFILES64\Integra OBC"
InstallDirRegKey HKLM "Software\Integra\OBC" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
ManifestDPIAware true

!define MUI_ICON "obc-editor.ico"
!define MUI_UNICON "obc-editor.ico"
!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\IntegraOBC"
!define MENU "$SMPROGRAMS\Integra OBC"

Var Dlg
Var Pw1
Var Pw2
Var Password
Var NeedInit
Var DemoBox
Var Demo

!insertmacro MUI_PAGE_LICENSE "..\..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
Page custom PasswordPage PasswordLeave
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\obc-db-tray.exe"
!define MUI_FINISHPAGE_RUN_PARAMETERS "--show"
!define MUI_FINISHPAGE_RUN_TEXT "Start OBC Database"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
    ${IfNot} ${RunningX64}
        MessageBox MB_OK|MB_ICONSTOP "Integra OBC needs 64-bit Windows 10 or 11."
        Abort
    ${EndIf}
    SetRegView 64
    SetShellVarContext all
FunctionEnd

Function CheckNeedInit
    ReadEnvStr $0 "ProgramData"
    StrCpy $NeedInit 1
    IfFileExists "$0\OBC\db\meta.sqlite" 0 +2
        StrCpy $NeedInit 0
FunctionEnd

Section "OBC Editor, Renderer, Database and Control" SecApp
    SectionIn RO
    ; running programs hold their files
    nsExec::Exec 'taskkill /f /im obc-db-tray.exe'
    Pop $0
    nsExec::Exec 'taskkill /f /im obc-editor.exe'
    Pop $0
    nsExec::Exec 'taskkill /f /im obc-control.exe'
    Pop $0
    nsExec::Exec 'sc stop obc-db'
    Pop $0
    Sleep 1500
    SetOutPath "$INSTDIR"
    File /r "${PAYLOAD}\*.*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateDirectory "${MENU}"
    CreateShortcut "${MENU}\OBC Editor.lnk" "$INSTDIR\bin\obc-editor.exe" "--engine spawn" "$INSTDIR\obc-editor.ico"
    CreateShortcut "${MENU}\OBC Control.lnk" "$INSTDIR\bin\obc-control.exe" "" "$INSTDIR\obc-control.ico"
    CreateShortcut "${MENU}\OBC Database.lnk" "$INSTDIR\bin\obc-db-tray.exe" "--show" "$INSTDIR\obc-db-tray.ico"
    CreateShortcut "${MENU}\OBC Renderer.lnk" "$INSTDIR\bin\obc-renderer.exe" "--mode onair" "$INSTDIR\obc-renderer.ico"
    CreateShortcut "${MENU}\Uninstall Integra OBC.lnk" "$INSTDIR\Uninstall.exe"
    WriteRegStr HKLM "Software\Integra\OBC" "InstallDir" "$INSTDIR"
    WriteRegStr HKLM "${UNINST}" "DisplayName" "Integra OBC"
    WriteRegStr HKLM "${UNINST}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "${UNINST}" "Publisher" "INTEGRA Mateusz Ryczko"
    WriteRegStr HKLM "${UNINST}" "DisplayIcon" "$INSTDIR\obc-editor.ico"
    WriteRegStr HKLM "${UNINST}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegDWORD HKLM "${UNINST}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINST}" "NoRepair" 1
SectionEnd

Section "OBC Database Windows service" SecService
    Call CheckNeedInit
    ${If} $NeedInit == 1
        ${If} $Password != ""
            System::Call 'kernel32::SetEnvironmentVariable(t "OBC_DB_ADMIN_PASSWORD", t "$Password")i'
        ${EndIf}
        ReadEnvStr $0 "OBC_DB_ADMIN_PASSWORD"
        ${If} $0 != ""
            ; The demo content: the check box of the password page; a silent install takes it
            ; from OBC_DB_DEMO=1 in its environment (obc-db reads that itself).
            ${If} $Demo == ${BST_CHECKED}
                nsExec::ExecToLog '"$INSTDIR\bin\obc-db.exe" init --demo'
            ${Else}
                nsExec::ExecToLog '"$INSTDIR\bin\obc-db.exe" init'
            ${EndIf}
            Pop $0
            System::Call 'kernel32::SetEnvironmentVariable(t "OBC_DB_ADMIN_PASSWORD", p 0)i'
            ${If} $0 != 0
                MessageBox MB_OK|MB_ICONEXCLAMATION "Creating the database failed ($0). Start OBC Database to try again."
            ${EndIf}
        ${EndIf}
        StrCpy $Password ""
    ${EndIf}
    nsExec::ExecToLog '"$INSTDIR\bin\obc-db.exe" service install --start'
    Pop $0
    ${If} $0 != 0
        MessageBox MB_OK|MB_ICONEXCLAMATION "Registering the OBC Database service failed ($0)."
    ${EndIf}
SectionEnd

Function PasswordPage
    !insertmacro SectionFlagIsSet ${SecService} ${SF_SELECTED} go skip
    skip:
        Abort
    go:
    Call CheckNeedInit
    ${If} $NeedInit == 0
        Abort
    ${EndIf}
    !insertmacro MUI_HEADER_TEXT "OBC Database" "Create the database"
    nsDialogs::Create 1018
    Pop $Dlg
    ${NSD_CreateLabel} 0 0 100% 24u "Password of the Admin user of the new database:"
    Pop $0
    ${NSD_CreatePassword} 0 26u 60% 12u ""
    Pop $Pw1
    ${NSD_CreateLabel} 0 44u 100% 12u "The same password again:"
    Pop $0
    ${NSD_CreatePassword} 0 58u 60% 12u ""
    Pop $Pw2
    ${NSD_CreateCheckbox} 0 80u 100% 12u "Add the demo content (a Demo folder with a sample scene)"
    Pop $DemoBox
    ${NSD_Check} $DemoBox
    nsDialogs::Show
FunctionEnd

Function PasswordLeave
    ${NSD_GetText} $Pw1 $Password
    ${NSD_GetText} $Pw2 $0
    ${NSD_GetState} $DemoBox $Demo
    ${If} $Password == ""
    ${OrIf} $Password != $0
        MessageBox MB_OK|MB_ICONEXCLAMATION "The passwords are empty or differ."
        Abort
    ${EndIf}
FunctionEnd

Section "Uninstall"
    nsExec::Exec 'taskkill /f /im obc-db-tray.exe'
    Pop $0
    nsExec::Exec 'taskkill /f /im obc-editor.exe'
    Pop $0
    nsExec::Exec 'taskkill /f /im obc-control.exe'
    Pop $0
    nsExec::ExecToLog '"$INSTDIR\bin\obc-db.exe" service uninstall'
    Pop $0
    Sleep 1500
    RMDir /r "$INSTDIR\bin"
    RMDir /r "$INSTDIR\lib"
    RMDir /r "$INSTDIR\share"
    Delete "$INSTDIR\*.ico"
    Delete "$INSTDIR\LICENSE.txt"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    RMDir /r "${MENU}"
    DeleteRegKey HKLM "${UNINST}"
    DeleteRegKey HKLM "Software\Integra\OBC"
SectionEnd

Function un.onInit
    SetRegView 64
    SetShellVarContext all
FunctionEnd
