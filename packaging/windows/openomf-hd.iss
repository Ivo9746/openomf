; Inno Setup script for the Windows installer of the OpenOMF HD remaster (docs/hd-remaster/18-phase12-results.md).
; Built by build-release.ps1, which stages the files and passes:
;   /DStageDir=<folder with openomf.exe, resources, shaders, ...>  /DOutputDir=<folder>
;   /DAppVersion=<a.b.c>  /DAppVersionText=<version shown to players>  /DHdEdition=<HD build name>
;
; Installs per user by default (no administrator rights, %LOCALAPPDATA%\Programs); "all users" is offered too.
; Settings, saves and recordings live in %APPDATA%\OpenOMF, written by the game: the uninstaller leaves them.

#ifndef StageDir
  #error StageDir is not set (see build-release.ps1)
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppVersionText
  #define AppVersionText AppVersion
#endif
#ifndef HdEdition
  #define HdEdition "dev"
#endif

[Setup]
; Never change AppId: Windows uses it to find an earlier installation to update or remove.
AppId={{4C6A48F2-ACA3-4180-B504-A9D55A9ECB8D}
AppName=OpenOMF HD (unofficial)
AppVersion={#AppVersionText}
AppVerName=OpenOMF HD {#HdEdition}
VersionInfoVersion={#AppVersion}.0
VersionInfoProductName=OpenOMF HD (unofficial)
VersionInfoDescription=OpenOMF HD installer
AppPublisher=OpenOMF HD remaster (unofficial build of OpenOMF)
AppPublisherURL=https://github.com/omf2097/openomf
DefaultDirName={autopf}\OpenOMF HD
DefaultGroupName=OpenOMF HD
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=openomf-hd-{#HdEdition}-windows-x64-setup
SetupIconFile=..\..\resources\icons\openomf.ico
UninstallDisplayIcon={app}\openomf.exe
UninstallDisplayName=OpenOMF HD (unofficial)
LicenseFile={#StageDir}\LICENSE
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "dutch"; MessagesFile: "compiler:Languages\Dutch.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\OpenOMF HD"; Filename: "{app}\openomf.exe"; WorkingDir: "{app}"
Name: "{group}\Read me"; Filename: "{app}\README-HD.txt"
Name: "{group}\{cm:UninstallProgram,OpenOMF HD}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\OpenOMF HD"; Filename: "{app}\openomf.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\openomf.exe"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,OpenOMF HD}"; Flags: nowait postinstall skipifsilent
