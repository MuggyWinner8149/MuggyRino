#ifndef AppVersion
  #error AppVersion must match the staged MuggyRino executable
#endif
#ifndef AppArch
  #error AppArch must be x64 or arm64
#endif

#if AppArch == "arm64"
  #define SupportedArchitectures "arm64"
  #define MinimumWindows "10.0.22000"
#elif AppArch == "x64"
  #define SupportedArchitectures "x64compatible"
  #define MinimumWindows "10.0.17763"
#else
  #error AppArch must be x64 or arm64
#endif

[Setup]
AppId=app.muggyrino.chat
AppName=MuggyRino
AppVersion={#AppVersion}
UninstallDisplayIcon={app}\MuggyRino.exe
DefaultDirName={localappdata}\Programs\MuggyRino
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed={#SupportedArchitectures}
ArchitecturesInstallIn64BitMode={#SupportedArchitectures}
MinVersion={#MinimumWindows}
CloseApplications=yes
CloseApplicationsFilter=MuggyRino.exe
RestartApplications=yes
SetupIconFile=..\resources\icon.ico
OutputDir=..\build
OutputBaseFilename=MuggyRino-windows-{#AppArch}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Files]
Source: "..\build\MuggyRino\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\MuggyRino"; Filename: "{app}\MuggyRino.exe"; WorkingDir: "{app}"; AppUserModelID: "app.muggyrino.chat"

[Run]
Filename: "{app}\MuggyRino.exe"; Description: "Open MuggyRino"; Flags: nowait postinstall skipifsilent
