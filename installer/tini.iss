; The Windows installer of tını (Inno Setup 6.7 or newer). Build it with installer/make_release.ps1.
;
; It installs the app and the VST3 and is also what the "Update" button runs:
;   /SILENT /UPDATEEVENT=<name> [/WAITPID=<pid> /RELAUNCH=1]
; UPDATEEVENT is set as soon as Windows gave its permission (the app closes then, and stays open if the user said no),
; WAITPID is the app to wait for, RELAUNCH opens the app again at the end.
;
; A plug-in that a DAW has loaded cannot be overwritten, but it can be renamed: the new file goes in its place and the
; DAW uses it from its next start. Nothing is ever closed by force.

#ifndef AppVersion
  #error Run installer/make_release.ps1, it passes AppVersion and BuildDir
#endif

[Setup]
AppId={{7C0B6E0E-6F0B-4B7E-9B59-2B6D5C1F7A11}
AppName=tını
AppVersion={#AppVersion}
AppVerName=tını {#AppVersion}
AppPublisher=Sezer Gümüş
AppPublisherURL=https://github.com/Sezergumus/tini
AppSupportURL=https://github.com/Sezergumus/tini/issues
VersionInfoVersion={#AppVersion}
VersionInfoProductName=Tini
VersionInfoDescription=Tini Setup
DefaultDirName={autopf}\Tini
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableReadyPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
CloseApplications=no
RestartApplications=no
ShowLanguageDialog=no
Compression=lzma2/max
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=Tini-{#AppVersion}-Setup
SetupIconFile=..\Assets\Windows\tini.ico
UninstallDisplayIcon={app}\Tini.ico
UninstallDisplayName=tını
WizardStyle=modern dark windows11 hidebevels
WizardBackColor=#0b0b0d
WizardBackImageFile=..\Assets\Windows\installer-back.png
WizardBackImageOpacity=255

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "tr"; MessagesFile: "compiler:Languages\Turkish.isl"

[Messages]
en.ButtonNext=Install
tr.ButtonNext=Kur
en.SetupWindowTitle=%1
tr.SetupWindowTitle=%1

[CustomMessages]
en.Tagline=Your guitar. Any amp.
en.CompApp=App
en.CompAppHint=Play without a DAW
en.CompDesktop=Desktop shortcut
en.CompVst=VST3 plug-in
en.CompVstHint=Use it in your DAW
en.Installing=Installing...
en.Done=Ready to play
en.DoneHint=Presets and your library stay when you update or uninstall.
en.Open=Open tını
en.TypeCustom=Custom
tr.Tagline=Senin gitarın, istediğin amfi.
tr.CompApp=Uygulama
tr.CompAppHint=DAW olmadan çal
tr.CompDesktop=Masaüstü kısayolu
tr.CompVst=VST3 eklentisi
tr.CompVstHint=DAW içinde kullan
tr.Installing=Kuruluyor...
tr.Done=Çalmaya hazır
tr.DoneHint=Güncelleme ve kaldırma sırasında preset'lerin ve kütüphanen silinmez.
tr.Open=tını'yı aç
tr.TypeCustom=Özel

[Types]
Name: "custom"; Description: "{cm:TypeCustom}"; Flags: iscustom

[Components]
Name: "app"; Description: "{cm:CompApp}"; Types: custom
Name: "app\desktop"; Description: "{cm:CompDesktop}"; Types: custom; Flags: dontinheritcheck
Name: "vst3"; Description: "{cm:CompVst}"; Types: custom

[InstallDelete]
Type: files; Name: "{app}\Tini.exe.old*"
Type: files; Name: "{autocf}\VST3\Tini.vst3\Contents\x86_64-win\Tini.vst3.old*"

[Files]
Source: "..\Assets\Windows\tini.ico"; DestDir: "{app}"; DestName: "Tini.ico"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#BuildDir}\Standalone\Tini.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion; BeforeInstall: MoveAside
Source: "{#BuildDir}\VST3\Tini.vst3\Contents\x86_64-win\Tini.vst3"; DestDir: "{autocf}\VST3\Tini.vst3\Contents\x86_64-win"; Components: vst3; Flags: ignoreversion; BeforeInstall: MoveAside
Source: "{#BuildDir}\VST3\Tini.vst3\*"; Excludes: "\Contents\x86_64-win\*"; DestDir: "{autocf}\VST3\Tini.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\tını"; Filename: "{app}\Tini.exe"; Components: app
Name: "{autodesktop}\tını"; Filename: "{app}\Tini.exe"; Components: app\desktop

[Run]
Filename: "{app}\Tini.exe"; Description: "{cm:Open}"; Components: app; Flags: nowait postinstall skipifsilent
Filename: "{app}\Tini.exe"; Components: app; Flags: nowait runasoriginaluser; Check: WantsRelaunch

[UninstallDelete]
Type: files; Name: "{app}\Tini.exe.old*"
Type: files; Name: "{autocf}\VST3\Tini.vst3\Contents\x86_64-win\Tini.vst3.old*"
Type: dirifempty; Name: "{autocf}\VST3\Tini.vst3\Contents\x86_64-win"
Type: dirifempty; Name: "{autocf}\VST3\Tini.vst3\Contents"
Type: dirifempty; Name: "{autocf}\VST3\Tini.vst3"

[Code]
function OpenEvent(Access: DWORD; Inherit: BOOL; Name: String): THandle; external 'OpenEventW@kernel32.dll stdcall';
function SetEvent(Event: THandle): BOOL; external 'SetEvent@kernel32.dll stdcall';
function OpenProcess(Access: DWORD; Inherit: BOOL; Pid: DWORD): THandle; external 'OpenProcess@kernel32.dll stdcall';
function WaitForSingleObject(Handle: THandle; Ms: DWORD): DWORD; external 'WaitForSingleObject@kernel32.dll stdcall';
function CloseHandle(Handle: THandle): BOOL; external 'CloseHandle@kernel32.dll stdcall';

function WantsRelaunch: Boolean;
begin
  Result := ExpandConstant('{param:RELAUNCH|0}') = '1';
end;

{ An update: Windows gave its permission, so the app that started it may close now. }
function InitializeSetup: Boolean;
var
  Name: String;
  Event: THandle;
begin
  Result := True;
  Name := ExpandConstant('{param:UPDATEEVENT|}');
  if Name = '' then
    exit;
  Event := OpenEvent($0002, False, Name);
  if Event <> 0 then
  begin
    SetEvent(Event);
    CloseHandle(Event);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Pid: Integer;
  App: THandle;
begin
  Result := '';
  Pid := StrToIntDef(ExpandConstant('{param:WAITPID|0}'), 0);
  if Pid = 0 then
    exit;
  App := OpenProcess($00100000, False, Pid);
  if App <> 0 then
  begin
    WaitForSingleObject(App, 20000);
    CloseHandle(App);
  end;
end;

function IsInUse(Path: String): Boolean;
var
  Stream: TFileStream;
begin
  Result := False;
  try
    Stream := TFileStream.Create(Path, fmOpenReadWrite or fmShareExclusive);
    Stream.Free;
  except
    Result := True;
  end;
end;

{ The look: one picture behind everything, three check boxes of our own in place of the component list. }
var
  AppBox, DesktopBox, VstBox: TNewCheckBox;

function AddLabel(Parent: TWinControl; Text: String; X, Y, Size: Integer; Bold: Boolean; Colour: TColor): TNewStaticText;
begin
  Result := TNewStaticText.Create(WizardForm);
  Result.Parent := Parent;
  Result.Left := ScaleX(X);
  Result.Top := ScaleY(Y);
  Result.Font.Size := Size;
  Result.Font.Color := Colour;
  if Bold then
    Result.Font.Style := [fsBold];
  Result.Caption := Text;
end;

procedure BoxClicked(Sender: TObject);
begin
  DesktopBox.Enabled := AppBox.Checked;
  WizardForm.NextButton.Enabled := AppBox.Checked or VstBox.Checked;
end;

function AddBox(Text: String; X, Y, Size: Integer; Component: String): TNewCheckBox;
begin
  Result := TNewCheckBox.Create(WizardForm);
  Result.Parent := WizardForm.SelectComponentsPage;
  Result.SetBounds(ScaleX(X), ScaleY(Y), ScaleX(300), ScaleY(24));
  Result.Font.Size := Size;
  Result.Caption := Text;
  Result.Checked := WizardIsComponentSelected(Component);
  Result.OnClick := @BoxClicked;
end;

{ Inno moves things again after InitializeWizard, so this runs for every page. }
procedure PlaceEverything;
var
  W, H: Integer;
begin
  W := WizardForm.ClientWidth;
  H := WizardForm.ClientHeight;
  WizardForm.OuterNotebook.SetBounds(0, ScaleY(118), W, H - ScaleY(118 + 64));
  WizardForm.InnerNotebook.SetBounds(0, 0, W, H - ScaleY(118 + 64));

  WizardForm.CancelButton.SetBounds(W - ScaleX(38 + 104), H - ScaleY(50), ScaleX(104), ScaleY(30));
  WizardForm.NextButton.SetBounds(W - ScaleX(38 + 104 + 10 + 120), H - ScaleY(50), ScaleX(120), ScaleY(30));
  WizardForm.ProgressGauge.SetBounds(ScaleX(38), ScaleY(96), W - ScaleX(76), ScaleY(8));
  WizardForm.RunList.SetBounds(ScaleX(36), ScaleY(116), W - ScaleX(76), ScaleY(40));
end;

procedure InitializeWizard;
var
  W, H: Integer;
  Grey: TColor;
  Page: TWinControl;
begin
  Grey := $B2AEAE;
  W := ScaleX(560);
  H := ScaleY(420);
  WizardForm.ClientWidth := W;
  WizardForm.ClientHeight := H;
  WizardForm.Position := poScreenCenter;

  WizardForm.MainPanel.Visible := False;
  WizardForm.Bevel.Visible := False;
  WizardForm.Bevel1.Visible := False;
  WizardForm.BackButton.Visible := False;

  { choose }
  Page := WizardForm.SelectComponentsPage;
  WizardForm.SelectComponentsLabel.Visible := False;
  WizardForm.ComponentsList.Visible := False;
  WizardForm.TypesCombo.Visible := False;
  WizardForm.ComponentsDiskSpaceLabel.Visible := False;
  AddLabel(Page, ExpandConstant('{cm:Tagline}'), 38, 2, 12, False, clWhite);
  AppBox := AddBox(ExpandConstant('{cm:CompApp}'), 38, 54, 11, 'app');
  AddLabel(Page, ExpandConstant('{cm:CompAppHint}'), 58, 78, 9, False, Grey);
  DesktopBox := AddBox(ExpandConstant('{cm:CompDesktop}'), 58, 100, 9, 'app\desktop');
  VstBox := AddBox(ExpandConstant('{cm:CompVst}'), 38, 146, 11, 'vst3');
  AddLabel(Page, ExpandConstant('{cm:CompVstHint}'), 58, 170, 9, False, Grey);

  { installing }
  WizardForm.FilenameLabel.Visible := False;
  WizardForm.StatusLabel.Visible := False;
  AddLabel(WizardForm.InstallingPage, ExpandConstant('{cm:Installing}'), 38, 60, 11, True, clWhite);

  { done }
  WizardForm.WizardBitmapImage2.Visible := False;
  WizardForm.FinishedHeadingLabel.Visible := False;
  WizardForm.FinishedLabel.Visible := False;
  AddLabel(WizardForm.FinishedPage, ExpandConstant('{cm:Done}'), 38, 40, 16, True, clWhite);
  AddLabel(WizardForm.FinishedPage, ExpandConstant('{cm:DoneHint}'), 38, 78, 9, False, Grey);
end;

procedure CurPageChanged(Page: Integer);
begin
  PlaceEverything;
  if Page = wpFinished then
    WizardForm.NextButton.Left := WizardForm.ClientWidth - WizardForm.NextButton.Width - ScaleX(38)
  else if Page = wpSelectComponents then
  begin
    BoxClicked(nil);
    WizardForm.ActiveControl := WizardForm.NextButton;
  end;
end;

function Mark(Wanted: Boolean; Component: String): String;
begin
  if Wanted then
    Result := Component
  else
    Result := '!' + Component;
end;

function NextButtonClick(Page: Integer): Boolean;
begin
  Result := True;
  { (in a silent update the boxes show what was installed before, or what the command line asked for) }
  if (Page = wpSelectComponents) and not WizardSilent then
    WizardSelectComponents(Mark(AppBox.Checked, 'app') + ',' + Mark(AppBox.Checked and DesktopBox.Checked, 'app\desktop') + ',' + Mark(VstBox.Checked, 'vst3'));
end;

{ Before a file is replaced: if a program uses it, it gets another name and is deleted by the next setup. }
procedure MoveAside;
var
  Path: String;
  I: Integer;
begin
  Path := ExpandConstant(CurrentFileName);
  if not FileExists(Path) or not IsInUse(Path) then
    exit;
  for I := 1 to 99 do
    if not FileExists(Path + '.old' + IntToStr(I)) then
    begin
      Log('In use, moved aside: ' + Path);
      RenameFile(Path, Path + '.old' + IntToStr(I));
      exit;
    end;
end;
