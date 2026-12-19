; Instalador de 32to64 by DSK. Compilar con ISCC.exe (ver build.ps1). Los binarios salen de ..\dist
#define AppName "32to64 by DSK"
#define AppVer  "1.2.0"

[Setup]
AppId={{6E1F2A3C-5B7D-4C8E-9A10-32A064D5C001}
AppName={#AppName}
AppVersion={#AppVer}
AppPublisher=DSK
DefaultDirName={autopf}\DSK\32to64
DefaultGroupName=DSK\32to64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=..\dist
OutputBaseFilename=32to64_Setup_{#AppVer}
SetupIconFile=..\Resources\icon.ico
UninstallDisplayIcon={app}\32to64 Standalone.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"

[Tasks]
Name: "desktopicon"; Description: "Crear icono en el escritorio"; Flags: unchecked

[Files]
; VST3 -> carpeta estándar de VST3
Source: "..\dist\32to64.vst3\*"; DestDir: "{commoncf64}\VST3\32to64.vst3"; Flags: recursesubdirs ignoreversion
Source: "..\dist\32to64 FX.vst3\*"; DestDir: "{commoncf64}\VST3\32to64 FX.vst3"; Flags: recursesubdirs ignoreversion
; App y procesos externos (el VST3 los encuentra por registro: InstallDir)
Source: "..\dist\32to64 Standalone.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\32to64Host64.exe";      DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\32to64Host32.exe";      DestDir: "{app}"; Flags: ignoreversion
Source: "..\Resources\icon.ico";         DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\32to64"; Filename: "{app}\32to64 Standalone.exe"; IconFilename: "{app}\icon.ico"
Name: "{group}\Desinstalar 32to64"; Filename: "{uninstallexe}"
Name: "{autodesktop}\32to64"; Filename: "{app}\32to64 Standalone.exe"; IconFilename: "{app}\icon.ico"; Tasks: desktopicon

[Registry]
Root: HKLM; Subkey: "SOFTWARE\DSK\32to64"; ValueType: string; ValueName: "InstallDir"; ValueData: "{app}"; Flags: uninsdeletekey

[Run]
Filename: "{app}\32to64 Standalone.exe"; Description: "Abrir 32to64"; Flags: nowait postinstall skipifsilent
