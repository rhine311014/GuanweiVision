#!/usr/bin/env bash
# 20261124 ZJH 打安装包（docs/08 第 2 节）：编 Release → 把程序、Qt 库、VC 运行库拷到暂存目录 → ISCC 编成
# 观微安装_<版本>.exe。输出放在仓库同级的 <仓库目录名>-build/installer/（仓库只留源码）。
# 用法: bash 00工程底座/installer/build_installer.sh [--stage-only]
#   --stage-only  只拷暂存目录、不编安装包（没装 Inno Setup 时也能检查要装哪些文件）
# 环境变量: Qt6_DIR（找 windeployqt）、ISCC（ISCC.exe 路径，不给就在 Inno Setup 6 的缺省目录找）
#   GW_BUNDLE_HALCON（可选）：HALCON 26.05 的 bin/x64-win64 目录。给了就把 halcon.dll、halconcpp.dll 一起装进程序目录，
#   安装包名后面加“_带HALCON”。只给已经跟 MVTec / 代理确认过能这样用的机器（例如用户 2026-11-25 拿开发版到自己的
#   工控机上测试）；正式卖给客户的包不给，客户自己装 HALCON 运行时和许可。许可文件、海康的东西任何时候都不进包
#   GW_BUNDLE_PROJECT（可选）：调好的方案目录。给了就装进 <程序目录>\projects\<目录名>（机器上已有同名方案
#   不装），机器上还没记上次的方案时记成它，打开观微就是这个方案；安装包名加“_带方案”
set -euo pipefail

strRoot="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"  # 20261124 ZJH 仓库根
# 20261127 ZJH 和 CMakePresets 的 ${sourceDirName}-build 一致：原来写死 GuanweiVision-build，在别的目录名（工作区、克隆）里
# 打包会去拿主目录那份旧程序
strBuild="$(cd "$strRoot/.." && pwd)/$(basename "$strRoot")-build"  # 20261124 ZJH 编译输出（仓库外）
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

# 20261126 ZJH ONNX Runtime（待确认 317）：编译时拷到程序旁边的 onnxruntime.dll、onnxruntime_providers_shared.dll、
# onnxruntime_providers_cuda.dll 一起装（程序目录比 System32 里 Windows 自带的旧版先找到）；不带许可文件、TensorRT provider。
# CUDA provider 要 CUDA 12、cuDNN 9，包里不带（几个 GB），工控机没装时「设备」自动退 CPU、选 GPU 明确报
listOrtDlls=(onnxruntime.dll onnxruntime_providers_shared.dll onnxruntime_providers_cuda.dll)

# 20261124 ZJH 1. 编 Release（只要主程序和命令行）
(cd "$strRoot" && cmake --build --preset release --target guanwei gw-cli)

# 20261124 ZJH 2. 暂存：清空重拷，只放要装的东西
rm -rf "$strStage"
mkdir -p "$strStage"
cp "$strBin/guanwei.exe" "$strBin/gw-cli.exe" "$strStage/"
for strDll in "${listOrtDlls[@]}"; do
    if [[ -f "$strBin/$strDll" ]]; then
        cp "$strBin/$strDll" "$strStage/"
    fi
done
if [[ -f "$strStage/onnxruntime.dll" ]]; then
    echo "带上 ONNX Runtime：$(ls "$strStage" | grep -c '^onnxruntime') 个 DLL"
else
    echo "没编进 ONNX Runtime：ONNX 模型包用不了"
