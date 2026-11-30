; installer.iss — Instalador de JPBrowser para Windows (Inno Setup 6)
; Compilar con: ISCC.exe installer\installer.iss
; Salida: dist\JPBrowser-Setup-win64.exe

#define MyAppName "JPBrowser"
#define MyAppVersion "0.2.0"
#define MyAppPublisher "JPBrowser Project"
#define MyAppExeName "jpbrowser.exe"

[Setup]
AppId={{5B2E9C41-8A67-4D3F-9E11-0C7A6F2D4B80}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
OutputBaseFilename=JPBrowser-Setup-win64
OutputDir=..\dist
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesInstallIn64BitMode=x64
PrivilegesRequired=lowest
UninstallDisplayName={#MyAppName}
UninstallDisplayIcon={app}\{#MyAppExeName}

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Crear un icono en el escritorio"; GroupDescription: "Iconos adicionales:"; Flags: unchecked

[Files]
; exe portátil autocontenido (estático): único archivo necesario
Source: "..\jpbrowser.exe"; DestDir: "{app}"; Flags: ignoreversion
; Cargador del motor Chromium (WebView2). El runtime lo trae Windows 10/11.
Source: "..\WebView2Loader.dll"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\Desinstalar {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Ejecutar {#MyAppName}"; Flags: nowait postinstall skipifsilent
