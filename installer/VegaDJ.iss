; Vega Productions DJ - Windows installer (Inno Setup 6)
; Built by GitHub Actions: iscc /DAppVersion=0.1.0.<build> /DSrcDir=<dist folder> installer\VegaDJ.iss

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef SrcDir
  #define SrcDir "..\dist"
#endif
#ifndef Arch
  #define Arch "x64compatible"
#endif
#ifndef OutName
  #define OutName "VegaProductions-DJ-Setup"
#endif
#ifdef Edition
  #define Product "Vega DJ Controller"
  #define AppGuid "{{8A1F4C2E-6B3D-4E7A-9F15-2C6D8B0E4A71}"
  #define InstallDir "{autopf}\Vega Productions\DJ Controller"
#else
  #define Product "Vega Productions DJ"
  #define AppGuid "{{3E9B7C51-2A4D-4F86-9C1E-7D5A2B8F4C60}"
  #define InstallDir "{autopf}\Vega Productions\DJ"
#endif
#define ExeName Product + ".exe"

[Setup]
AppId={#AppGuid}
AppName={#Product}
AppVersion={#AppVersion}
AppVerName={#Product} {#AppVersion}
AppPublisher=Vega Productions
DefaultDirName={#InstallDir}
DefaultGroupName=Vega Productions
DisableProgramGroupPage=yes
LicenseFile={#SrcDir}\LICENSE
OutputDir=..\installer-out
OutputBaseFilename={#OutName}
SetupIconFile=..\Resources\VegaDJ.ico
UninstallDisplayIcon={app}\{#ExeName}
UninstallDisplayName={#Product}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed={#Arch}
ArchitecturesInstallIn64BitMode={#Arch}
CloseApplications=yes
PrivilegesRequiredOverridesAllowed=dialog

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#SrcDir}\{#ExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\VegaStemHelper.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDir}\VegaStemHelperAVX2.exe"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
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
