; Installs SFxT Ember Netplay into its own folder (per user, no administrator), with a launcher that starts the game
; with it: nothing is put in the game's folder. Compiled from a folder scripts\package.ps1 staged (Inno Setup 6.7.3, the
; version SF4 Ember pins in its scripts\installer\innosetup-pin.json):
;   ISCC /DPackageDir=<staged package folder> /DAppVersion=<version> /O<output dir> sfxt-ember.iss
#ifndef PackageDir
  #error Define PackageDir and AppVersion
#endif
#define AppName "SFxT Ember Netplay"
#define LauncherExe "sfxt-ember-launcher.exe"
#define HelperExe "sf4-net.exe"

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
; The SFxT Ember mark (assets/brand): the setup exe's own icon; the launcher carries it as a resource, so the shortcuts
; and the uninstall entry show it too.
SetupIconFile={#PackageDir}\assets\brand\sfxt-ember.ico
UninstallDisplayIcon={app}\{#LauncherExe}
LicenseFile={#PackageDir}\LICENSE.txt
InfoBeforeFile={#PackageDir}\README.txt
OutputBaseFilename=sfxt-ember-{#AppVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
; sf4-net.exe, Ember's network helper, is 64-bit (the game and the sidecar are 32-bit).
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=yes

[Tasks]
Name: "desktopicon"; Description: "A desktop shortcut"; GroupDescription: "Shortcuts:"
; Ember's network helper (sf4-net.exe) carries rooms and matches over UDP, directly between players where the two
; networks allow it, else through Ember's relays. Without an inbound rule a direct path that needs the other player to
; reach this PC can fail and the match stays on a relay. The same rule SF4 Ember's installer offers (inbound, the helper
; only, private and public networks), unchecked; it asks for an administrator once (a UAC prompt for netsh).
Name: "firewall"; Description: "Allow Ember matches in Windows Firewall (asks for administrator rights)"; GroupDescription: "Network:"; Flags: unchecked

[Files]
; Everything scripts\package.ps1 staged: the launcher, Ember's xlive.dll, the sidecar and its DLLs, the Visual C++
; runtime (app-local), the network helper.
Source: "{#PackageDir}\*.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\*.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\README.txt"; DestDir: "{app}"; Flags: ignoreversion isreadme
Source: "{#PackageDir}\BETA_NOTES.txt"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#PackageDir}\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\THIRD_PARTY_NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\notices\*"; DestDir: "{app}\notices"; Flags: ignoreversion recursesubdirs
Source: "{#PackageDir}\BUILD_INFO.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\build-provenance.json"; DestDir: "{app}"; Flags: ignoreversion
; The Ember SFxT Patch: the launcher lines the game data up from patch\manifest.json beside it (EMBER_PATCH.md).
Source: "{#PackageDir}\patch\*"; DestDir: "{app}\patch"; Flags: ignoreversion recursesubdirs
; Ember's pictures, flags and controller glyphs.
Source: "{#PackageDir}\assets\*"; DestDir: "{app}\assets"; Flags: ignoreversion recursesubdirs

[InstallDelete]
; The launcher's copy of the sidecar (it injects that one), so an update never runs the old one; and the old bridge of
; the builds before this line, which nothing starts now.
Type: files; Name: "{app}\SfxtSidecar.run.dll"
Type: files; Name: "{app}\sfxt-bridge.exe"

[UninstallDelete]
Type: files; Name: "{app}\SfxtSidecar.run.dll"
; The overlay and reference.txt the launcher builds there (the game folder it remembers is in SFxTEmber\settings.json).
Type: filesandordirs; Name: "{app}\patch"
Type: files; Name: "{app}\firewall-rule.txt"

[Icons]
Name: "{userprograms}\{#AppName}"; Filename: "{app}\{#LauncherExe}"; WorkingDir: "{app}"
; The launcher's folder page, to change the game folder it starts (docs/design/EMBER_LAUNCHER.md).
Name: "{userprograms}\{#AppName} - choose the game folder"; Filename: "{app}\{#LauncherExe}"; Parameters: "--choose-game"; WorkingDir: "{app}"
Name: "{userdesktop}\{#AppName}"; Filename: "{app}\{#LauncherExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#LauncherExe}"; Description: "Start Street Fighter X Tekken with Ember"; Flags: nowait postinstall skipifsilent unchecked


[Code]
// The firewall task (see [Tasks]): one inbound allow rule for this install's helper, put in by an elevated netsh (the
// installer itself runs without administrator). Every delete names the rule and the program, so it only takes out this
// install's rule and never another install's of the same name: a repair replaces the rule for {app}, and a move to a
// new folder also removes the rule for the previous folder (WizardForm.PrevAppDir). A delete that matches nothing fails
// and is ignored. firewall-rule.txt in {app} is only a flag that the rule was added, so the uninstaller asks for
// administrator only when there is a rule to take out; it is not read. Builds before this line added a rule for
// sfxt-bridge.exe under another name: it is taken out with the new one.
// The rule allows whatever sf4-net.exe sits in {app}, a folder the user can write: the accepted trade-off for an
// install without administrator, as SF4 Ember's.
const
  RuleName = 'SFxT Ember Netplay matches';
  OldRuleName = 'SFxT Ember Netplay bridge';

function Netsh(const Command: String): Boolean;
var
  Code: Integer;
begin
  // One UAC prompt for every command: cmd runs them in order. False when the prompt was declined or netsh failed.
  Result := ShellExec('runas', ExpandConstant('{cmd}'), '/c ' + Command, '', SW_HIDE, ewWaitUntilTerminated, Code)
    and (Code = 0);
end;

// The netsh command that deletes the rule `Name` for the program at `Path` only.
function DeleteRule(const Name, Path: String): String;
begin
  Result := 'netsh advfirewall firewall delete rule name="' + Name + '" program="' + Path + '"';
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Helper, Prev: String;
begin
  if (CurStep <> ssPostInstall) or not WizardIsTaskSelected('firewall') then
    exit;
  Helper := ExpandConstant('{app}\{#HelperExe}');
  Prev := '';
  if (WizardForm.PrevAppDir <> '') and (CompareText(RemoveBackslashUnlessRoot(WizardForm.PrevAppDir),
                                                    RemoveBackslashUnlessRoot(ExpandConstant('{app}'))) <> 0) then
    Prev := DeleteRule(RuleName, AddBackslash(WizardForm.PrevAppDir) + '{#HelperExe}') + ' >nul & ';
  if Netsh(Prev + DeleteRule(OldRuleName, ExpandConstant('{app}\sfxt-bridge.exe')) + ' >nul & ' +
           DeleteRule(RuleName, Helper) + ' >nul & ' +
           'netsh advfirewall firewall add rule name="' + RuleName + '" dir=in action=allow ' +
           'profile=private,public program="' + Helper + '" enable=yes') then
    SaveStringToFile(ExpandConstant('{app}\firewall-rule.txt'), RuleName + #13#10 + Helper + #13#10, False)
  else if not WizardSilent then
    MsgBox('The firewall rule was not added. Netplay still works: Windows may ask about sf4-net.exe the first ' +
      'time you host or join, and a match can stay on a relay. README.txt, NETWORK, says more.', mbInformation, MB_OK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usUninstall) and FileExists(ExpandConstant('{app}\firewall-rule.txt')) then
    Netsh(DeleteRule(RuleName, ExpandConstant('{app}\{#HelperExe}')));
end;
