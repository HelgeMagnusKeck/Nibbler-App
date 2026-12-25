; Inno Setup script for Nibbler.
;
; Build the application in Release first (into build-release at the
; repository root), then compile this:
;
;     iscc /DArch=arm64 setup.iss
;
; Installer.cmd beside this file does both steps, build and compile, from
; a double-click. The setup program lands in Output\ next to this file.
;
; Any other tree can be packed with /DSourcesFolder=<tree>\ . Arch is the
; architecture that tree was built for, arm64 (the default) or x64: it goes
; into the setup's name, and decides on which Windows it installs.
;
; The version is not written here: Nibbler.exe carries a VERSIONINFO
; resource (packaging\windows\Nibbler.rc.in, filled in by CMake from
; project(Nibbler VERSION ...)) and GetVersionNumbersString reads it back off
; the binary, so the two cannot drift apart.
;
; Each installs on its own Windows only: the ARM64 program does not start
; on x64, and the x64 one would on Windows on ARM, emulated, but offers
; only the server for x64, which does not run there.
;
; What ships is what the build leaves next to the binary. Beyond Windows,
; Nibbler.exe needs only the C++ runtime it was built with, which a Release
; build copies next to it as well (CMakeLists.txt) -- rather than the
; redistributable's installer, which is many times the size of the same
; files and, while another program has the old ones open, replaces them only
; at the next restart.

#ifndef SourcesFolder
  #define SourcesFolder "..\..\build-release\"
#endif
#ifndef Arch
  #define Arch "arm64"
#endif
; x64os, not x64compatible, which Windows on ARM is too.
#if Arch == "arm64"
  #define ArchAllowed "arm64"
#elif Arch == "x64"
  #define ArchAllowed "x64os"
#else
  #error Arch is arm64 or x64.
#endif

#define AppFileName   "Nibbler.exe"
#define MyAppName     "Nibbler"
#define MyAppVer      GetVersionNumbersString(SourcesFolder + AppFileName)
#define PublisherName "Helge Keck"
#define PublisherURL  "https://github.com/HelgeMagnusKeck/Nibbler-App"

