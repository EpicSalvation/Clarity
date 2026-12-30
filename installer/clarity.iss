; Clarity Installer - Inno Setup Script
; Build the installer by running package.bat, or manually:
;   1. Build Clarity in Release mode
;   2. Run package.bat to stage files into installer\staging\
;   3. Run this script with Inno Setup

; ---- Configuration ----
; The version is NOT authored here. It comes from the VERSION file at the
; repository root, which is the single source of truth shared with
; CMakeLists.txt and the website. package.bat passes it in with
; /DMyAppVersion=...; compiling this script directly reads the file instead.
#define MyAppName "Clarity"
#ifndef MyAppVersion
  #define VersionFile AddBackslash(SourcePath) + "..\VERSION"
  #define VersionHandle FileOpen(VersionFile)
  #define MyAppVersion Trim(FileRead(VersionHandle))
  #expr FileClose(VersionHandle)
#endif
#if MyAppVersion == ""
  #error "Version is empty. Expected to read it from the VERSION file at the repo root, or to be given /DMyAppVersion=x.y.z (package.bat does this)."
#endif
#define MyAppPublisher "Clarity"
#define MyAppExeName "Clarity.exe"
#define MyAppAssocName "Clarity Presentation"
#define MyAppAssocExt ".cly"
#define MyAppAssocKey StringChange(MyAppAssocName, " ", "") + MyAppAssocExt

; Staging directory populated by package.bat
#define StagingDir "staging"

[Setup]
AppId={{E8F3B2A1-7C4D-4E9F-A1B6-3D5E7F9A2C4B}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
OutputDir=output
OutputBaseFilename=ClaritySetup-{#MyAppVersion}
SetupIconFile=..\resources\clarity.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ChangesAssociations=yes
; Require no admin rights by default (installs to user's AppData)
; Change to "admin" if you want Program Files installation
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "german"; MessagesFile: "compiler:Languages\German.isl"
Name: "french"; MessagesFile: "compiler:Languages\French.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "fileassoc"; Description: "Associate .cly files with {#MyAppName}"; GroupDescription: "File associations:"

[Files]
; Everything from the staging directory — windeployqt output, app data, translations.
; Using a single recursive entry keeps this simple and automatically picks up
; whatever windeployqt deploys (DLLs, plugins, QML modules, etc.).
; bible.db is excluded here and handled by the entry below.
Source: "{#StagingDir}\*"; DestDir: "{app}"; Excludes: "\data\bible.db"; Flags: ignoreversion recursesubdirs createallsubdirs

; Never replace an existing bible.db. Older versions of Clarity stored the
; Bibles a user imported inside this file, so replacing it during an update
; deleted them. The app now copies it to the user's data folder on first run
; and stores imports there, but on the first update from such a version the
; installer runs BEFORE the app has had a chance to make that copy.
; If the stock database ever has to change, ship it under a new file name
; rather than removing this flag.
Source: "{#StagingDir}\data\bible.db"; DestDir: "{app}\data"; Flags: onlyifdoesntexist

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
; File association for .cly files
Root: HKA; Subkey: "Software\Classes\{#MyAppAssocKey}"; ValueType: string; ValueName: ""; ValueData: "{#MyAppAssocName}"; Flags: uninsdeletekey; Tasks: fileassoc
Root: HKA; Subkey: "Software\Classes\{#MyAppAssocKey}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyAppExeName},0"; Tasks: fileassoc
Root: HKA; Subkey: "Software\Classes\{#MyAppAssocKey}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Tasks: fileassoc
Root: HKA; Subkey: "Software\Classes\{#MyAppAssocExt}"; ValueType: string; ValueName: ""; ValueData: "{#MyAppAssocKey}"; Flags: uninsdeletevalue; Tasks: fileassoc

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Launch {#MyAppName}"; Flags: nowait postinstall skipifsilent
