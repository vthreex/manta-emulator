; Inno Setup 6 script for the one-file Windows installer: MantaEmulator-Setup-v<version>.exe
; Built by .github/workflows/release.yml (tools/windows/build_installer.ps1):
;   iscc /DAppVersion=1.2.1 /DStageDir=<staged app folder> /DOutDir=<output folder> tools\windows\manta-emulator.iss
; The stage folder holds the PyInstaller app (MantaControl.exe + _internal\), bin\ (emulator exes + DLLs), configs\, licenses\, source\.
; Per-user install (no admin prompt) so the app can update itself silently: frontend/updater.py runs this installer with
;   /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /RELAUNCH
; Firmware only when built with build_installer.ps1 -WithFirmware (release.yml BUNDLE_FIRMWARE); otherwise put your own dump at
; <install folder>\work\firmware-original.bin or pick it in the app.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef StageDir
  #define StageDir "..\..\stage"
#endif
#ifndef OutDir
  #define OutDir "..\..\dist"
#endif

[Setup]
AppId={{BE5191CE-0969-4090-9A33-64CCDF4793BA}
AppName=Manta TV Firmware Emulator
AppVersion={#AppVersion}
AppVerName=Manta TV Firmware Emulator {#AppVersion}
AppPublisher=vthreex
AppPublisherURL=https://github.com/vthreex/manta-emulator
AppSupportURL=https://github.com/vthreex/manta-emulator/issues
AppUpdatesURL=https://github.com/vthreex/manta-emulator/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\MantaEmulator
DefaultGroupName=Manta Emulator
DisableProgramGroupPage=yes
DisableDirPage=auto
UsePreviousAppDir=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutDir}
OutputBaseFilename=MantaEmulator-Setup-v{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
UninstallDisplayIcon={app}\MantaControl.exe
LicenseFile={#StageDir}\LICENSE

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[InstallDelete]
; the PyInstaller runtime is replaced as a whole on every update, so stale modules from an older version never linger
Type: filesandordirs; Name: "{app}\_internal"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Dirs]
; user data (own firmware dumps, save states, NVRAM) lives here and survives updates and uninstall
Name: "{app}\work"; Flags: uninsneveruninstall
Name: "{app}\work\checkpoints"; Flags: uninsneveruninstall

[Icons]
Name: "{group}\Manta Emulator"; Filename: "{app}\MantaControl.exe"
Name: "{group}\Uninstall Manta Emulator"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Manta Emulator"; Filename: "{app}\MantaControl.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\MantaControl.exe"; Description: "{cm:LaunchProgram,Manta Emulator}"; Flags: nowait postinstall skipifsilent
; after a silent self-update the app is started again
Filename: "{app}\MantaControl.exe"; Flags: nowait; Check: ShouldRelaunch

[Code]
function ShouldRelaunch: Boolean;
begin
  Result := WizardSilent and (Pos('/RELAUNCH', UpperCase(GetCmdTail)) > 0);
end;
