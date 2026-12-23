; Inno Setup 6 script for ZuraPlayer.
;
; Build the Release configuration first:
;   powershell -NoProfile -ExecutionPolicy Bypass -File scripts/vs.ps1 -Build
;   cmake --build build --config Release
;
; Then compile this script with Inno Setup (ISCC.exe). Output goes to dist/.
;
; File associations are intentionally left to the in-app settings panel (or the
; --register switch), so the installer never hijacks the user's defaults.

#define MyAppName "ZuraPlayer"
#define MyAppVersion "0.5.0"
#define MyAppPublisher "ZuraPlayer"
#define MyAppExeName "ZuraPlayer.exe"

[Setup]
AppId={{6E1C4B1E-6E0B-4A1E-9C57-5B1B3F9E7A21}}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
OutputDir=..\dist
OutputBaseFilename=ZuraPlayer-Setup-{#MyAppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallDisplayIcon={app}\{#MyAppExeName}
PrivilegesRequired=lowest
SetupIconFile=..\assets\zuraplayer.ico

[Languages]
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务:"; Flags: unchecked

[Files]
Source: "..\build\bin\Release\ZuraPlayer.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\bin\Release\libmpv-2.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\build\bin\Release\vulkan-1.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion isreadme
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent
