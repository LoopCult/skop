#define AppVer GetEnv("SKOP_VERSION")
[Setup]
AppName=Skop
AppVersion={#AppVer}
AppPublisher=Loop Cult
AppPublisherURL=https://loopcult.com
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
Uninstallable=yes
OutputDir=..\out
OutputBaseFilename=Skop-{#AppVer}-Windows
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
Compression=lzma2
LicenseFile=..\LICENSE

[Files]
Source: "..\stage\Skop.vst3\*"; DestDir: "{commoncf64}\VST3\Skop.vst3"; Flags: recursesubdirs createallsubdirs ignoreversion
