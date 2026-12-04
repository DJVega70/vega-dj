; Vega Productions DJ - Windows installer (Inno Setup 6)
; Built by GitHub Actions: iscc /DAppVersion=0.1.0.<build> /DSrcDir=<dist folder> installer\VegaDJ.iss

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef SrcDir
  #define SrcDir "..\dist"
#endif
#define Product "Vega Productions DJ"
#define ExeName Product + ".exe"

[Setup]
AppId={{3E9B7C51-2A4D-4F86-9C1E-7D5A2B8F4C60}
AppName={#Product}
AppVersion={#AppVersion}
AppVerName={#Product} {#AppVersion}
AppPublisher=Vega Productions
DefaultDirName={autopf}\Vega Productions\DJ
DefaultGroupName=Vega Productions
DisableProgramGroupPage=yes
LicenseFile={#SrcDir}\LICENSE
OutputDir=..\installer-out
OutputBaseFilename=VegaProductions-DJ-Setup
SetupIconFile=..\Resources\VegaDJ.ico
UninstallDisplayIcon={app}\{#ExeName}
UninstallDisplayName={#Product}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=yes
PrivilegesRequiredOverridesAllowed=dialog

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#SrcDir}\{#ExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\VegaStemHelper.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\VegaStemHelperAVX2.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\VegaUsbExport.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\THIRD_PARTY.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#Product}"; Filename: "{app}\{#ExeName}"
Name: "{group}\Uninstall {#Product}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#Product}"; Filename: "{app}\{#ExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#ExeName}"; Description: "Start {#Product}"; Flags: nowait postinstall skipifsilent
