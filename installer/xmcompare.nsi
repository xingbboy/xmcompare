; XmCompare NSIS 安装脚本
; 构建前先准备 deploy 目录：
;   windeployqt --release --no-translations build\release\xmcompare.exe
; 然后按实际路径调整 SourceDir / OUTDIR。
; 使用：makensis installer\xmcompare.nsi

!define APPNAME "XmCompare"
!define APPNAME_CN "XmCompare 文件比较工具"
!define COMPANY "XmCompare"
!define VERSION "1.0.0"
!define EXENAME "xmcompare.exe"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\XmCompare"

Name "${APPNAME_CN}"
OutFile "XmCompare-${VERSION}-setup.exe"
InstallDir "$PROGRAMFILES64\XmCompare"
InstallDirRegKey HKLM "Software\XmCompare" "InstallDir"
RequestExecutionLevel admin
Unicode true

; 默认发布目录：把 windeployqt 生成的 exe 与 Qt DLL 放在这里。
!ifndef SOURCEDIR
  !define SOURCEDIR "..\deploy"
!endif

Page directory
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

Section "主程序" SecMain
    SectionIn RO
    SetOutPath "$INSTDIR"
    File /r "${SOURCEDIR}\*.*"

    CreateShortCut "$SMPROGRAMS\XmCompare.lnk" "$INSTDIR\${EXENAME}"
    CreateShortCut "$DESKTOP\XmCompare.lnk" "$INSTDIR\${EXENAME}"

    WriteRegStr HKLM "Software\XmCompare" "InstallDir" "$INSTDIR"
    WriteRegStr HKLM "${UNINSTKEY}" "DisplayName" "${APPNAME_CN}"
    WriteRegStr HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "${UNINSTKEY}" "Publisher" "${COMPANY}"
    WriteRegStr HKLM "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\${EXENAME}"
    WriteRegStr HKLM "${UNINSTKEY}" "UninstallString" "$INSTDIR\uninstall.exe"
    WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1

    WriteUninstaller "$INSTDIR\uninstall.exe"

    ; 关联右键菜单：对两个选中项打开文件夹比较（可选，可在安装后手动移除）。
    WriteRegStr HKCR "Directory\shell\XmCompare" "" "用 XmCompare 比较"
    WriteRegStr HKCR "Directory\shell\XmCompare" "Icon" "$INSTDIR\${EXENAME},0"
    WriteRegStr HKCR "Directory\shell\XmCompare\command" "" '"$INSTDIR\${EXENAME}" --folder "%1"'
SectionEnd

Section "Uninstall"
    Delete "$SMPROGRAMS\XmCompare.lnk"
    Delete "$DESKTOP\XmCompare.lnk"
    Delete "$INSTDIR\uninstall.exe"
    RMDir /r "$INSTDIR"

    DeleteRegKey HKLM "${UNINSTKEY}"
    DeleteRegKey HKLM "Software\XmCompare"
    DeleteRegKey HKCR "Directory\shell\XmCompare"
SectionEnd
