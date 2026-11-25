#!/usr/bin/env bash
# 20261124 ZJH 打安装包（docs/08 第 2 节）：编 Release → 把程序、Qt 库、VC 运行库拷到暂存目录 → ISCC 编成
# 观微安装_<版本>.exe。输出放在仓库同级的 GuanweiVision-build/installer/（仓库只留源码）。
# 用法: bash 00工程底座/installer/build_installer.sh [--stage-only]
#   --stage-only  只拷暂存目录、不编安装包（没装 Inno Setup 时也能检查要装哪些文件）
# 环境变量: Qt6_DIR（找 windeployqt）、ISCC（ISCC.exe 路径，不给就在 Inno Setup 6 的缺省目录找）
set -euo pipefail

strRoot="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"  # 20261124 ZJH 仓库根
strBuild="$(cd "$strRoot/.." && pwd)/GuanweiVision-build"      # 20261124 ZJH 编译输出（仓库外）
strBin="$strBuild/msvc/bin/Release"                              # 20261124 ZJH Release 程序
strOut="$strBuild/installer"                                     # 20261124 ZJH 安装包输出
strStage="$strOut/stage"                                         # 20261124 ZJH 暂存目录
bStageOnly=0
[[ "${1:-}" == "--stage-only" ]] && bStageOnly=1

# 20261124 ZJH 版本号：CMakeLists 里 project(Guanwei VERSION x.y.z
strVersion="$(grep -oE 'project\(Guanwei VERSION [0-9.]+' "$strRoot/CMakeLists.txt" | awk '{print $3}')"
[[ -n "$strVersion" ]] || { echo "CMakeLists.txt 里找不到版本号" >&2; exit 1; }
echo "观微 $strVersion"

# 20261124 ZJH Qt：Qt6_DIR 指到 .../lib/cmake/Qt6，windeployqt 在 .../bin
: "${Qt6_DIR:?要设 Qt6_DIR（例如 E:/DevelopmentTools/QT/6.12.0/msvc2022_64/lib/cmake/Qt6）}"
strQtBin="$(cd "$Qt6_DIR/../../../bin" && pwd)"
[[ -x "$strQtBin/windeployqt.exe" ]] || { echo "找不到 $strQtBin/windeployqt.exe" >&2; exit 1; }

# 20261124 ZJH 1. 编 Release（只要主程序和命令行）
(cd "$strRoot" && cmake --build --preset release --target guanwei gw-cli)

# 20261124 ZJH 2. 暂存：清空重拷，只放要装的东西
rm -rf "$strStage"
mkdir -p "$strStage"
cp "$strBin/guanwei.exe" "$strBin/gw-cli.exe" "$strStage/"
# 20261124 ZJH Qt 库和插件；不要网络、PDF、SVG、别的数据库驱动等用不到的（记录库只用 SQLite）
"$strQtBin/windeployqt.exe" --release --no-translations --no-compiler-runtime --no-system-d3d-compiler \
    --no-system-dxc-compiler --no-opengl-sw --skip-plugin-types tls,networkinformation,generic,iconengines \
    --exclude-plugins qpdf,qsvg,qgif,qico,qsqlibase,qsqlmimer,qsqloci,qsqlodbc,qsqlpsql --verbose 0 \
    "$strStage/guanwei.exe" "$strStage/gw-cli.exe"
# 20261124 ZJH VC 运行库安装包：从本机 Visual Studio 的 VC/Redist/MSVC 里取版本最新的 vc_redist.x64.exe
strVsw="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
strVs=""
[[ -x "$strVsw" ]] && strVs="$("$strVsw" -latest -prerelease -products '*' -property installationPath | tr -d '\r')"
strRedist=""
if [[ -n "$strVs" ]]; then
    strRedist="$(find "$(cygpath -u "$strVs")/VC/Redist/MSVC" -maxdepth 2 -iname vc_redist.x64.exe 2>/dev/null \
                 | grep -E '/MSVC/[0-9.]+/vc_redist' | sort -V | tail -1)"
fi
[[ -n "$strRedist" ]] || { echo "找不到 vc_redist.x64.exe（要装 Visual Studio 的 C++ 运行库组件）" >&2; exit 1; }
cp "$strRedist" "$strStage/vc_redist.x64.exe"
echo "VC 运行库：$strRedist"
# 20261124 ZJH 操作卡（有就带上）
if [[ -d "$strRoot/docs/操作卡" ]]; then
    mkdir -p "$strStage/操作卡"
    cp -r "$strRoot/docs/操作卡/." "$strStage/操作卡/"
fi
# 20261124 ZJH 暂存里不能有 HALCON、海康的东西和许可（客户自己装）
if ls "$strStage" | grep -iE '^(halcon|mvcameracontrol)|license' >/dev/null; then
    echo "暂存目录里混进了 HALCON / 海康 / 许可文件，停下" >&2
    exit 1
fi
echo "暂存好了：$strStage（$(find "$strStage" -type f | wc -l) 个文件，$(du -sh "$strStage" | cut -f1)）"
[[ $bStageOnly -eq 1 ]] && exit 0

# 20261124 ZJH 3. 编安装包
strIscc="${ISCC:-}"
if [[ -z "$strIscc" ]]; then
    for strTry in "/c/Program Files (x86)/Inno Setup 6/ISCC.exe" "/c/Program Files/Inno Setup 6/ISCC.exe" \
                  "$LOCALAPPDATA/Programs/Inno Setup 6/ISCC.exe"; do
        [[ -x "$strTry" ]] && { strIscc="$strTry"; break; }
    done
fi
if [[ -z "$strIscc" ]]; then
    echo "没装 Inno Setup 6（https://jrsoftware.org/isdl.php），装好后再跑；或用 ISCC=<ISCC.exe 路径> 指定" >&2
    exit 1
fi
# 20261125 ZJH Git Bash 会把 /Q、/D…、/O… 当路径改写（ISCC 报“只能给一个脚本文件名”）：这一条关掉改写
MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*' "$strIscc" /Q "/DAppVersion=$strVersion" "/DStageDir=$(cygpath -w "$strStage")" "/O$(cygpath -w "$strOut")" \
    "$(cygpath -w "$strRoot/00工程底座/installer/guanwei.iss")"
echo "安装包：$strOut/观微安装_$strVersion.exe"
