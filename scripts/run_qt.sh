#!/bin/sh
# 启动 Qt 图形界面，并自动准备 fcitx5 中文输入法环境
# 注意：WSLg 的 Wayland 合成器不允许 input-method 绑定，fcitx5 必须禁用 wayland 插件，
# 并让 Qt 使用 X11(XWayland) 平台插件。
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT" || exit 1

export QT_IM_MODULE="${QT_IM_MODULE:-fcitx}"
export XMODIFIERS="${XMODIFIERS:-@im=fcitx}"
export GTK_IM_MODULE="${GTK_IM_MODULE:-fcitx}"
export SDL_IM_MODULE="${SDL_IM_MODULE:-fcitx}"
if [ -n "${DISPLAY:-}" ]; then
    export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-xcb}"
fi

if command -v fcitx5 >/dev/null 2>&1; then
    if ! pgrep -x fcitx5 >/dev/null 2>&1; then
        env -u WAYLAND_DISPLAY nohup fcitx5 -d \
            --disable=wayland,waylandim >/dev/null 2>&1 &
        sleep 0.5
    fi
fi

exec ./build-qt/railsys-qt "$@"
