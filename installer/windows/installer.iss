; Windows installer (Inno Setup 6). CI passes AppName, AppVersion and Artefacts.
#ifndef AppName
  #define AppName "AnythingToDrum"
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef Artefacts
  #define Artefacts "..\..\build\AnythingToDrum_artefacts\Release"
#endif

[Setup]
; Windows recognises the installed plugin by this: keep it the same, also when the name changes.
AppId={{6E0C3B52-9C1D-4C0B-9B0E-3F5D7A1E84D2}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=FortyVolts
DefaultDirName={autopf}\{#AppName}
DisableDirPage=yes
DisableProgramGroupPage=yes
OutputDir=..\..\build\installer
OutputBaseFilename={#AppName}-{#AppVersion}-Windows-Setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
WizardStyle=modern
UninstallDisplayIcon={app}\{#AppName}.exe
CloseApplications=yes

[Components]
Name: "vst3"; Description: "VST3 plugin (FL Studio, Ableton Live, Cubase, Studio One, Reaper, ...)"; Types: full compact custom
Name: "app"; Description: "App (works without a DAW)"; Types: full custom

[Files]
Source: "{#Artefacts}\VST3\{#AppName}.vst3\*"; DestDir: "{commoncf64}\VST3\{#AppName}.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Artefacts}\Standalone\{#AppName}.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppName}.exe"; Components: app

[Run]
Filename: "{app}\{#AppName}.exe"; Description: "Open {#AppName} now"; Components: app; Flags: nowait postinstall skipifsilent unchecked
