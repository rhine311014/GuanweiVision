#!/usr/bin/env bash
# 20261127 ZJH 打“拷过去就能用”的发布文件夹（用户 2026-11-27 定：以后不编安装包，现场直接拷 Release 文件夹）。
# 编译目录下的 bin/Release 里混着七十多个用例程序，不能直接拷；这里只挑现场要的，再补齐别的机器上没有的运行库，
# 最后逐个文件查依赖、在只有系统目录的环境里跑一遍自检，查不过就停。
# 输出：仓库同级的 <仓库目录名>-build/portable/观微_<版本>[_带HALCON][_带方案]/
# 用法: bash 00工程底座/installer/build_portable.sh
# 环境变量（和 build_installer.sh 一样）: Qt6_DIR；GW_BUNDLE_HALCON（可选，HALCON 26.05 的 bin/x64-win64 目录，
#   带 halcon.dll、halconcpp.dll、深度学习库、自带字库和 Deep OCR 模型，限于已经跟代理确认过能这样用的机器）；GW_BUNDLE_PROJECT（可选，调好的方案目录，
#   拷进 projects/<目录名>，打开观微在欢迎页上点它）
# 和安装包不一样的地方：
#   - VC 运行库不放安装程序（要管理员权限装），直接把那几个 DLL 放在程序旁边；
#   - 多带上位机接口库 gw_host.dll、头文件和 C# 封装；
#   - 多带几个小脚本：自检、设成开机自动打开、取消开机自动打开，和一份“先看我.txt”。
set -euo pipefail

strHere="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"            # 20261127 ZJH 本脚本所在目录
strRoot="$(cd "$strHere/../.." && pwd)"                             # 20261127 ZJH 仓库根
strBuild="$(cd "$strRoot/.." && pwd)/$(basename "$strRoot")-build"  # 20261127 ZJH 编译输出（仓库外）
strBin="$strBuild/msvc/bin/Release"                                 # 20261127 ZJH Release 程序
strStage="$strBuild/installer/stage"                                # 20261127 ZJH 暂存目录（build_installer.sh 拷的）

# 20261127 ZJH 1. 编 Release、挑文件、拷 Qt 和 ONNX Runtime、按需带 HALCON 并自检：都用安装包脚本的暂存那一步
bash "$strHere/build_installer.sh" --stage-only
# 20261127 ZJH 上位机接口库不在安装包脚本编的目标里，这里单独编
(cd "$strRoot" && cmake --build --preset release --target gw_host)

strVersion="$(grep -oE 'project\(Guanwei VERSION [0-9.]+' "$strRoot/CMakeLists.txt" | awk '{print $3}')"
strSuffix=""
[[ -n "${GW_BUNDLE_HALCON:-}" ]] && strSuffix="_带HALCON"
[[ -n "${GW_BUNDLE_PROJECT:-}" ]] && strSuffix="${strSuffix}_带方案"
strName="观微_$strVersion$strSuffix"   # 20261127 ZJH 文件夹名
strOut="$strBuild/portable/$strName"   # 20261127 ZJH 发布文件夹

# 20261127 ZJH 2. 清空重拷：暂存里的全要，除了 VC 运行库的安装程序。
# 发布文件夹可能正被人用着（数据根缺省就是程序目录：方案 projects、存图 images、记录 records、日志 logs、
# app-state.json 都在里面），不能一删了之：
#   - 里面的程序正开着：停下，什么都不动（硬删会删掉一半——数据没了、程序删不掉）；
#   - 原来的文件夹先整个挪到旁边，新的打好、自检过了，再把新包里没有的东西（就是用出来的数据）原样搬回来；
#   - 中途停了，原来的文件夹还在旁边那个位置，下次再打会先提醒
strKeep="$strBuild/portable/.原来的_$strName"   # 20261127 ZJH 原来的发布文件夹先挪到这
if [[ -e "$strKeep" ]]; then
    echo "上次重打中途停了，原来的发布文件夹还在：$strKeep（里面可能有方案、存图、记录）。看过、搬走或删掉以后再打" >&2
    exit 1
fi
if [[ -d "$strOut" ]]; then
    for strExe in guanwei.exe gw-cli.exe; do
        # 20261127 ZJH 正在运行的 exe 不让按写方式打开，拿这个判断开没开着
        if [[ -f "$strOut/$strExe" ]] && ! ( exec 3>>"$strOut/$strExe" ) 2>/dev/null; then
            echo "发布文件夹里的 $strExe 正开着，先关掉再打：$strOut" >&2
            exit 1
        fi
    done
    mv "$strOut" "$strKeep"
fi
mkdir -p "$strOut"
cp -r "$strStage/." "$strOut/"
rm -f "$strOut/vc_redist.x64.exe"

