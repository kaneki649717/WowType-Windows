Target amd64-unicode
Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!ifndef AppVersion
  !error "AppVersion is required"
!endif
!ifndef SourceDir
  !error "SourceDir is required"
!endif
!ifndef OutputDir
  !error "OutputDir is required"
!endif
Name "WowType ${AppVersion} (x64)"
OutFile "${OutputDir}/WowType-${AppVersion}-windows-x64-setup.exe"
InstallDir "$PROGRAMFILES64\WowType"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
SetCompressorDictSize 32
ShowInstDetails show
ShowUninstDetails show
ManifestDPIAware true
Icon "../res/wowtype.ico"
UninstallIcon "../res/wowtype.ico"
VIProductVersion "${AppVersion}.0"
VIAddVersionKey /LANG=2052 "ProductName" "WowType"
VIAddVersionKey /LANG=2052 "FileDescription" "WowType 原生 x64 输入法安装程序"
VIAddVersionKey /LANG=2052 "FileVersion" "${AppVersion}"
VIAddVersionKey /LANG=2052 "ProductVersion" "${AppVersion}"
VIAddVersionKey /LANG=2052 "LegalCopyright" "WowType contributors"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\wowtype-settings.exe"
!define MUI_FINISHPAGE_RUN_TEXT "打开 WowType 设置"
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "SimpChinese"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "此安装程序需要 Windows 10/11 x64。"
    Abort
  ${EndIf}
  ${IfNot} ${AtLeastWin10}
    MessageBox MB_ICONSTOP "此安装程序需要 Windows 10/11。"
    Abort
  ${EndIf}
  SetRegView 64
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/VERYSILENT" $1
  ${IfNot} ${Errors}
    SetSilent silent
  ${EndIf}
  ClearErrors
  ${GetOptions} $0 "/SILENT" $1
  ${IfNot} ${Errors}
    SetSilent silent
  ${EndIf}
  ClearErrors
FunctionEnd

Section "WowType" Main
  InitPluginsDir
  SetOutPath "$PLUGINSDIR\payload"
  File /r "${SourceDir}/*"
  nsExec::ExecToLog '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "$PLUGINSDIR\payload\install_and_verify.ps1" -Target "$INSTDIR" -NoLaunch'
  Pop $0
  ${If} $0 != 0
    DetailPrint "安装或验证失败：$0。旧文件回退信息见上面的诊断。"
    SetErrorLevel 1
    Abort
  ${EndIf}
  ClearErrors
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "DisplayName" "WowType"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "DisplayVersion" "${AppVersion}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "Publisher" "WowType"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "DisplayIcon" "$INSTDIR\wowtype-settings.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "UninstallString" '$\"$INSTDIR\uninstall.exe$\"'
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "QuietUninstallString" '$\"$INSTDIR\uninstall.exe$\" /S'
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "NoModify" 1
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType" "NoRepair" 1
  ${If} ${Errors}
    DetailPrint "核心已安装，但创建卸载器/卸载项失败；可运行安装目录中的 uninstall.ps1。"
    SetErrorLevel 1
    Abort
  ${EndIf}
SectionEnd

Function un.onInit
  SetRegView 64
FunctionEnd

Section "Uninstall"
  nsExec::ExecToLog '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "$INSTDIR\uninstall.ps1" -Target "$INSTDIR"'
  Pop $0
  ${If} $0 == 3010
    SetRebootFlag true
    SetErrorLevel 3010
  ${ElseIf} $0 != 0
    DetailPrint "注销或卸载失败：$0。安装文件和卸载项保留，请查看诊断。"
    SetErrorLevel 1
    Abort
  ${EndIf}
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\WowType"
  Delete /REBOOTOK "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