fi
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
# 20261125 ZJH 要带 HALCON 时只拷观微用到的两个 DLL（halconcpp.dll 再加载 halcon.dll，别的依赖都是系统库；
# 用 dumpbin 看过、在只有系统 PATH、没有 HALCONROOT 的环境里跑通过），不拷整个 4.7 GB 的 bin
bHalcon=0
if [[ -n "${GW_BUNDLE_HALCON:-}" ]]; then
    strHalconBin="$(cygpath -u "$GW_BUNDLE_HALCON")"
    for strDll in halcon.dll halconcpp.dll; do
        [[ -f "$strHalconBin/$strDll" ]] || { echo "GW_BUNDLE_HALCON 下找不到 $strDll：$strHalconBin" >&2; exit 1; }
        cp "$strHalconBin/$strDll" "$strStage/"
    done
    # 20261127 ZJH 用户 2026-11-27 定：字库和深度学习库也放进去。
    #   程序旁边：halcondl.dll（HALCON 深度学习）、libiomp5md.dll（它要的 OpenMP 运行库）——有这两个，hdl 模型包能在 CPU 上跑；
    #   <程序目录>/halcon/ocr：自带字库（34 MB，全带）；<程序目录>/halcon/dl：Deep OCR 的四个预训练模型（88 MB），
    #   「AI 找线」的通用边缘模型 pretrained_dl_edge_extractor.hdl（42 MB）、「AI 匹配」要的 pretrained_dl_classifier_resnet50.hdl（91 MB）。
    #   20261128 ZJH <程序目录>/halcon/calib：标定板描述文件（.cpd / .descr，不到 1 MB）——「HALCON 标定板」、镜头畸变标定按名字去这里找，
    #   没有的话没装 HALCON 的机器上这两样都用不了。
    #   没装 HALCON 的机器上程序会把 HALCONROOT 指到 <程序目录>/halcon（见 HalconRoot.cpp）。
    # 不带的：dl 目录里其余的预训练模型（训练用，1.3 GB）、thirdparty 下的 CUDA 和 OpenVINO（4 GB，用显卡跑 HALCON 模型才要）
    strHalconRoot="$(cd "$strHalconBin/../.." && pwd)"  # 20261127 ZJH HALCON 的安装目录（bin/x64-win64 往上两层）
    for strDll in halcondl.dll libiomp5md.dll; do
        [[ -f "$strHalconBin/$strDll" ]] || { echo "GW_BUNDLE_HALCON 下找不到 $strDll：$strHalconBin" >&2; exit 1; }
        cp "$strHalconBin/$strDll" "$strStage/"
    done
    [[ -d "$strHalconRoot/ocr" ]] || { echo "找不到 HALCON 的字库目录：$strHalconRoot/ocr" >&2; exit 1; }
    [[ -d "$strHalconRoot/calib" ]] || { echo "找不到 HALCON 的标定板描述文件目录：$strHalconRoot/calib" >&2; exit 1; }
    mkdir -p "$strStage/halcon/ocr" "$strStage/halcon/dl" "$strStage/halcon/calib"
    cp "$strHalconRoot/ocr"/* "$strStage/halcon/ocr/"
    cp "$strHalconRoot/calib"/*.cpd "$strHalconRoot/calib"/*.descr "$strStage/halcon/calib/"
    cp "$strHalconRoot/dl"/pretrained_deep_ocr_*.hdl "$strStage/halcon/dl/"
    # 20261127 ZJH 「AI 找线」「AI 匹配」各要一个 HALCON 自带的模型（docs/19，待确认 A9）
    for strModel in pretrained_dl_edge_extractor.hdl pretrained_dl_classifier_resnet50.hdl; do
        [[ -f "$strHalconRoot/dl/$strModel" ]] || { echo "HALCON 的 dl 目录下找不到 $strModel：$strHalconRoot/dl" >&2; exit 1; }
        cp "$strHalconRoot/dl/$strModel" "$strStage/halcon/dl/"
    done
    bHalcon=1
    echo "带上 HALCON：$strHalconBin（halcon.dll、halconcpp.dll、halcondl.dll、libiomp5md.dll，字库 $(ls "$strStage/halcon/ocr" | wc -l) 个文件，标定板描述文件 $(ls "$strStage/halcon/calib" | wc -l) 个，dl 下的模型 $(ls "$strStage/halcon/dl" | wc -l) 个）"
fi
# 20261125 ZJH 带不带 HALCON，许可文件、海康的东西都不能进包
if find "$strStage" -type f | grep -iE '/[^/]*(license|\.lic$|\.dat$)|mvcameracontrol' >/dev/null; then
    echo "暂存目录里混进了许可文件或海康的东西，停下" >&2
    exit 1
fi
# 20261125 ZJH 自检一遍拷好的程序：带 HALCON 时 HALCON 必须能用（只给系统 PATH，看包里的 DLL 自己够不够）
if [[ $bHalcon -eq 1 ]]; then
    # 20261126 ZJH 数据根缺省是程序目录：gw-cli 的崩溃记录目录会建在暂存目录的 logs，跑完（成不成都）删掉，不能进包
    strCheck="$(cd "$strStage" && env -i SYSTEMROOT="${SYSTEMROOT:-C:\WINDOWS}" PATH='/c/WINDOWS/system32:/c/WINDOWS' \
                ./gw-cli.exe check 2>&1)" ||
        { rm -rf "$strStage/logs"; echo "包里的 HALCON 用不了：" >&2; echo "$strCheck" >&2; exit 1; }
    rm -rf "$strStage/logs"
    echo "$strCheck"
    # 20261127 ZJH 带进去的字库、深度学习库、Deep OCR 模型也要真的能用（同样是只有系统 PATH、没有 HALCONROOT 的环境）
    for strNeed in "字符识别自带字库：在" "HALCON 深度学习：CPU 能跑" "Deep OCR 预训练模型：在" \
                   "AI 找线的边缘模型：在" "AI 匹配的模型：在"; do
        grep -qF "$strNeed" <<<"$strCheck" || { echo "包里带了却用不了，自检里没有“$strNeed”" >&2; exit 1; }
    done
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
listDefs=("/DAppVersion=$strVersion" "/DStageDir=$(cygpath -w "$strStage")")
strSuffix=""
[[ $bHalcon -eq 1 ]] && { listDefs+=("/DWithHalcon=1"); strSuffix="_带HALCON"; }  # 20261125 ZJH 包名、最后一页的话不一样
# 20261125 ZJH GW_BUNDLE_PROJECT（可选）：调好的方案目录，装进数据根的 projects\ 并记成上次的方案（打开观微就是它）
if [[ -n "${GW_BUNDLE_PROJECT:-}" ]]; then
    strProject="$(cygpath -u "$GW_BUNDLE_PROJECT")"
    [[ -f "$strProject/project.json" ]] || { echo "GW_BUNDLE_PROJECT 不是方案目录（没有 project.json）：$strProject" >&2; exit 1; }
    if find "$strProject" -type f | grep -iE '/[^/]*(license|\.lic$|\.dat$)' >/dev/null; then
        echo "方案目录里有许可文件，停下" >&2
        exit 1
    fi
    listDefs+=("/DProjectDir=$(cygpath -w "$strProject")")
    strSuffix="${strSuffix}_带方案"
    echo "带上方案：$strProject"
fi
MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*' "$strIscc" /Q "${listDefs[@]}" "/O$(cygpath -w "$strOut")" \
    "$(cygpath -w "$strRoot/00工程底座/installer/guanwei.iss")"
echo "安装包：$strOut/观微安装_$strVersion$strSuffix.exe"
