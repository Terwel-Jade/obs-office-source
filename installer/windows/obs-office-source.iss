; Inno Setup script for the Windows installer (.exe).
; Built by .github/scripts/Package-Windows.ps1 after the CMake install step:
;   ISCC /DAppVersion=x.y.z /DSourceDir=<release\Config> /DOutputDir=<release> /DOutputName=<name>
; Installs into OBS's machine-wide plugin folder (OBS Studio 30+):
;   C:\ProgramData\obs-studio\plugins\obs-office-source

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\release\RelWithDebInfo"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\release"
#endif
#ifndef OutputName
  #define OutputName "obs-office-source-windows-x64-Installer"
#endif

[Setup]
AppId={{3C52725C-CEF2-41F8-9B64-D5BA12808E8A}
AppName=Office and PDF Document Source for OBS
AppVersion={#AppVersion}
AppVerName=Office and PDF Document Source for OBS {#AppVersion}
AppPublisher=INC Slides
DefaultDirName={commonappdata}\obs-studio\plugins\obs-office-source
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename={#OutputName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
LicenseFile=..\..\LICENSE
UninstallDisplayName=Office and PDF Document Source for OBS
; OBS keeps the plugin DLL loaded: ask the user to close OBS before copying.
CloseApplications=force
RestartApplications=no

[Files]
Source: "{#SourceDir}\obs-office-source\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{app}"
