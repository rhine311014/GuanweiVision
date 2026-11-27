@echo off
rem 20261127 ZJH 删掉“设成开机自动打开.bat”放在启动文件夹里的那个快捷方式
chcp 65001 >nul
powershell -NoProfile -Command "$p=(Join-Path ([Environment]::GetFolderPath('Startup')) 'Guanwei.lnk'); if (Test-Path $p) { Remove-Item $p; exit 0 } else { exit 2 }"
if errorlevel 2 (
    echo 本来就没设开机自动打开。
) else (
    echo 取消了：这个 Windows 账号登录后观微不再自己打开。
)
pause
