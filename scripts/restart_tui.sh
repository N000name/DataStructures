#!/bin/sh
# 重启 railsys TUI；参数 1 为要保留的日期（可选）。
set -e
DATE="$1"
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
if [ -n "$DATE" ]; then
    exec ./railsys tui --date "$DATE"
fi
exec ./railsys tui
