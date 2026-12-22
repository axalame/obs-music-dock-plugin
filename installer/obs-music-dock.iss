; OBS Music Dock v2.0.0 — Smart Windows Installer (Inno Setup 6)
; Automatically detects OBS Studio version (33+ flat ProgramData layout vs legacy <33 vs portable).

#ifndef AppVersion
  #define AppVersion "2.1.1"
#endif

#define AppName "OBS Music Dock"
#define PluginId "obs-music-dock"
#define AppPublisher "axalame"
#define AppURL "https://github.com/axalame/obs-music-dock-plugin"
#define SourceDir "..\dist\obs-music-dock"

[Setup]
AppId={{8F5E3B72-3C4E-4A9E-9A55-7E4B6C9A2000}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
DefaultDirName={commonappdata}\obs-studio\plugins\{#PluginId}
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\release
OutputBaseFilename=obs-music-dock-{#AppVersion}-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#AppName}
CloseApplications=no

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
russian.WelcomeLabel2=Установщик автоматически определит версию OBS Studio и установит {#AppName} v{#AppVersion} в правильную папку (поддерживается OBS 33+ и более ранние версии, включая portable).%n%nПосле установки откройте OBS → «Док-панели» → «Music Dock» и нажмите «+ Добавить оверлей в сцену».
english.WelcomeLabel2=This installer automatically detects your OBS Studio version and installs {#AppName} v{#AppVersion} into the proper plugin folder (supports OBS 33+, older versions, and portable mode).%n%nAfter installation, open OBS → Docks → Music Dock and click "+ Add Overlay to Scene".

[Files]
; Actual deployment target is computed dynamically in CurStepChanged so OBS 33+, legacy, and portable all work cleanly.
Source: "{#SourceDir}\obs-music-dock.dll"; DestDir: "{tmp}\payload"; Flags: ignoreversion
Source: "{#SourceDir}\data\*"; DestDir: "{tmp}\payload\data"; Flags: ignoreversion recursesubdirs createallsubdirs

[Code]
var
  ModePage: TWizardPage;
  RadioStandard: TRadioButton;
  RadioPortable: TRadioButton;
  PortableDirEdit: TEdit;
  PortableBrowseBtn: TButton;
  InfoLabel: TLabel;
  DetectedObsDir: String;
  DetectedObsMajor: Integer;
  TargetDllDir: String;
  TargetDataDir: String;

function GetObsInstallDir(): String;
var
  Val: String;
begin
  Result := '';
  if RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', Val) and DirExists(Val) then
    Result := Val
  else if RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', Val) and DirExists(Val) then
    Result := Val
  else if RegQueryStringValue(HKCU, 'SOFTWARE\OBS Studio', '', Val) and DirExists(Val) then
    Result := Val
  else if DirExists(ExpandConstant('{commonpf64}\obs-studio')) then
    Result := ExpandConstant('{commonpf64}\obs-studio');
end;

function GetObsMajorVersion(const ObsDir: String): Integer;
var
  ExePath: String;
  MS, LS: Cardinal;
begin
  Result := 0;
  ExePath := AddBackslash(ObsDir) + 'bin\64bit\obs64.exe';
  if FileExists(ExePath) then
  begin
    if GetVersionNumbers(ExePath, MS, LS) then
      Result := MS shr 16;
  end;
end;

function IsObsRunning(): Boolean;
var
  ResultCode: Integer;
begin
  Exec(ExpandConstant('{cmd}'), '/C tasklist /FI "IMAGENAME eq obs64.exe" /NH | find /I "obs64.exe" >NUL', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Result := (ResultCode = 0);
end;

procedure OnBrowsePortable(Sender: TObject);
var
  Dir: String;
begin
  Dir := PortableDirEdit.Text;
  if BrowseForFolder('Выберите корневую папку OBS Studio (где лежит bin\64bit\obs64.exe):', Dir, False) then
    PortableDirEdit.Text := Dir;
end;

procedure OnModeToggle(Sender: TObject);
begin
  PortableDirEdit.Enabled := RadioPortable.Checked;
  PortableBrowseBtn.Enabled := RadioPortable.Checked;
end;

procedure UpdateDetectedLabel();
begin
  if DetectedObsDir <> '' then
  begin
    if DetectedObsMajor >= 33 then
      InfoLabel.Caption := 'Найден OBS Studio ' + IntToStr(DetectedObsMajor) + ' (' + DetectedObsDir + ')' + #13#10 +
                           'Будет использован новый формат OBS 33+: ProgramData\obs-studio\plugins\obs-music-dock\'
    else if DetectedObsMajor > 0 then
      InfoLabel.Caption := 'Найден OBS Studio ' + IntToStr(DetectedObsMajor) + ' (' + DetectedObsDir + ')' + #13#10 +
                           'Будет использован формат OBS < 33: ProgramData\obs-studio\plugins\obs-music-dock\bin\64bit\'
    else
      InfoLabel.Caption := 'Найдена папка OBS Studio: ' + DetectedObsDir + #13#10 +
                           'Будет использован стандартный путь OBS 33+: ProgramData\obs-studio\plugins\obs-music-dock\';
  end
  else
  begin
    InfoLabel.Caption := 'Стандартный OBS Studio не найден в реестре.' + #13#10 +
                         'Можно установить в ProgramData (OBS 33+) или указать папку portable OBS.';
  end;
end;

procedure InitializeWizard();
begin
  DetectedObsDir := GetObsInstallDir();
  DetectedObsMajor := 0;
  if DetectedObsDir <> '' then
    DetectedObsMajor := GetObsMajorVersion(DetectedObsDir);

  ModePage := CreateCustomPage(wpWelcome, 'Выбор установки OBS Studio', 'Установщик автоматически подберёт нужную структуру папок.');

  InfoLabel := TLabel.Create(ModePage);
  InfoLabel.Parent := ModePage.Surface;
  InfoLabel.Left := 0;
  InfoLabel.Top := 0;
  InfoLabel.Width := ModePage.SurfaceWidth;
  InfoLabel.Height := 48;
  InfoLabel.WordWrap := True;
  UpdateDetectedLabel();

  RadioStandard := TRadioButton.Create(ModePage);
  RadioStandard.Parent := ModePage.Surface;
  RadioStandard.Left := 0;
  RadioStandard.Top := 64;
  RadioStandard.Width := ModePage.SurfaceWidth;
  RadioStandard.Caption := 'Обычный OBS Studio (рекомендуется)';
  RadioStandard.Checked := True;
  RadioStandard.OnClick := @OnModeToggle;

  RadioPortable := TRadioButton.Create(ModePage);
  RadioPortable.Parent := ModePage.Surface;
  RadioPortable.Left := 0;
  RadioPortable.Top := 94;
  RadioPortable.Width := ModePage.SurfaceWidth;
  RadioPortable.Caption := 'Portable-версия OBS Studio (указать папку вручную)';
  RadioPortable.OnClick := @OnModeToggle;

  PortableDirEdit := TEdit.Create(ModePage);
  PortableDirEdit.Parent := ModePage.Surface;
  PortableDirEdit.Left := 20;
  PortableDirEdit.Top := 122;
  PortableDirEdit.Width := ModePage.SurfaceWidth - 110;
  PortableDirEdit.Text := DetectedObsDir;
  PortableDirEdit.Enabled := False;

  PortableBrowseBtn := TButton.Create(ModePage);
  PortableBrowseBtn.Parent := ModePage.Surface;
  PortableBrowseBtn.Left := ModePage.SurfaceWidth - 82;
  PortableBrowseBtn.Top := 120;
  PortableBrowseBtn.Width := 82;
  PortableBrowseBtn.Caption := 'Обзор...';
  PortableBrowseBtn.Enabled := False;
  PortableBrowseBtn.OnClick := @OnBrowsePortable;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ObsDir: String;
  MajorVer: Integer;
begin
  Result := '';

  while IsObsRunning() do
  begin
    if MsgBox('OBS Studio сейчас запущен. Закройте его перед установкой плагина и нажмите «Повтор».',
              mbConfirmation, MB_RETRYCANCEL) = IDCANCEL then
    begin
      Result := 'Установка отменена: OBS Studio запущен.';
      Exit;
    end;
  end;

  if RadioPortable.Checked then
  begin
    ObsDir := Trim(PortableDirEdit.Text);
    if (ObsDir = '') or (not DirExists(ObsDir)) then
    begin
      Result := 'Укажите существующую папку portable-версии OBS Studio.';
      Exit;
    end;
    MajorVer := GetObsMajorVersion(ObsDir);
    if (MajorVer = 0) or (MajorVer >= 33) then
    begin
      TargetDllDir := AddBackslash(ObsDir) + 'plugins\{#PluginId}';
      TargetDataDir := AddBackslash(TargetDllDir) + 'data';
    end
    else
    begin
      TargetDllDir := AddBackslash(ObsDir) + 'obs-plugins\64bit';
      TargetDataDir := AddBackslash(ObsDir) + 'data\obs-plugins\{#PluginId}';
    end;
  end
  else
  begin
    MajorVer := DetectedObsMajor;
    if (MajorVer = 0) or (MajorVer >= 33) then
    begin
      TargetDllDir := ExpandConstant('{commonappdata}\obs-studio\plugins\{#PluginId}');
      TargetDataDir := AddBackslash(TargetDllDir) + 'data';
    end
    else
    begin
      TargetDllDir := ExpandConstant('{commonappdata}\obs-studio\plugins\{#PluginId}\bin\64bit');
      TargetDataDir := ExpandConstant('{commonappdata}\obs-studio\plugins\{#PluginId}\data');
    end;
  end;
end;

procedure CopyDirRecursive(const SrcDir, DstDir: String);
var
  FindRec: TFindRec;
  SrcPath, DstPath: String;
begin
  ForceDirectories(DstDir);
  if FindFirst(AddBackslash(SrcDir) + '*', FindRec) then
  begin
    try
      repeat
        if (FindRec.Name <> '.') and (FindRec.Name <> '..') then
        begin
          SrcPath := AddBackslash(SrcDir) + FindRec.Name;
          DstPath := AddBackslash(DstDir) + FindRec.Name;
          if FindRec.Attributes and FILE_ATTRIBUTE_DIRECTORY <> 0 then
            CopyDirRecursive(SrcPath, DstPath)
          else
            FileCopy(SrcPath, DstPath, False);
        end;
      until not FindNext(FindRec);
    finally
      FindClose(FindRec);
    end;
  end;
end;

procedure CleanupLegacyV1(const ObsDir: String);
var
  EmptyLocale: String;
  Size: Int64;
begin
  if ObsDir = '' then Exit;
  DeleteFile(AddBackslash(ObsDir) + 'bin\64bit\obs-music-dock.dll');
  DeleteFile(AddBackslash(ObsDir) + 'bin\64bit\obs-music-dock.pdb');
  DelTree(AddBackslash(ObsDir) + 'data\obs-plugins\obs-music-dock', True, True, True);

  EmptyLocale := AddBackslash(ObsDir) + 'data\locale\en-US.ini';
  if FileExists(EmptyLocale) and FileSize64(EmptyLocale, Size) and (Size = 0) then
    DeleteFile(EmptyLocale);
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  MarkerPath: String;
begin
  if CurStep = ssPostInstall then
  begin
    // Remove broken v1.0.0 files from Program Files\obs-studio if present
    CleanupLegacyV1(DetectedObsDir);

    // If upgrading from legacy <33 layout to 33+ flat layout, remove old bin\64bit duplicate
    if TargetDllDir = ExpandConstant('{commonappdata}\obs-studio\plugins\{#PluginId}') then
    begin
      DeleteFile(AddBackslash(TargetDllDir) + 'bin\64bit\obs-music-dock.dll');
      DeleteFile(AddBackslash(TargetDllDir) + 'bin\64bit\obs-music-dock.pdb');
      RemoveDir(AddBackslash(TargetDllDir) + 'bin\64bit');
      RemoveDir(AddBackslash(TargetDllDir) + 'bin');
    end;

    ForceDirectories(TargetDllDir);
    ForceDirectories(TargetDataDir);

    FileCopy(ExpandConstant('{tmp}\payload\obs-music-dock.dll'),
             AddBackslash(TargetDllDir) + 'obs-music-dock.dll',
             False);
    CopyDirRecursive(ExpandConstant('{tmp}\payload\data'), TargetDataDir);

    // Save exact installed paths for clean uninstall
    MarkerPath := ExpandConstant('{app}\install_paths.ini');
    ForceDirectories(ExpandConstant('{app}'));
    SetIniString('Paths', 'DllDir', TargetDllDir, MarkerPath);
    SetIniString('Paths', 'DataDir', TargetDataDir, MarkerPath);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  MarkerPath, DllDir, DataDir: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    MarkerPath := ExpandConstant('{app}\install_paths.ini');
    DllDir := GetIniString('Paths', 'DllDir', '', MarkerPath);
    DataDir := GetIniString('Paths', 'DataDir', '', MarkerPath);

    if DllDir <> '' then
    begin
      DeleteFile(AddBackslash(DllDir) + 'obs-music-dock.dll');
      DeleteFile(AddBackslash(DllDir) + 'obs-music-dock.pdb');
    end;
    if DataDir <> '' then
      DelTree(DataDir, True, True, True);

    DeleteFile(MarkerPath);

    // Also clean default OBS 33 ProgramData location if empty
    DelTree(ExpandConstant('{commonappdata}\obs-studio\plugins\{#PluginId}'), True, True, True);
  end;
end;
