; 20261124 ZJH 观微安装包（docs/08 第 2 节）：Inno Setup 6 脚本，由 00工程底座/installer/build_installer.sh 调 ISCC 编译
; 装程序、Qt 库、VC 运行库；不带 HALCON 许可和海康 MVS（客户自己装），装完跑 gw-cli check 把自检结果列在最后一页
; 20261125 ZJH /DWithHalcon=1 时暂存目录里另有 halcon.dll、halconcpp.dll（build_installer.sh 的 GW_BUNDLE_HALCON）
; 数据根 %ProgramData%\Guanwei（记录、图是客户的）卸载时不删
; 20261126 ZJH 方案在程序目录 projects 下（用户 2026-11-26：方案跟着软件文件夹走），卸载不删
; 编译时要给：/DAppVersion=2026.11.1 /DStageDir=<拷好的程序目录>，输出目录用 /O<目录>

#ifndef AppVersion
  #error 要用 /DAppVersion=<版本> 编译（build_installer.sh 会给）
#endif
#ifndef StageDir
  #error 要用 /DStageDir=<拷好的程序目录> 编译（build_installer.sh 会给）
#endif

[Setup]
AppId={{6B1F3C2A-5D47-4E8B-9A0C-3F2E7D9B1C55}
AppName=观微
AppVersion={#AppVersion}
AppVerName=观微 {#AppVersion}
AppPublisher=观微
; 20261126 ZJH 装到 C:\Guanwei（不进 Program Files）：程序目录要能写方案和 app-state.json，普通账号也要能写
DefaultDirName={sd}\Guanwei
DefaultGroupName=观微
DisableProgramGroupPage=yes
; 20261124 ZJH 64 位程序；装、卸都要管理员权限
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
; 20261125 ZJH /DWithHalcon=1：程序目录里带了 halcon.dll、halconcpp.dll（只给确认过能这样用的机器），包名加“_带HALCON”
; 20261125 ZJH /DProjectDir=<方案目录>：带了调好的方案，包名再加“_带方案”
#define NameSuffix ""
#ifdef WithHalcon
  #define NameSuffix NameSuffix + "_带HALCON"
#endif
#ifdef ProjectDir
  #define NameSuffix NameSuffix + "_带方案"
#endif
OutputBaseFilename=观微安装_{#AppVersion}{#NameSuffix}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=观微 {#AppVersion}
UninstallDisplayIcon={app}\guanwei.exe
; 20261124 ZJH 程序在跑时先让它关（生产中的机台由人先停止）
CloseApplications=yes

[Languages]
; 20261124 ZJH 有简体中文语言文件就用，没有退回英文界面（文字说明仍是中文）
#if FileExists(AddBackslash(CompilerPath) + "Languages\ChineseSimplified.isl")
Name: "chs"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
#else
Name: "en"; MessagesFile: "compiler:Default.isl"
#endif

[Tasks]
Name: "autostart"; Description: "开机自动打开观微（现场没人盯时断电来电自己起来）"
Name: "restart"; Description: "观微崩了自己重开（开起来不到 1 分钟就崩的不重开）"
Name: "desktopicon"; Description: "桌面上放一个观微的图标"
; 20261124 ZJH 管理员忘了口令：重装时勾这个，清掉用户文件（权限回到“还没建管理员”）；只有已经建过用户时才显示
Name: "clearusers"; Description: "清掉用户和口令（管理员忘了口令时用；方案、记录、图不动）"; Flags: unchecked; Check: UsersFileExists

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "vc_redist.x64.exe"
Source: "{#StageDir}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall skipifsourcedoesntexist
#ifdef ProjectDir
; 20261125 ZJH /DProjectDir=<方案目录>：现场测试包把调好的方案一起装进程序目录的 projects（用户 2026-11-25：装完打开没有方案）；
; 机器上已有同名方案就整个不装（现场改过的不能被盖掉），卸载也不删（方案是客户的）
#define ProjectName ExtractFileName(ProjectDir)
Source: "{#ProjectDir}\*"; DestDir: "{app}\projects\{#ProjectName}"; Flags: recursesubdirs createallsubdirs uninsneveruninstall; Check: ProjectMissing
#endif

[Dirs]
; 20261124 ZJH 数据根：所有用户可写（生产时程序要写记录、图、日志）；卸载时不删
Name: "{commonappdata}\Guanwei"; Permissions: users-modify; Flags: uninsneveruninstall
; 20261126 ZJH 程序目录：所有用户可写（要写 app-state.json）；方案目录卸载时不删（方案是客户的）
Name: "{app}"; Permissions: users-modify
Name: "{app}\projects"; Permissions: users-modify; Flags: uninsneveruninstall

[InstallDelete]
Type: files; Name: "{commonappdata}\Guanwei\users.json"; Tasks: clearusers
Type: files; Name: "{commonappdata}\Guanwei\users.json.bak"; Tasks: clearusers

[Registry]
; 20261124 ZJH 崩了自己重开：程序启动时读这个值（缺省开）
Root: HKLM; Subkey: "SOFTWARE\Guanwei"; ValueType: dword; ValueName: "RestartOnCrash"; ValueData: 1; Tasks: restart; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Guanwei"; ValueType: dword; ValueName: "RestartOnCrash"; ValueData: 0; Tasks: not restart; Flags: uninsdeletekey
; 20261124 ZJH 开机自动打开
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Guanwei"; ValueData: """{app}\guanwei.exe"""; Tasks: autostart; Flags: uninsdeletevalue
; 20261124 ZJH 重装时没勾：把以前装的删掉（没勾的任务 Inno 不会自己删）
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "Guanwei"; Tasks: not autostart; Flags: deletevalue

[Icons]
Name: "{group}\观微"; Filename: "{app}\guanwei.exe"
Name: "{group}\操作卡"; Filename: "{app}\操作卡"; Check: HasCards
Name: "{group}\卸载观微"; Filename: "{uninstallexe}"
Name: "{autodesktop}\观微"; Filename: "{app}\guanwei.exe"; Tasks: desktopicon

[Run]
; 20261124 ZJH VC 运行库（windeployqt 拷来的官方包），已装新版时它自己跳过
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "正在装 VC 运行库……"; Flags: waituntilterminated skipifdoesntexist
Filename: "{app}\guanwei.exe"; Description: "现在打开观微"; Flags: postinstall nowait skipifsilent unchecked

[Code]
var
  CheckText: String;  { 20261124 ZJH 装完的自检结果 }

{ 20261124 ZJH 带了操作卡才放开始菜单的“操作卡” }
function HasCards(): Boolean;
begin
  Result := DirExists(ExpandConstant('{app}\操作卡'));
end;

{ 20261124 ZJH 已经建过用户：才显示“清掉用户” }
function UsersFileExists(): Boolean;
begin
  Result := FileExists(ExpandConstant('{commonappdata}\Guanwei\users.json')) or
            FileExists(ExpandConstant('{commonappdata}\Guanwei\users.json.bak'));
end;

#ifdef ProjectDir
var
  ProjectExisted: Integer;  { 20261125 ZJH 装之前机器上有没有同名方案：0 还没看、1 没有（要装）、2 有（不装） }

{ 20261125 ZJH 同名方案不在才装（装的过程中会一个个文件问，所以第一次问时记下结果，后面不变） }
function ProjectMissing(): Boolean;
begin
  if ProjectExisted = 0 then
  begin
    if DirExists(ExpandConstant('{app}\projects\{#ProjectName}')) then
      ProjectExisted := 2
    else
      ProjectExisted := 1;
  end;
  Result := ProjectExisted = 1;
end;

{ 20261125 ZJH 机器上还没打开过方案（没有 app-state.json，或里面没记上次的方案）：记成带的这个方案，打开观微就是它 }
procedure RememberBundledProject();
var
  StateFile: String;
  Content: AnsiString;
  ProjectPath: String;
  Lines: TArrayOfString;
begin
  StateFile := ExpandConstant('{app}\app-state.json');  { 20261126 ZJH 跟着程序目录 }
  if FileExists(StateFile) and LoadStringFromFile(StateFile, Content) and (Pos('"lastProject"', Content) > 0) then
    exit;  { 20261125 ZJH 已经记了别的方案：不动 }
  ProjectPath := '{#ProjectName}';  { 20261126 ZJH 和观微自己写的一样：方案目录下的记相对路径，程序目录整个拷走照样打开 }
  SetArrayLength(Lines, 3);
  Lines[0] := '{';
  Lines[1] := '    "lastProject": "' + ProjectPath + '"';
  Lines[2] := '}';
  if not SaveStringsToUTF8FileWithoutBOM(StateFile, Lines, False) then
    Log('记不下上次的方案：' + StateFile);
end;
#endif

{ 20261124 ZJH 装完跑 gw-cli check：HALCON 运行时和许可、海康 MVS 在不在，结果列在最后一页 }
procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
  OutFile: String;
  Lines: TArrayOfString;
  i: Integer;
begin
  if CurStep = ssPostInstall then
  begin
#ifdef ProjectDir
    RememberBundledProject();  { 20261125 ZJH 打开观微就是带的方案 }
#endif
    OutFile := ExpandConstant('{tmp}\gw_check.txt');
    CheckText := '';
    if Exec(ExpandConstant('{app}\gw-cli.exe'), 'check --out "' + OutFile + '"', '', SW_HIDE,
            ewWaitUntilTerminated, ResultCode) and LoadStringsFromFile(OutFile, Lines) then
    begin
      for i := 0 to GetArrayLength(Lines) - 1 do
        CheckText := CheckText + Lines[i] + #13#10;
      if ResultCode <> 0 then
#ifdef WithHalcon
        { 20261125 ZJH 包里带了 HALCON 还用不了：多半是这台机器上的许可不认 }
        CheckText := CheckText + #13#10 +
          '包里带了 HALCON，还是用不了：把上面这句原因和 C:\ProgramData\Guanwei\logs 下最新的日志带回来。' + #13#10 +
          '用海康相机还要装海康 MVS（4.x，64 位）。';
#else
        CheckText := CheckText + #13#10 +
          'HALCON 用不了时检测工具不能用：要装 HALCON 26.05 运行时并放许可文件（找 MVTec 代理买运行许可）。' + #13#10 +
          '用海康相机还要装海康 MVS（4.x，64 位）。';
#endif
    end
    else
      CheckText := '自检没跑成（gw-cli.exe 打不开），装完打开观微看顶栏有没有红字。';
  end;
end;

{ 20261124 ZJH 最后一页写自检结果 }
procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpFinished) and (CheckText <> '') then
    WizardForm.FinishedLabel.Caption := '观微装好了。' + #13#10#13#10 + '本机自检：' + #13#10 + CheckText;
end;
