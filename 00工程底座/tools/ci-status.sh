#!/bin/sh
# 20261119 ZJH 查看本地自动构建结果：最近 N 次（默认 10）；最近一次失败时退出码为 1
ROOT=$(git rev-parse --show-toplevel) || exit 1
HIST="$ROOT/build/ci/history.tsv"
# 20261119 ZJH 还没有任何记录
if [ ! -f "$HIST" ]; then
    echo "no CI runs yet"
    exit 0
fi
[ -d "$ROOT/build/ci/lock" ] && echo "(a CI run is in progress)"  # 20261119 ZJH 正在跑时提示
tail -n "${1:-10}" "$HIST"
# 20261119 ZJH 最近一次的结论决定退出码
tail -n 1 "$HIST" | grep -q "	PASS	" || exit 1
