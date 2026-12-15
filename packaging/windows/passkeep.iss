; Inno Setup script for Passkeep (Windows x64).
; Normally run by build_windows.bat, which passes AppVersion, SourceDir and OutputDir.

#ifndef AppVersion
  #define AppVersion "1.6.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\dist\Passkeep"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\build-win"
#endif

[Setup]
AppId={{B4277514-A549-4875-B308-D03000DDB619}
AppName=Passkeep
AppVersion={#AppVersion}
AppVerName=Passkeep {#AppVersion}
AppPublisher=Passkeep Community
DefaultDirName={autopf}\Passkeep
DefaultGroupName=Passkeep
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\passkeep.exe
UninstallDisplayName=Passkeep
OutputDir={#OutputDir}
OutputBaseFilename=Passkeep-{#AppVersion}-setup
SetupIconFile=passkeep.ico
LicenseFile=..\..\LICENSE
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes

[Languages]
Name: "french"; MessagesFile: "compiler:Languages\French.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Passkeep"; Filename: "{app}\passkeep.exe"
Name: "{autodesktop}\Passkeep"; Filename: "{app}\passkeep.exe"; Tasks: desktopicon

[Run]
; Local network sync: incoming connections and discovery beacons, on private networks only.
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Passkeep sync"""; Flags: runhidden
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""Passkeep sync"" dir=in action=allow program=""{app}\passkeep.exe"" enable=yes profile=private"; Flags: runhidden
Filename: "{app}\passkeep.exe"; Description: "{cm:LaunchProgram,Passkeep}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Passkeep sync"""; Flags: runhidden; RunOnceId: "PasskeepFirewall"

; The vault (%APPDATA%\Passkeep\Passkeep) is never removed by the uninstaller.
