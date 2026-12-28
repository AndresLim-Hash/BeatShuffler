; Instalador de BeatShuffler para Windows (Inno Setup 7). Lo construye empaquetar.ps1.
; Prueba sin permisos ni tocar el sistema:  "Instalar BeatShuffler.exe" /CURRENTUSER /PRUEBA=C:\carpeta /DIR=C:\carpeta\app /VERYSILENT
#ifndef Version
  #error Falta /DVersion
#endif

[Setup]
AppId={{3E9A41C7-5D28-4B16-8F0E-A6C2D17B9354}
AppName=BeatShuffler
AppVersion={#Version}
AppVerName=BeatShuffler {#Version}
AppPublisher=Blackpanda
AppCopyright=Blackpanda · uso personal y de investigación
VersionInfoVersion={#Version}
VersionInfoCompany=Blackpanda
VersionInfoDescription=Instalador de BeatShuffler {#Version}
VersionInfoProductName=BeatShuffler
DefaultDirName={autopf}\Blackpanda\BeatShuffler
DefaultGroupName=Blackpanda\BeatShuffler
DisableProgramGroupPage=yes
DisableDirPage=yes
UsePreviousAppDir=no
InfoBeforeFile={#Origen}\licencia.txt
OutputDir={#Salida}
OutputBaseFilename=Instalar BeatShuffler {#Version}
SetupIconFile=beatshuffler.ico
UninstallDisplayIcon={app}\beatshuffler.ico
UninstallDisplayName=BeatShuffler {#Version}
WizardStyle=modern dynamic
WizardImageFile=lateral_100.bmp,lateral_125.bmp,lateral_150.bmp,lateral_175.bmp,lateral_200.bmp
WizardSmallImageFile=mini_100.bmp,mini_125.bmp,mini_150.bmp,mini_175.bmp,mini_200.bmp
WizardImageStretch=no
Compression=lzma2/ultra64
SolidCompression=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ShowLanguageDialog=auto
CloseApplications=no
UsedUserAreasWarning=no

[Languages]
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
es.CompVst3=Plugin VST3 (Ableton Live, Cubase, Studio One, FL Studio...)
en.CompVst3=VST3 plugin (Ableton Live, Cubase, Studio One, FL Studio...)
es.CompClap=Plugin CLAP (Bitwig, REAPER, FL Studio...)
en.CompClap=CLAP plugin (Bitwig, REAPER, FL Studio...)
es.CompApp=Programa BeatShuffler, para usarlo sin DAW
en.CompApp=BeatShuffler program, to use it without a DAW
es.OpenApp=Abrir BeatShuffler
en.OpenApp=Open BeatShuffler
es.CompManual=Guía rápida y Guía completa (PDF)
en.CompManual=Quick guide and full guide (PDF, in Spanish)
es.TypeFull=Instalación completa
en.TypeFull=Full installation
es.TypeCustom=Personalizada
en.TypeCustom=Custom
es.CloseLive=Cierra Ableton Live y BeatShuffler antes de continuar.%n%nCuando lo hayas cerrado, pulsa Reintentar.
en.CloseLive=Please close Ableton Live and BeatShuffler before continuing.%n%nPress Retry once it is closed.
es.NeedAdmin=Hace falta permiso de administrador para instalar los plugins.
en.NeedAdmin=Administrator permission is needed to install the plugins.
es.BackupFailed=No se ha podido guardar una copia de la versión instalada. Cierra tu DAW y vuelve a intentarlo.
en.BackupFailed=The installed version could not be backed up. Close your DAW and try again.
es.Done=BeatShuffler {#Version} está instalado.%n%nAbre tu DAW y búscalo entre los efectos de audio, en Blackpanda. Si no aparece, vuelve a escanear los plugins.%n%nLa primera vez que lo abras, un tour corto te enseña dónde está cada cosa.
en.Done=BeatShuffler {#Version} is installed.%n%nOpen your DAW and look for it among the audio effects, under Blackpanda. If it does not show up, rescan your plugins.%n%nThe first time you open it, a short tour (in Spanish) shows you around.
es.OpenQuick=Abrir la Guía rápida
en.OpenQuick=Open the quick guide

[Types]
Name: "full"; Description: "{cm:TypeFull}"
Name: "custom"; Description: "{cm:TypeCustom}"; Flags: iscustom

[Components]
Name: "vst3"; Description: "{cm:CompVst3}"; Types: full custom
Name: "clap"; Description: "{cm:CompClap}"; Types: full
Name: "programa"; Description: "{cm:CompApp}"; Types: full
Name: "manual"; Description: "{cm:CompManual}"; Types: full

[InstallDelete]
; la versión anterior, ya copiada en copia_anterior; también una copia suelta en la raíz de VST3
Type: filesandordirs; Name: "{code:Comun}\VST3\Blackpanda\BeatShuffler.vst3"; Components: vst3
Type: filesandordirs; Name: "{code:Comun}\VST3\BeatShuffler.vst3"; Components: vst3
Type: files; Name: "{code:Comun}\CLAP\Blackpanda\BeatShuffler.clap"; Components: clap
Type: filesandordirs; Name: "{code:Comun}\CLAP\Blackpanda\BeatShuffler.resources"; Components: clap

[Files]
Source: "{#Origen}\VST3\BeatShuffler.vst3\*"; DestDir: "{code:Comun}\VST3\Blackpanda\BeatShuffler.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Origen}\CLAP\BeatShuffler.clap"; DestDir: "{code:Comun}\CLAP\Blackpanda"; Components: clap; Flags: ignoreversion
; las redes y los sonidos son los mismos en los tres: el instalador lleva una sola copia
Source: "{#Origen}\CLAP\BeatShuffler.resources\*"; DestDir: "{code:Comun}\VST3\Blackpanda\BeatShuffler.vst3\Contents\Resources"; Components: vst3; Flags: ignoreversion
Source: "{#Origen}\Standalone\BeatShuffler.exe"; DestDir: "{app}"; Components: programa; Flags: ignoreversion
Source: "{#Origen}\CLAP\BeatShuffler.resources\*"; DestDir: "{app}\BeatShuffler.resources"; Components: programa; Flags: ignoreversion
; un .clap de Windows es un archivo suelto: sus redes y sonidos van en la carpeta de al lado
Source: "{#Origen}\CLAP\BeatShuffler.resources\*"; DestDir: "{code:Comun}\CLAP\Blackpanda\BeatShuffler.resources"; Components: clap; Flags: ignoreversion
Source: "{#Origen}\Manual\*.pdf"; DestDir: "{app}\Manual"; Components: manual; Flags: ignoreversion
Source: "{#Origen}\licencia.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "beatshuffler.ico"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\BeatShuffler"; Filename: "{app}\BeatShuffler.exe"; Components: programa; Check: not EnPrueba
Name: "{group}\BeatShuffler · Guía rápida"; Filename: "{app}\Manual\BeatShuffler-Guia-rapida.pdf"; Components: manual; Check: not EnPrueba
Name: "{group}\BeatShuffler · Guía completa"; Filename: "{app}\Manual\BeatShuffler-Guia-completa.pdf"; Components: manual; Check: not EnPrueba
Name: "{group}\{cm:UninstallProgram,BeatShuffler}"; Filename: "{uninstallexe}"; IconFilename: "{app}\beatshuffler.ico"; Check: not EnPrueba

[Run]
Filename: "{app}\BeatShuffler.exe"; Description: "{cm:OpenApp}"; Components: programa; Flags: postinstall nowait skipifsilent unchecked
Filename: "{app}\Manual\BeatShuffler-Guia-rapida.pdf"; Description: "{cm:OpenQuick}"; Components: manual; Flags: postinstall shellexec nowait skipifsilent unchecked

[UninstallDelete]
Type: dirifempty; Name: "{code:Comun}\VST3\Blackpanda"
Type: dirifempty; Name: "{code:Comun}\CLAP\Blackpanda"

[Code]
function EnPrueba(): Boolean;
begin
  Result := ExpandConstant('{param:PRUEBA|}') <> '';
end;

function Comun(Param: String): String;
begin
  Result := ExpandConstant('{param:PRUEBA|}');
  if Result = '' then Result := ExpandConstant('{commoncf64}');
end;

function LiveRunning(): Boolean;
var Code: Integer;
begin
  Result := Exec(ExpandConstant('{cmd}'), '/c tasklist /NH | findstr /I /B "Ableton BeatShuffler.exe" >nul', '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
end;

function WaitForLive(): Boolean;
begin
  Result := True;
  while LiveRunning() do
    if SuppressibleMsgBox(CustomMessage('CloseLive'), mbError, MB_RETRYCANCEL, IDCANCEL) = IDCANCEL then
    begin
      Result := False;
      Exit;
    end;
end;

function InitializeSetup(): Boolean;
begin
  if EnPrueba() then begin Result := True; Exit; end;
  if not IsAdmin() then
  begin
    SuppressibleMsgBox(CustomMessage('NeedAdmin'), mbError, MB_OK, IDOK);
    Result := False;
    Exit;
  end;
  Result := WaitForLive();
end;

function InitializeUninstall(): Boolean;
begin
  Result := (not IsAdmin()) or WaitForLive();
end;

function CopyBundle(Source, Dest: String): Boolean;
var Code: Integer;
begin
  { robocopy: de 0 a 7 es correcto }
  Result := Exec(ExpandConstant('{sys}\robocopy.exe'), '"' + Source + '" "' + Dest + '" /E /NFL /NDL /NJH /NJS /NP /R:2 /W:1', '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code < 8);
end;

{ Antes de quitar nada: una copia de lo instalado. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
var Folder, Installed, Old, Clap: String; Ok: Boolean;
begin
  Result := '';
  Ok := True;
  Folder := ExpandConstant('{localappdata}\Blackpanda\BeatShuffler\copia_anterior');
  if EnPrueba() then Folder := Comun('') + '\copia_anterior';
  Installed := Comun('') + '\VST3\Blackpanda\BeatShuffler.vst3';
  Old := Comun('') + '\VST3\BeatShuffler.vst3';
  Clap := Comun('') + '\CLAP\Blackpanda\BeatShuffler.clap';
  if not (DirExists(Installed) or DirExists(Old) or FileExists(Clap)) then Exit;
  DelTree(Folder, True, True, True);
  ForceDirectories(Folder);
  if DirExists(Installed) then Ok := CopyBundle(Installed, Folder + '\BeatShuffler.vst3')
  else if DirExists(Old) then Ok := CopyBundle(Old, Folder + '\BeatShuffler.vst3');
  if FileExists(Clap) then
    Ok := FileCopy(Clap, Folder + '\BeatShuffler.clap', False) and CopyBundle(ExtractFilePath(Clap) + 'BeatShuffler.resources', Folder + '\BeatShuffler.resources') and Ok;
  if not Ok then Result := CustomMessage('BackupFailed');
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID <> wpFinished then Exit;
  WizardForm.FinishedLabel.Caption := CustomMessage('Done');
  if WizardIsComponentSelected('masterlink') then
    WizardForm.FinishedLabel.Caption := WizardForm.FinishedLabel.Caption + CustomMessage('DoneMasterLink');
end;

#define MasterLink Origen + "\MASTER LINK"
#include "..\master_link\masterlink.iss"