# 20261127 ZJH 3. VC 运行库的 DLL 放在程序旁边（微软允许这样随程序带）：取本机 Visual Studio 里版本最新的那一套，
# 新版运行库兼容老版编译器编出来的程序
strVsw="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
strVs="$("$strVsw" -latest -prerelease -products '*' -property installationPath | tr -d '\r')"
strVsU="$(cygpath -u "$strVs")"
strCrt="$(find "$strVsU/VC/Redist/MSVC" -maxdepth 3 -type d -path '*/x64/Microsoft.VC*.CRT' | sort -V | tail -1)"
[[ -n "$strCrt" ]] || { echo "找不到 VC 运行库的 DLL（VC/Redist/MSVC/<版本>/x64/Microsoft.VC*.CRT）" >&2; exit 1; }
cp "$strCrt"/*.dll "$strOut/"
echo "VC 运行库：$strCrt（$(ls "$strCrt"/*.dll | wc -l) 个 DLL）"

# 20261127 ZJH 4. 上位机接口库：DLL 要和 Qt 的库在一起，放程序旁边；头文件、C# 封装和示例放子文件夹
cp "$strBin/gw_host.dll" "$strOut/"
mkdir -p "$strOut/上位机接口"
cp "$strRoot/08上位机接口/host/include/gw_host.h" "$strOut/上位机接口/"
cp -r "$strRoot/08上位机接口/host/csharp/." "$strOut/上位机接口/"
cp "$strRoot/docs/13-P6-上位机接口.md" "$strOut/上位机接口/接口说明.md"

# 20261127 ZJH 5. 方案（可选）：拷进 projects/<目录名>；许可文件不能混进来
if [[ -n "${GW_BUNDLE_PROJECT:-}" ]]; then
    strProject="$(cygpath -u "$GW_BUNDLE_PROJECT")"
    [[ -f "$strProject/project.json" ]] || { echo "GW_BUNDLE_PROJECT 不是方案目录（没有 project.json）：$strProject" >&2; exit 1; }
    if find "$strProject" -type f | grep -iE '/[^/]*(license|\.lic$|\.dat$)' >/dev/null; then
        echo "方案目录里有许可文件，停下" >&2
        exit 1
    fi
    mkdir -p "$strOut/projects"
    cp -r "$strProject" "$strOut/projects/$(basename "$strProject")"
    echo "带上方案：$strProject"
fi

# 20261127 ZJH 6. 小脚本和说明（模板在 portable/ 下）。批处理是 UTF-8、开头 chcp 65001，换行统一成 CRLF（LF 换行的
# 批处理在老一点的 Windows 上会出怪毛病）；说明里的 @VERSION@ 换成版本号，加 UTF-8 的 BOM、CRLF，记事本直接能看
for strBat in 自检.bat 设成开机自动打开.bat 取消开机自动打开.bat; do
    sed -e 's/\r$//' -e 's/$/\r/' "$strHere/portable/$strBat" >"$strOut/$strBat"
done
{
    printf '\357\273\277'  # 20261127 ZJH UTF-8 的 BOM（三个字节，八进制写）
    sed -e 's/\r$//' -e "s/@VERSION@/$strVersion/g" -e 's/$/\r/' "$strHere/portable/先看我.txt"
} >"$strOut/先看我.txt"

# 20261127 ZJH 7. 逐个文件查依赖：每个 exe、dll 要的 DLL，要么在这个文件夹里，要么是 Windows 自带的（System32 里有）。
# 例外只有 onnxruntime_providers_cuda.dll：它要的 CUDA、cuDNN 不随包（几个 GB），有显卡的机器另装，没有时自动用 CPU
strDumpbin="$(find "$strVsU/VC/Tools/MSVC" -maxdepth 5 -path '*/bin/Hostx64/x64/dumpbin.exe' | sort -V | tail -1)"
[[ -x "$strDumpbin" ]] || { echo "找不到 dumpbin.exe，查不了依赖" >&2; exit 1; }
strSys="$(cygpath -u "${SYSTEMROOT:-C:\\WINDOWS}")/System32"
nMissing=0
while IFS= read -r strFile; do
    # 20261127 ZJH dumpbin 的输出里，依赖的 DLL 各占一行、前面是空格
    while IFS= read -r strDep; do
        strDepLower="${strDep,,}"
        # 20261127 ZJH Windows 的 API 集（api-ms-win-*、ext-ms-*）不是真文件，系统自己解析
        [[ "$strDepLower" == api-ms-win-* || "$strDepLower" == ext-ms-* ]] && continue
        # 20261127 ZJH Windows 找 DLL 先看程序所在的文件夹（包的最上面一层），再看系统目录；插件（子文件夹里的 DLL）
        # 还会看它自己那一层。所以只认这三处（不分大小写），放在别的子文件夹里的不算有
        if find "$strOut" "$(dirname "$strFile")" -maxdepth 1 -iname "$strDep" -print -quit | grep -q . ||
           [[ -e "$strSys/$strDep" ]]; then
            continue
        fi
        if [[ "$(basename "$strFile")" == "onnxruntime_providers_cuda.dll" ]]; then
            continue  # 20261127 ZJH 上面说的例外
        fi
        echo "缺依赖：$(basename "$strFile") 要 $strDep，包里和 System32 里都没有" >&2
        nMissing=$((nMissing + 1))
    done < <(MSYS_NO_PATHCONV=1 "$strDumpbin" /nologo /dependents "$(cygpath -w "$strFile")" | tr -d '\r' |
             grep -iE '^[[:space:]]+[^[:space:]]+\.dll$' | sed -E 's/^[[:space:]]+//')
