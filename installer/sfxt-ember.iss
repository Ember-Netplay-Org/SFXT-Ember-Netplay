; Installs SFxT Ember Netplay into its own folder (per user, no administrator), with a launcher that starts the game
; with it: nothing is put in the game's folder. Compiled by scripts\package.ps1 -Installer:
;   ISCC /DPackageDir=<staged package folder> /DAppVersion=<version> /O<output dir> sfxt-ember.iss
#ifndef PackageDir
  #error Define PackageDir and AppVersion (see scripts\package.ps1)
#endif
#define AppName "SFxT Ember Netplay"
#define LauncherExe "sfxt-ember-launcher.exe"

[Setup]
AppId={{788C216B-9C52-4334-98F9-5EA1A046B832}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=SFxT Ember Netplay contributors
DefaultDirName={localappdata}\Programs\{#AppName}
DisableDirPage=auto
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
UninstallDisplayName={#AppName}
; The SFxT Ember mark (assets/brand, package DECK): the setup exe's own icon; the launcher carries it as a resource,
; so the shortcuts and the uninstall entry show it too.
SetupIconFile={#PackageDir}\assets\brand\sfxt-ember.ico
UninstallDisplayIcon={app}\{#LauncherExe}
LicenseFile={#PackageDir}\LICENSE.txt
InfoBeforeFile={#PackageDir}\README.txt
OutputBaseFilename=sfxt-ember-{#AppVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
; sfxt-bridge.exe is 64-bit (the game and the sidecar are 32-bit).
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=yes

[Tasks]
Name: "desktopicon"; Description: "A desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
; Everything scripts\package.ps1 staged: the launcher, Ember's xlive.dll, the sidecar and its DLLs, the bridge,
; crashpad_handler.exe, SfxtPatch.exe.
Source: "{#PackageDir}\*.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\*.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\README.txt"; DestDir: "{app}"; Flags: ignoreversion isreadme
Source: "{#PackageDir}\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\THIRD_PARTY_NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion
; The Ember SFxT Patch: the launcher lines the game data up from patch\manifest.json beside it (EMBER_PATCH.md).
Source: "{#PackageDir}\patch\*"; DestDir: "{app}\patch"; Flags: ignoreversion recursesubdirs
Source: "{#PackageDir}\sfxt_patch.py"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\PATCH_README.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\assets\brand\*"; DestDir: "{app}\assets\brand"; Flags: ignoreversion

[InstallDelete]
; The launcher's copy of the sidecar (it injects that one), so an update never runs the old one.
Type: files; Name: "{app}\SfxtSidecar.run.dll"

[UninstallDelete]
Type: files; Name: "{app}\SfxtSidecar.run.dll"
; The overlay and reference.txt the launcher builds there.
Type: filesandordirs; Name: "{app}\patch"

[Icons]
Name: "{userprograms}\{#AppName}"; Filename: "{app}\{#LauncherExe}"; WorkingDir: "{app}"
Name: "{userdesktop}\{#AppName}"; Filename: "{app}\{#LauncherExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#LauncherExe}"; Description: "Start Street Fighter X Tekken with Ember"; Flags: nowait postinstall skipifsilent unchecked
