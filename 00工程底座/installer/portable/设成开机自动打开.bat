@echo off
rem 20261127 ZJH 在当前这个 Windows 账号的“启动”文件夹里放一个指到 guanwei.exe 的快捷方式：这个账号一登录观微就自己打开
rem 不改注册表、不要管理员权限；换了软件文件夹的位置要重新跑一遍
chcp 65001 >nul
cd /d "%~dp0"
if not exist "%~dp0guanwei.exe" (
    echo 这个文件夹里没有 guanwei.exe，没设。
    pause
    exit /b 1
)
set "GW_HERE=%~dp0"
powershell -NoProfile -Command "$s=(New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path ([Environment]::GetFolderPath('Startup')) 'Guanwei.lnk')); $s.TargetPath=(Join-Path $env:GW_HERE 'guanwei.exe'); $s.WorkingDirectory=$env:GW_HERE; $s.Save()"
if errorlevel 1 (
    echo 没设成：快捷方式建不了。
    pause
    exit /b 1
)
echo 设好了：这个 Windows 账号登录后观微自己打开。
echo 方案里再勾上“开机后自动开始生产”，断电来电后就能自己接着等 PLC。
echo 要取消，运行“取消开机自动打开.bat”。
pause