[Setup]
; Nibbler's own identity in Apps & features and for updates: a later
; setup with the same AppId installs over this one. A literal brace is
; written {{ here. Never change it, or an update installs beside the
; earlier version instead of replacing it.
AppId={{FCDF29C8-ACC2-4534-B1F8-81390E9BDBB3}
; The processor in the name, as each download is for one only: the
; application's update looks for its own by it (src/app/AppUpdater.cpp).
OutputBaseFilename=Nibbler-{#MyAppVer}-{#Arch}
AppName={#MyAppName}
AppVerName={#MyAppName} {#MyAppVer}
AppVersion={#MyAppVer}
AppPublisher={#PublisherName}
AppPublisherURL={#PublisherURL}
AppSupportURL={#PublisherURL}
AppUpdatesURL=
AppCopyright=Copyright (C) {#PublisherName}
PrivilegesRequired=admin
Uninstallable=yes
DirExistsWarning=no
; Not AlwaysUsePersonalGroup: this installs machine-wide as admin, and a
; per-user Start Menu group in admin mode lands in whichever profile
; happened to run the installer. {group} then resolves to the common
; Start Menu, which is what is wanted.
Compression=bzip
SolidCompression=no
DisableDirPage=yes
DisableFinishedPage=yes
DisableProgramGroupPage=yes
DisableReadyMemo=yes
DisableReadyPage=yes
DisableStartupPrompt=yes
DisableWelcomePage=yes
UninstallDisplayIcon={app}\{#AppFileName}
; The application's own icon on the setup program too.
SetupIconFile=..\..\packaging\windows\Nibbler.ico
; Tells Explorer to refresh what it knows of icons once Setup (or the
; uninstaller) is done: without it an update that changes the icon goes on
; showing the old one, cached against the same path, on the taskbar and
; in the Start menu.
ChangesAssociations=yes
DefaultGroupName={#MyAppName}
; {autopf} rather than {pf}, together with the two lines below: this
; build is 64-bit only, and {pf} without them would land it in
; Program Files (x86).
DefaultDirName={autopf}\{#MyAppName}
ArchitecturesAllowed={#ArchAllowed}
ArchitecturesInstallIn64BitMode={#ArchAllowed}
; Windows 10 and later: the Universal CRT beneath the runtime shipped
; below is part of Windows from 10 on. An older system is told so rather
; than given a program that does not start.
MinVersion=10.0
; Inno's default, written out as the application's own update rests on
; it: the Restart Manager closes the programs that hold a file this
; installs. That is Nibbler.exe -- the application, which takes the
; Restart Manager's request as Quit -- and nothing else: the server,
; nibbler.exe, runs from %LOCALAPPDATA%\Nibbler\bin, holds none of
; these files, and runs on through an update. The update
; (src/app/AppUpdater.cpp) starts this silent with /CLOSEAPPLICATIONS
; /NORESTARTAPPLICATIONS /RESTARTAPP=1, and [Run] below starts the new
; version.
CloseApplications=yes

; English only, as the application is.
[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Files]
; The application
Source: "{#SourcesFolder}{#AppFileName}"; DestDir: "{app}"; Flags: ignoreversion

; Its license and the notices the libraries in third_party ask for
; (FreeType's FTL wants the credit in the product's documentation).
Source: "..\..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\..\THIRD-PARTY-NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion

; The C++ runtime it was built with, which the build puts next to
; it: the toolset's MSVCP140, VCRUNTIME140 and the rest of their set. In
; {app} the loader takes them before System32's, and nothing else on the
; machine sees them. VCRUNTIME140 by name: VCRUNTIME140_1 is x64's
; exception handling, in the ARM64 set an x64 binary for emulated
; processes, which the build leaves out.
Source: "{#SourcesFolder}msvcp140*.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourcesFolder}vcruntime140.dll"; DestDir: "{app}"; Flags: ignoreversion
#if Arch == "x64"
Source: "{#SourcesFolder}vcruntime140_1.dll"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "{#SourcesFolder}concrt140.dll"; DestDir: "{app}"; Flags: ignoreversion

[Tasks]
Name: StartAfterInstall; Description: Start {#MyAppName} after install
Name: DesktopIcon; Description: Create a Desktop Shortcut

[Icons]
; WorkingDir is tidiness, not something the application should rest on:
; anything it ships beside Nibbler.exe is to be found from the executable's
; own path (GetModuleFileNameW), not the current directory.
Name: "{commondesktop}\{#MyAppName}"; Filename: "{app}\{#AppFileName}"; WorkingDir: "{app}"; Tasks: DesktopIcon
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#AppFileName}"; WorkingDir: "{app}"

[Run]
Filename: "{app}\{#AppFileName}"; WorkingDir: "{app}"; Description: "Launch {#MyAppName}"; \
    Flags: postinstall runasoriginaluser skipifsilent nowait; Tasks: StartAfterInstall
; The application's own update: it starts this installer silent, and not
; elevated, with /RESTARTAPP=1. The installer asks Windows for an
; administrator itself, closes the application (CloseApplications above),
; and here, once the files are in place, starts the new version as the
; user who clicked Update -- runasoriginaluser, not as the administrator
; the installer runs as -- with --updated, which brings its window up on
; Home. Not postinstall: a silent setup runs these entries itself.
Filename: "{app}\{#AppFileName}"; Parameters: "--updated"; WorkingDir: "{app}"; \
    Flags: nowait runasoriginaluser; Check: RestartAppRequested

[Code]
// Whether the installer was started with /RESTARTAPP=1: by the
// application's update, which it has closed and is to start again.
function RestartAppRequested: Boolean;
begin
  Result := ExpandConstant('{param:RESTARTAPP|0}') = '1';
end;
