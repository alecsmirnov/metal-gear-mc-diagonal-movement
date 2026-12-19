; Inno Setup script for metal-gear-mc-diagonal-movement.
; Build (from the repository root, after src\build.bat has populated dist\):
;   ISCC.exe /DMyAppVersion=0.5.0 installer\setup.iss
; The installer looks for the Steam library folder that contains
; "MG and MG2" (app 2131680) and copies the plugin and the default INI into it.

#ifndef MyAppVersion
  #define MyAppVersion "0.5.0"
#endif

#define MyAppName "Metal Gear (MSX) Diagonal Movement"
#define MyAppPublisher "metal-gear-mc-diagonal-movement"
#define MyDistDir AddBackslash(SourcePath) + "..\dist"
#define MyRootDir AddBackslash(SourcePath) + ".."

[Setup]
AppId={{010A2349-8475-43B8-98DE-EBB906C5625C}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={code:FindGameDir}
DisableProgramGroupPage=yes
DirExistsWarning=no
OutputDir={#MyDistDir}
OutputBaseFilename=metal-gear-mc-diagonal-movement-{#MyAppVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile={#MyRootDir}\LICENSE
UninstallDisplayName={#MyAppName}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Files]
Source: "{#MyDistDir}\metal-gear-mc-diagonal-movement.asi"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#MyDistDir}\metal-gear-mc-diagonal-movement.ini"; DestDir: "{app}"; Flags: ignoreversion onlyifdoesntexist

[UninstallDelete]
Type: files; Name: "{app}\metal-gear-mc-diagonal-movement.log"

[Code]
function UnescapeVdf(const S: String): String;
begin
  Result := S;
  StringChangeEx(Result, '\\', '\', True);
end;

function GameDirInLibrary(const LibDir: String): String;
var
  Dir: String;
begin
  Result := '';
  Dir := AddBackslash(LibDir) + 'steamapps\common\MG and MG2';
  if FileExists(AddBackslash(Dir) + 'METAL GEAR.exe') and FileExists(AddBackslash(Dir) + 'mg1.dll') then
    Result := Dir;
end;

function FindGameInVdf(const VdfFile: String): String;
var
  Lines: TStringList;
  I, P: Integer;
  Token: String;
begin
  Result := '';
  if not FileExists(VdfFile) then Exit;
  Lines := TStringList.Create;
  try
    Lines.LoadFromFile(VdfFile);
    for I := 0 to Lines.Count - 1 do begin
      Token := Lines[I];
      P := Pos('"', Token);
      if P = 0 then Continue;
      Delete(Token, 1, P);              { drop up to and including the first quote }
      P := Pos('"', Token);
      if P = 0 then Continue;
      Delete(Token, 1, P);              { drop the first token and its closing quote }
      P := Pos('"', Token);
      if P = 0 then Continue;
      Delete(Token, 1, P);              { drop the opening quote of the value }
      P := Pos('"', Token);
      if P = 0 then Continue;
      Delete(Token, P, Length(Token));  { keep only the value }
      Token := UnescapeVdf(Token);
      if (Length(Token) >= 3) and (Pos(':', Token) > 0) then begin
        Result := GameDirInLibrary(Token);
        if Result <> '' then Exit;
      end;
    end;
  finally
    Lines.Free;
  end;
end;

function FindGameDir(Param: String): String;
var
  SteamPath, Found: String;
begin
  Result := '';
  if RegQueryStringValue(HKCU, 'Software\Valve\Steam', 'SteamPath', SteamPath) or
     RegQueryStringValue(HKLM, 'SOFTWARE\WOW6432Node\Valve\Steam', 'InstallPath', SteamPath) then begin
    Found := GameDirInLibrary(SteamPath);
    if Found = '' then
      Found := FindGameInVdf(AddBackslash(SteamPath) + 'steamapps\libraryfolders.vdf');
    Result := Found;
  end;
  if Result = '' then
    Result := GameDirInLibrary(ExpandConstant('{pf32}\Steam'));
  if Result = '' then
    Result := ExpandConstant('{pf32}\Steam\steamapps\common\MG and MG2');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir: String;
begin
  Result := True;
  if CurPageID = wpSelectDir then begin
    Dir := WizardForm.DirEdit.Text;
    if (not FileExists(AddBackslash(Dir) + 'METAL GEAR.exe')) or
       (not FileExists(AddBackslash(Dir) + 'mg1.dll')) then begin
      MsgBox('This folder does not look like the Metal Gear & Metal Gear 2 (Master Collection) folder:' + #13#10 +
             'METAL GEAR.exe and mg1.dll were not found there.' + #13#10 +
             'Select the "MG and MG2" folder inside your Steam library.', mbError, MB_OK);
      Result := False;
    end else if (not FileExists(AddBackslash(Dir) + 'winhttp.dll')) and
                (not FileExists(AddBackslash(Dir) + 'wininet.dll')) then begin
      MsgBox('Ultimate ASI Loader (winhttp.dll or wininet.dll) was not found in this folder.' + #13#10 +
             'The plugin is an ASI and will not load without it.' + #13#10 +
             'Install MGSHDFix or Ultimate ASI Loader, or copy the loader DLL into the game folder.', mbInformation, MB_OK);
    end;
  end;
end;
