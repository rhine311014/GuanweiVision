#!/bin/sh
# 20261119 ZJH 按 .clang-format 就地格式化仓库内全部 C++ 源文件（不含 build/ 和 .tmp_test/）
cd "$(git rev-parse --show-toplevel)" || exit 1
# 20261119 ZJH 复用钩子里的查找逻辑：环境变量、PATH、VS 自带
CF="$GW_CLANG_FORMAT"
[ -z "$CF" ] && CF=$(command -v clang-format)
if [ -z "$CF" ]; then
    VSDIR=$("/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe" -latest -products '*' -property installationPath | tr -d '\r')
    CF=$(cygpath -u "$VSDIR")/VC/Tools/Llvm/x64/bin/clang-format.exe
fi
# 20261119 ZJH 只处理受 git 管理或未忽略的源文件
git ls-files -z --cached --others --exclude-standard -- '*.h' '*.hpp' '*.cpp' '*.cxx' '*.c' | xargs -0 -r "$CF" -i
