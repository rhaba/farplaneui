; FarplaneUI installer (Inno Setup 6). Build it with tools\release.ps1, which stages the files and passes:
;   /DAppVersion=1.0  /DStageDir=<staged files>  /DOutputDir=<where the .exe goes>
;   /DVcRedist=<vc_redist.x86.exe>  /DVcMinMinor=<least VC runtime minor version the DLL needs, e.g. 44>
;   /DSigned /Sartifactsigning=<signtool command>   (a signed release: this setup and its uninstaller get signed;
;                                                     the staged FarplaneUI.dll is already signed by then)
;
; Installs into the player's PhoenixXI folder (found from the PhoenixXI launcher's settings, then PhoenixXI on
; each drive; Browse when neither works). Besides copying files it changes one settings file, as little as it can:
;   config\pivot\pivot.ini   adds EmberGlass at the end of [overlays] (creates the file when there is none)
; It never adds a load line: players turn FarplaneUI on in the PhoenixXI launcher. When the launcher loads it,
; Setup drops a /load farplaneui left outside the launcher's block by Setup 3.2 and earlier (a double load).
; Uninstall removes the files it installed, the EmberGlass line and any such old load line; the launcher's own
; block is never touched. config\farplaneui (settings) is never touched.

#ifndef AppVersion
  #error Build with tools\release.ps1 (AppVersion is not set)
#endif

[Setup]
AppId={{6C1F0E52-2B7A-4F3E-9C55-6E2B9A1D7F40}
AppName=FarplaneUI
AppVersion={#AppVersion}
AppVerName=FarplaneUI {#AppVersion}
AppPublisher=Farplane linkshell
AppPublisherURL=https://farplane.org
AppSupportURL=https://farplane.org/portal/#farplaneui
VersionInfoVersion={#AppVersion}
VersionInfoDescription=FarplaneUI Setup
DefaultDirName={code:DefaultPhoenixDir}
AppendDefaultDirName=no
DirExistsWarning=no
UsePreviousAppDir=yes
DisableDirPage=no
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
CloseApplications=no
RestartApplications=no
OutputDir={#OutputDir}
OutputBaseFilename=FarplaneUI-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=FarplaneUI
UninstallFilesDir={app}\docs\FarplaneUI\uninstall
#ifdef Signed
SignTool=artifactsigning
SignedUninstaller=yes
SignToolRetryCount=3
#endif

[Messages]
WelcomeLabel2=This installs FarplaneUI [name/ver] into your PhoenixXI game folder.%n%nThe game can stay open. If FarplaneUI is loaded, Setup asks you to unload it first. Your FarplaneUI settings are kept.
SelectDirDesc=Where is PhoenixXI installed?
SelectDirLabel3=Setup found your PhoenixXI folder. FarplaneUI goes into its plugins, resources and polplugins folders.
SelectDirBrowseLabel=If this isn't the right folder, click Browse and choose the folder that contains Ashita.dll.
FinishedHeadingLabel=FarplaneUI is installed
FinishedLabelNoIcons=Start the game from the PhoenixXI launcher. In game, /fpui opens the settings and /fpui status shows the version.
FinishedLabel=Start the game from the PhoenixXI launcher. In game, /fpui opens the settings and /fpui status shows the version.

[Files]
Source: "{#StageDir}\plugins\FarplaneUI.dll"; DestDir: "{app}\plugins"; Flags: ignoreversion
Source: "{#StageDir}\resources\farplaneui\*"; DestDir: "{app}\resources\farplaneui"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\polplugins\DATs\EmberGlass\*"; DestDir: "{app}\polplugins\DATs\EmberGlass"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\docs\FarplaneUI\*"; DestDir: "{app}\docs\FarplaneUI"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#VcRedist}"; DestDir: "{tmp}"; DestName: "vc_redist.x86.exe"; Flags: deleteafterinstall; Check: VCRedistNeeded

[Run]
; The runtime installer needs administrator rights; runas lets Windows ask for them (Setup itself doesn't need them).
Filename: "{tmp}\vc_redist.x86.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Visual C++ runtime (x86)..."; Flags: shellexec waituntilterminated; Verb: "runas"; Check: VCRedistNeeded

[Code]
type
  TAnsiLines = array of AnsiString;

var
  FoundDir: String; // the PhoenixXI folder Setup found by itself ('' = none)
  Searched: Boolean;
  PivotAdded: Boolean; // this install added EmberGlass to pivot.ini (the game reads it when it starts)

function GameRunning: Boolean; forward;

// ---- finding PhoenixXI ---------------------------------------------------------------------------------

function IsPhoenixDir(const Dir: String): Boolean;
begin
  Result := (Dir <> '') and FileExists(AddBackslash(Dir) + 'Ashita.dll') and DirExists(AddBackslash(Dir) + 'plugins') and
    (FileExists(AddBackslash(Dir) + 'bootloader\phoenix-loader.exe') or DirExists(AddBackslash(Dir) + 'polplugins'));
end;

// "gameDirectory": "C:\\PhoenixXI" from the PhoenixXI launcher's settings.json ('' when missing).
function LauncherGameDir: String;
var
  Raw: AnsiString;
  S, V: String;
  P, I: Integer;
begin
  Result := '';
  if not LoadStringFromFile(ExpandConstant('{userappdata}\com.phoenixxi.launcher\settings.json'), Raw) then
    Exit;
  S := String(Raw);
  P := Pos('"gameDirectory"', S);
  if P = 0 then
    Exit;
  I := P + Length('"gameDirectory"');
  while (I <= Length(S)) and (S[I] <> '"') do // past the colon to the value's opening quote
    I := I + 1;
  I := I + 1;
  V := '';
  while (I <= Length(S)) and (S[I] <> '"') do
  begin
    if (S[I] = '\') and (I < Length(S)) then
      I := I + 1; // \\ -> \, \" -> "
    V := V + S[I];
    I := I + 1;
  end;
  StringChangeEx(V, '/', '\', True);
  Result := RemoveBackslashUnlessRoot(Trim(V));
end;

function FindPhoenix: String;
var
  D: Integer;
  Dir: String;
begin
  Result := LauncherGameDir;
  if IsPhoenixDir(Result) then
    Exit;
  for D := Ord('C') to Ord('Z') do
  begin
    Dir := Chr(D) + ':\PhoenixXI';
    if IsPhoenixDir(Dir) then
    begin
      Result := Dir;
      Exit;
    end;
    Dir := Chr(D) + ':\Games\PhoenixXI';
    if IsPhoenixDir(Dir) then
    begin
      Result := Dir;
      Exit;
    end;
  end;
  Dir := ExpandConstant('{localappdata}\PhoenixXI');
  if IsPhoenixDir(Dir) then
  begin
    Result := Dir;
    Exit;
  end;
  Result := '';
end;

function DefaultPhoenixDir(Param: String): String;
begin
  if not Searched then
  begin
    FoundDir := FindPhoenix;
    Searched := True;
  end;
  if FoundDir <> '' then
    Result := FoundDir
  else
    Result := 'C:\PhoenixXI';
end;

procedure CurPageChanged(CurPageID: Integer);
var
  Done: String;
begin
  if CurPageID = wpFinished then
  begin
    // Setup adds no load line, so the launcher is how FarplaneUI starts with the game.
    // The game is still open: FarplaneUI starts with /load. A new EmberGlass overlay only takes when the game starts.
    Done := 'FarplaneUI is installed. To start it with the game, turn FarplaneUI on in the PhoenixXI launcher.';
    if GameRunning then
    begin
      Done := Done + #13#10#13#10 + 'In game, type /load farplaneui to start the new version. /fpui opens the settings and /fpui status shows the version.';
      if PivotAdded then
        Done := Done + #13#10#13#10 + 'The game''s own windows get the FarplaneUI look the next time you start the game.';
    end;
    WizardForm.FinishedLabel.Caption := Done;
    Exit;
  end;
  if CurPageID <> wpSelectDir then
    Exit;
  DefaultPhoenixDir('');
  if IsPhoenixDir(WizardDirValue) then
    WizardForm.SelectDirLabel.Caption := 'Setup found your PhoenixXI folder. FarplaneUI goes into its plugins, resources and polplugins folders.'
  else
  begin
    WizardForm.SelectDirLabel.Caption := 'Setup couldn''t find PhoenixXI. Click Browse and choose your PhoenixXI folder: the one that contains Ashita.dll and plugins (usually C:\PhoenixXI).';
    WizardForm.DirEdit.Text := '';
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir, Probe: String;
begin
  Result := True;
  if CurPageID <> wpSelectDir then
    Exit;
  Dir := WizardDirValue;
  if not IsPhoenixDir(Dir) then
  begin
    MsgBox('This doesn''t look like a PhoenixXI folder:' + #13#10 + Dir + #13#10#13#10 +
      'Choose the folder that contains Ashita.dll and plugins (usually C:\PhoenixXI).', mbError, MB_OK);
    Result := False;
    Exit;
  end;
  Probe := AddBackslash(Dir) + 'plugins\farplaneui-setup.tmp';
  if not SaveStringToFile(Probe, 'x', False) then
  begin
    MsgBox('Setup can''t write to ' + Dir + '.' + #13#10#13#10 +
      'Close Setup, right-click it and choose Run as administrator.', mbError, MB_OK);
    Result := False;
    Exit;
  end;
  DeleteFile(Probe);
end;

// ---- FarplaneUI must be unloaded (the game itself can stay open) ----------------------------------------------

function GameRunning: Boolean;
var
  Locator, Service, Procs: Variant;
begin
  Result := False;
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Procs := Service.ExecQuery('SELECT ProcessId FROM Win32_Process WHERE Name=''phoenix-loader.exe'' OR Name=''pol.exe'' OR Name=''Ashita-cli.exe''');
    Result := Procs.Count > 0;
  except
    Result := False;
  end;
end;

// A file the game has open can't be renamed. Missing files aren't locked.
function FileLocked(const Path: String): Boolean;
begin
  Result := False;
  if not FileExists(Path) then
    Exit;
  if RenameFile(Path, Path + '.setup') then
    RenameFile(Path + '.setup', Path)
  else
    Result := True;
end;

function AnyLockedIn(const Dir, Pattern: String): Boolean;
var
  F: TFindRec;
begin
  Result := False;
  if FindFirst(AddBackslash(Dir) + Pattern, F) then
  try
    repeat
      if FileLocked(AddBackslash(Dir) + F.Name) then
      begin
        Result := True;
        Exit;
      end;
    until not FindNext(F);
  finally
    FindClose(F);
  end;
end;

// While FarplaneUI is loaded the game holds its DLL and the two fonts the nameplates use; /unload lets go of all of
// them. Nothing else Setup writes is held open, so the game can keep running.
function FarplaneLoaded(const Dir: String): Boolean;
var
  Res: String;
begin
  Res := AddBackslash(Dir) + 'resources\farplaneui\';
  Result := FileLocked(AddBackslash(Dir) + 'plugins\FarplaneUI.dll') or AnyLockedIn(Res + 'ember_dock\fonts', '*.ttf') or
    AnyLockedIn(Res + 'fonts', '*.ttf');
end;

const
  UnloadMessage = 'FarplaneUI is loaded in the game right now.' + #13#10#13#10 +
    'Type this in the game''s chat to unload it, then click OK:' + #13#10#13#10 + '    /unload farplaneui';

function WaitForUnload(const Dir: String): Boolean;
begin
  Result := True;
  while FarplaneLoaded(Dir) do
    // Silent installs have no one to click OK (a suppressed box answers OK forever): fail instead.
    if WizardSilent or (MsgBox(UnloadMessage, mbInformation, MB_OKCANCEL) <> IDOK) then
    begin
      Result := False;
      Exit;
    end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not WaitForUnload(WizardDirValue) then
    Result := 'FarplaneUI is still loaded. Type /unload farplaneui in the game''s chat and run Setup again.';
end;

// ---- Visual C++ runtime ----------------------------------------------------------------------------------

function VCRedistNeeded: Boolean;
var
  Installed, Major, Minor: Cardinal;
  Key: String;
begin
  Result := True;
  Key := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x86';
  if RegQueryDWordValue(HKLM32, Key, 'Installed', Installed) and (Installed = 1) and
     RegQueryDWordValue(HKLM32, Key, 'Major', Major) and RegQueryDWordValue(HKLM32, Key, 'Minor', Minor) then
    Result := (Major < 14) or ((Major = 14) and (Minor < {#VcMinMinor}));
end;

// ---- text files, byte for byte ---------------------------------------------------------------------------
// default.txt is UTF-8 with box-drawing characters: it is edited as raw bytes, split on LF, so nothing else in it changes.

function LowerAscii(const S: String): String;
begin
  Result := Lowercase(S);
end;

function IsLoadLine(const Line: AnsiString): Boolean;
var
  T: String;
begin
  T := LowerAscii(Trim(String(Line)));
  Result := (T = '/load farplaneui') or (T = '/load farplaneui.dll');
end;

function Contains(const Line: AnsiString; const Sub: String): Boolean;
begin
  Result := Pos(LowerAscii(Sub), LowerAscii(String(Line))) > 0;
end;

procedure SplitLines(const S: AnsiString; var Lines: TAnsiLines; var Tail: AnsiString);
var
  I, Start, N: Integer;
begin
  // Each entry keeps its bytes (a CR included); Tail is what follows the last LF.
  SetArrayLength(Lines, 0);
  N := 0;
  Start := 1;
  for I := 1 to Length(S) do
    if S[I] = #10 then
    begin
      SetArrayLength(Lines, N + 1);
      Lines[N] := Copy(S, Start, I - Start);
      N := N + 1;
      Start := I + 1;
    end;
  Tail := Copy(S, Start, Length(S) - Start + 1);
end;

// Setup never adds a load line: players turn FarplaneUI on in the PhoenixXI launcher, which writes its own
// line in its PHOENIX ADDONS block. Setup 3.2 and earlier added '/load farplaneui' outside that block; this
// removes such a line and never touches the launcher's. With OnlyIfLauncherLoads (install), it does so only
// when the launcher's block loads FarplaneUI too, so a player who never turned it on there keeps loading it.
procedure RemoveLoadLine(const Dir: String; const OnlyIfLauncherLoads: Boolean);
var
  Path: String;
  Raw, Tail, Buf: AnsiString;
  Lines: TAnsiLines;
  I: Integer;
  InLauncher, LauncherLoads, Changed: Boolean;
begin
  Path := AddBackslash(Dir) + 'scripts\default.txt';
  if not LoadStringFromFile(Path, Raw) then
    Exit;
  SplitLines(Raw, Lines, Tail);
  InLauncher := False;
  LauncherLoads := False;
  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    if Contains(Lines[I], 'PHOENIX ADDONS (managed') then
      InLauncher := True
    else if Contains(Lines[I], 'END PHOENIX ADDONS') then
      InLauncher := False
    else if InLauncher and IsLoadLine(Lines[I]) then
      LauncherLoads := True;
  end;
  if OnlyIfLauncherLoads and not LauncherLoads then
    Exit;
  InLauncher := False;
  Changed := False;
  Buf := '';
  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    if Contains(Lines[I], 'PHOENIX ADDONS (managed') then
      InLauncher := True
    else if Contains(Lines[I], 'END PHOENIX ADDONS') then
      InLauncher := False;
    if (not InLauncher) and IsLoadLine(Lines[I]) then
      Changed := True // the launcher's own line stays: the launcher owns it
    else
      Buf := Buf + Lines[I] + #10;
  end;
  if (not InLauncher) and IsLoadLine(Tail) then
    Changed := True
  else
    Buf := Buf + Tail;
  if Changed then
    SaveStringToFile(Path, Buf, False);
end;

// ---- pivot.ini ---------------------------------------------------------------------------------------------

function IsSection(const Line: String): Boolean;
begin
  Result := (Length(Trim(Line)) > 0) and (Trim(Line)[1] = '[');
end;

function OverlayName(const Line: String): String;
var
  P: Integer;
begin
  P := Pos('=', Line);
  if P > 0 then
    Result := LowerAscii(Trim(Copy(Line, P + 1, Length(Line))))
  else
    Result := '';
end;

procedure AddPivotOverlay(const Dir: String);
var
  Path: String;
  L: TStringList;
  I, Sec, Last, N, Top, P: Integer;
begin
  Path := AddBackslash(Dir) + 'config\pivot\pivot.ini';
  if not FileExists(Path) then
  begin
    ForceDirectories(ExtractFileDir(Path));
    SaveStringToFile(Path, '[settings]' + #13#10 + 'root_path=' + AddBackslash(Dir) + 'polplugins\DATs' + #13#10 +
      'debug_log=false' + #13#10 + 'redirect_fopens=true' + #13#10 + '[overlays]' + #13#10 + '0=EmberGlass' + #13#10, False);
    PivotAdded := True;
    Exit;
  end;
  L := TStringList.Create;
  try
    L.LoadFromFile(Path);
    Sec := -1;
    for I := 0 to L.Count - 1 do
      if LowerAscii(Trim(L[I])) = '[overlays]' then
        Sec := I;
    if Sec < 0 then
    begin
      L.Add('[overlays]');
      L.Add('0=EmberGlass');
      PivotAdded := True;
    end
    else
    begin
      Last := Sec;
      Top := -1;
      I := Sec + 1;
      while (I < L.Count) and not IsSection(L[I]) do
      begin
        if OverlayName(L[I]) = 'emberglass' then
          Exit; // already listed
        P := Pos('=', L[I]);
        if P > 1 then
        begin
          N := StrToIntDef(Trim(Copy(L[I], 1, P - 1)), -1);
          if N > Top then
            Top := N;
        end;
        if Trim(L[I]) <> '' then
          Last := I;
        I := I + 1;
      end;
      L.Insert(Last + 1, IntToStr(Top + 1) + '=EmberGlass');
      PivotAdded := True;
    end;
    L.SaveToFile(Path);
  finally
    L.Free;
  end;
end;

// Takes EmberGlass out of [overlays] and numbers the rest 0, 1, 2 ... in the same order.
procedure RemovePivotOverlay(const Dir: String);
var
  Path: String;
  L: TStringList;
  I, Sec, N, P: Integer;
  Changed: Boolean;
begin
  Path := AddBackslash(Dir) + 'config\pivot\pivot.ini';
  if not FileExists(Path) then
    Exit;
  L := TStringList.Create;
  try
    L.LoadFromFile(Path);
    Sec := -1;
    for I := 0 to L.Count - 1 do
      if LowerAscii(Trim(L[I])) = '[overlays]' then
        Sec := I;
    if Sec < 0 then
      Exit;
    Changed := False;
    I := Sec + 1;
    while (I < L.Count) and not IsSection(L[I]) do
      if OverlayName(L[I]) = 'emberglass' then
      begin
        L.Delete(I);
        Changed := True;
      end
      else
        I := I + 1;
    if not Changed then
      Exit;
    N := 0;
    I := Sec + 1;
    while (I < L.Count) and not IsSection(L[I]) do
    begin
      P := Pos('=', L[I]);
      if (P > 1) and (StrToIntDef(Trim(Copy(L[I], 1, P - 1)), -1) >= 0) then
      begin
        L[I] := IntToStr(N) + Copy(L[I], P, Length(L[I]));
        N := N + 1;
      end;
      I := I + 1;
    end;
    L.SaveToFile(Path);
  finally
    L.Free;
  end;
end;

// ---- install / uninstall -----------------------------------------------------------------------------------

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    AddPivotOverlay(ExpandConstant('{app}'));
    RemoveLoadLine(ExpandConstant('{app}'), True);
  end;
end;

function InitializeUninstall: Boolean;
begin
  Result := True;
  while FarplaneLoaded(ExpandConstant('{app}')) do
    if UninstallSilent or (MsgBox(UnloadMessage, mbInformation, MB_OKCANCEL) <> IDOK) then
    begin
      Result := False;
      Exit;
    end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    RemovePivotOverlay(ExpandConstant('{app}'));
    RemoveLoadLine(ExpandConstant('{app}'), False);
  end;
end;
