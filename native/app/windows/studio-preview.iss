; Layout review only. No files, associations, registry entries or installation.
[Setup]
AppName=RUDRA Studio Preview
AppVersion=1.5
AppPublisher=FXTD Studios
CreateAppDir=no
Uninstallable=no
PrivilegesRequired=lowest
WizardStyle=modern dark
WizardSizePercent=110
WizardSmallImageFile=..\icons\rudra-1024.png
SetupIconFile=..\icons\rudra.ico
DisableWelcomePage=no
OutputBaseFilename=RUDRA-Setup-Design-Only
InfoBeforeFile={#SourceDir}\LICENSE
[Messages]
WelcomeLabel1=RUDRA  1.5
WelcomeLabel2=HDR reconstruction%nFXTD Studios%n%nSetup design preview%n%nReview the licence and privacy information. This preview cannot install software.
[Files]
Source: "{#SourceDir}\PRIVACY.txt"; Flags: dontcopy
[Code]
procedure InitializeWizard;
var
  PrivacyText: AnsiString;
begin
  WizardForm.WizardBitmapImage.Bitmap.Assign(WizardForm.WizardSmallBitmapImage.Bitmap);
  WizardForm.WizardBitmapImage.Stretch := True;
  WizardForm.WizardBitmapImage.SetBounds(ScaleX(32), ScaleY(42), ScaleX(78), ScaleY(78));
  WizardForm.WelcomeLabel1.Left := ScaleX(145);
  WizardForm.WelcomeLabel2.Left := ScaleX(145);
  WizardForm.WelcomeLabel1.Top := ScaleY(43);
  WizardForm.WelcomeLabel1.Font.Size := 24;
  WizardForm.WelcomeLabel1.Font.Color := $00FFBB85;
  WizardForm.WelcomeLabel2.Top := ScaleY(105);
  WizardForm.WelcomeLabel2.Font.Size := 11;
  ExtractTemporaryFile('PRIVACY.txt');
  if LoadStringFromFile(ExpandConstant('{tmp}\PRIVACY.txt'), PrivacyText) then
    CreateOutputMsgMemoPage(wpInfoBefore, 'Privacy', 'Network activity and update checks', '', String(PrivacyText));
end;
procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpReady then begin
    WizardForm.NextButton.Visible := False;
    WizardForm.CancelButton.Caption := 'Close preview';
  end;
end;
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := 'Design preview only';
end;
