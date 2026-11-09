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
; The bridge (sfxt-bridge.exe) carries the room over UDP. Without an inbound rule Windows blocks a LAN player who dials
; it directly, and the room starts on an internet relay until hole punching finds the LAN. The rule asks for an
; administrator once (a UAC prompt for netsh); declined, nothing else changes. See PLAYER_README, NETWORK.
Name: "firewall"; Description: "Let the netplay bridge through Windows Firewall on private networks (asks for administrator)"; GroupDescription: "Network:"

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
Type: files; Name: "{app}\firewall-rule.txt"

[Icons]
Name: "{userprograms}\{#AppName}"; Filename: "{app}\{#LauncherExe}"; WorkingDir: "{app}"
Name: "{userdesktop}\{#AppName}"; Filename: "{app}\{#LauncherExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#LauncherExe}"; Description: "Start Street Fighter X Tekken with Ember"; Flags: nowait postinstall skipifsilent unchecked


[Code]
// The firewall task (see [Tasks]): one inbound UDP allow rule for this install's bridge, Private profile, put in by an
// elevated netsh (the installer itself runs without administrator). Every delete names the rule and the program, so
// it only takes out this install's rule and never another install's of the same name: a repair replaces the rule for
// {app}, and a move to a new folder also removes the rule for the previous folder (WizardForm.PrevAppDir). A delete
// that matches nothing fails and is ignored. firewall-rule.txt in {app} is only a flag that the rule was added, so the
// uninstaller asks for administrator only when there is a rule to take out; it is not read.
// The rule allows whatever sfxt-bridge.exe sits in {app}, a folder the user can write, inbound UDP on Private networks
// only; that is the accepted trade-off for an install without administrator.
const
  RuleName = 'SFxT Ember Netplay bridge';

function Netsh(const Command: String): Boolean;
var
  Code: Integer;
begin
  // One UAC prompt for both commands: cmd runs them in order. False when the prompt was declined or netsh failed.
  Result := ShellExec('runas', ExpandConstant('{cmd}'), '/c ' + Command, '', SW_HIDE, ewWaitUntilTerminated, Code)
    and (Code = 0);
end;

// The netsh command that deletes the rule of RuleName for that bridge only.
function DeleteRule(const Bridge: String): String;
begin
  Result := 'netsh advfirewall firewall delete rule name="' + RuleName + '" program="' + Bridge + '"';
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Bridge, Prev: String;
begin
  if (CurStep <> ssPostInstall) or not WizardIsTaskSelected('firewall') then
    exit;
  Bridge := ExpandConstant('{app}\sfxt-bridge.exe');
  Prev := '';
  if (WizardForm.PrevAppDir <> '') and (CompareText(RemoveBackslashUnlessRoot(WizardForm.PrevAppDir),
                                                    RemoveBackslashUnlessRoot(ExpandConstant('{app}'))) <> 0) then
    Prev := DeleteRule(AddBackslash(WizardForm.PrevAppDir) + 'sfxt-bridge.exe') + ' >nul & ';
  if Netsh(Prev + DeleteRule(Bridge) + ' >nul & ' +
           'netsh advfirewall firewall add rule name="' + RuleName + '" dir=in action=allow protocol=UDP ' +
           'profile=private program="' + Bridge + '" enable=yes') then
    SaveStringToFile(ExpandConstant('{app}\firewall-rule.txt'), RuleName + #13#10 + Bridge + #13#10, False)
  else if not WizardSilent then
    MsgBox('The firewall rule was not added. Netplay still works: Windows may ask about sfxt-bridge.exe the first ' +
      'time you host or join, and LAN games can start on an internet relay. README.txt, NETWORK, says how to add ' +
      'the rule later.', mbInformation, MB_OK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usUninstall) and FileExists(ExpandConstant('{app}\firewall-rule.txt')) then
    Netsh(DeleteRule(ExpandConstant('{app}\sfxt-bridge.exe')));
end;