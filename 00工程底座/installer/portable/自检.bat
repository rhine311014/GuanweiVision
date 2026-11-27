@echo off
rem 20261127 ZJH 自检：HALCON 运行时和许可、字符识别字库、深度学习、海康相机运行库在不在（拷到新机器上先跑它）
chcp 65001 >nul
cd /d "%~dp0"
gw-cli.exe check
set nCode=%errorlevel%
echo.
if "%nCode%"=="0" (
    echo 结果：HALCON 能用。上面写“读不到”“用不了”的那几样，用到再按提示补装。
) else (
    echo 结果：HALCON 用不了，检测工具不能用。照上面写的原因处理后再跑一遍。
)
echo.
pause
