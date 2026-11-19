#!/bin/sh
# 20261119 ZJH 本地自动构建的工作目录：放在仓库外面（和仓库同级的 <仓库名>-build/ci，和编译输出放一起），免得仓库里出现第二份源码
# 设置环境变量 GW_CI_DIR 可改到别处。由 ci.sh、ci-status.sh、post-commit 钩子引用（需先设好 ROOT）
CI_DIR="${GW_CI_DIR:-$(dirname "$ROOT")/$(basename "$ROOT")-build/ci}"