done < <(find "$strOut" -type f \( -iname '*.exe' -o -iname '*.dll' \))
[[ $nMissing -eq 0 ]] || { echo "有 $nMissing 处依赖不在包里，停下" >&2; exit 1; }
echo "依赖都在：$(find "$strOut" -type f \( -iname '*.exe' -o -iname '*.dll' \) | wc -l) 个 exe / dll 查过"

# 20261127 ZJH 8. 在只有系统目录、没有开发环境变量的环境里跑自检（带了 HALCON 时 HALCON 必须能用）。
# 数据根缺省是程序目录，自检会在包里建 logs，跑完删掉
set +e
strCheck="$(cd "$strOut" && env -i SYSTEMROOT="${SYSTEMROOT:-C:\\WINDOWS}" PATH='/c/WINDOWS/system32:/c/WINDOWS' ./gw-cli.exe check 2>&1)"
nCheck=$?
set -e
rm -rf "$strOut/logs"
echo "$strCheck"
if [[ -n "${GW_BUNDLE_HALCON:-}" && $nCheck -ne 0 ]]; then
    echo "包里带了 HALCON 却用不了，停下" >&2
    exit 1
fi
# 20261127 ZJH 带了 HALCON：字库、深度学习、Deep OCR 模型、AI 找线和 AI 匹配的模型在发布文件夹里也都要能用
if [[ -n "${GW_BUNDLE_HALCON:-}" ]]; then
    for strNeed in "字符识别自带字库：在" "HALCON 深度学习：CPU 能跑" "Deep OCR 预训练模型：在" \
                   "AI 找线的边缘模型：在" "AI 匹配的模型：在" "标定板描述文件：在"; do
        grep -qF "$strNeed" <<<"$strCheck" || { echo "发布文件夹里带了却用不了，自检里没有“$strNeed”，停下" >&2; exit 1; }
    done
fi
# 20261127 ZJH 没带 HALCON 时退出码 1 是正常的（这台机器按“没装 HALCON”看）；别的退出码说明程序本身起不来
if [[ $nCheck -ne 0 && $nCheck -ne 1 ]]; then
    echo "gw-cli check 退出码 $nCheck：程序在干净环境里起不来，停下" >&2
    exit 1
fi
# 20261127 ZJH 9. 把原来文件夹里用出来的数据搬回来：新包里没有的顶层项原样搬；数据目录（projects、images、records、
# logs 等）两边都有时里面逐项搬，同名的留原来那份（现场调过的比包里带的新）；剩下的是旧的程序文件，连同挪出去的文件夹一起删。
# 中途停了（自检不过等）原来的文件夹还在旁边，数据都在里面，下次打之前先提醒
if [[ -d "$strKeep" ]]; then
    shopt -s dotglob nullglob
    for strItem in "$strKeep"/*; do
        strBase="$(basename "$strItem")"
        if [[ ! -e "$strOut/$strBase" ]]; then
            # 20261127 ZJH 旧的程序文件（新包里已经没有的 exe / dll）不搬
            if [[ -f "$strItem" && "$strBase" =~ \.(exe|dll)$ ]]; then
                echo "原来有、新包里没有的程序文件，不留：$strBase"
                continue
            fi
            mv "$strItem" "$strOut/$strBase"
            echo "原来的数据搬回来了：$strBase"
        elif [[ -d "$strItem" && "$strBase" =~ ^(projects|images|records|logs|calib|wafers)$ ]]; then
            # 20261128 ZJH 数据目录两边都有（包里带了方案、或者打包中途有程序写了日志）：里面一项一项搬，
            # 同名的留原来那份（现场用出来的比包里带的新）。原来只合 projects，日志目录两边都有时旧日志被一起删了
            for strSub in "$strItem"/*; do
                strSubName="$(basename "$strSub")"
                if [[ -e "$strOut/$strBase/$strSubName" ]]; then
                    echo "$strBase/$strSubName 包里的和原来的同名，留原来那份"
                    rm -rf "$strOut/$strBase/$strSubName"
                fi
                mv "$strSub" "$strOut/$strBase/$strSubName"
                echo "原来的数据搬回来了：$strBase/$strSubName"
            done
        fi
    done
    shopt -u dotglob nullglob
    # 20261128 ZJH 只有数据都搬完了才删；还剩数据目录里的东西说明哪里没搬到，留着别删
    for strData in projects images records logs calib wafers app-state.json; do
        if [[ -e "$strKeep/$strData" ]] && [[ -f "$strKeep/$strData" || -n "$(ls -A "$strKeep/$strData")" ]]; then
            echo "原来的文件夹里还有数据没搬回来（$strData），留着没删：$strKeep" >&2
            exit 1
        fi
    done
    rm -rf "$strKeep"
fi
echo "发布文件夹：$strOut（$(find "$strOut" -type f | wc -l) 个文件，$(du -sh "$strOut" | cut -f1)）"
