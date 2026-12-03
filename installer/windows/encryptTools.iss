#define MyAppName "encryptTools"
#ifndef MyAppVersion
  #define MyAppVersion "4.5.3"
#endif
#define MyAppPublisher "xiaowen1448"
#define MyAppExeName "encryptTools.exe"
#define WizardSize 900

[Setup]
AppId={{8F3E9D4A-6B7C-4E2F-9A31-5C8D7E0F1B2C}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppName}
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=no
LanguageDetectionMethod=locale
DisableProgramGroupPage=yes
OutputDir=..\..\publish\windows
OutputBaseFilename=encryptTools-setup
SetupIconFile=..\..\EncryptTools.Qt\resources\app.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppName}
CloseApplications=yes

[Languages]
Name: "chinesesimp"; MessagesFile: "ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Code]
var
  ResizingWizard: Boolean;

procedure KeepWizardSquare(Sender: TObject);
begin
  if ResizingWizard then Exit;
  ResizingWizard := True;
  try
    if WizardForm.Width <> {#WizardSize} then WizardForm.Width := {#WizardSize};
    if WizardForm.Height <> {#WizardSize} then WizardForm.Height := {#WizardSize};
  finally
    ResizingWizard := False;
  end;
end;

procedure InitializeWizard();
begin
  WizardForm.BorderStyle := bsSingle;
  WizardForm.Width := {#WizardSize};
  WizardForm.Height := {#WizardSize};
  WizardForm.Position := poScreenCenter;
  WizardForm.OnResize := @KeepWizardSquare;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  KeepWizardSquare(WizardForm);
end;

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "startmenuicon"; Description: "{cm:CreateQuickLaunchIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: checkedonce

[Files]
Source: "..\..\publish\windows\.installer-stage\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: startmenuicon
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent
