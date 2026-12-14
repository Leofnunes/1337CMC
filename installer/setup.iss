; Inno Setup 6 Script - 1337 Cutter, Merger and Compressor
; Build with: ISCC.exe installer\setup.iss

#define AppName "1337 Cutter, Merger and Compressor"
#define AppVersion "1.0.0"
#define AppExe "1337-Cutter-Merger-Compressor.exe"
#define DistDir "..\..\dist\1337 Cutter, Merger and Compressor"

[Setup]
AppId={{D9C41337-8B4A-4D7E-A912-1337C0394E01}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=1337Games
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
AllowNoIcons=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\..\releases
OutputBaseFilename=1337_Cutter_Merger_Compressor_Setup_v{#AppVersion}
SetupIconFile=..\assets\app.ico
UninstallDisplayIcon={app}\{#AppExe}
Compression=lzma2/ultra64
SolidCompression=yes
LZMAUseSeparateProcess=yes
WizardStyle=modern dynamic
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ShowLanguageDialog=auto

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ptbr"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "pt"; MessagesFile: "compiler:Languages\Portuguese.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#DistDir}\{#AppExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DistDir}\ffmpeg.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DistDir}\ffprobe.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DistDir}\FFMPEG_LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DistDir}\LEIA-ME.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent
