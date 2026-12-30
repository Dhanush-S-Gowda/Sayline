#!/bin/bash
# In a private D-Bus session with a virtual KWin. usage: plasma.sh
export HOME=/tmp/home LANG=C.UTF-8
export XDG_RUNTIME_DIR=/tmp/run XDG_DATA_HOME=$HOME/.local/share XDG_CONFIG_HOME=$HOME/.config \
    XDG_CACHE_HOME=$HOME/.cache XDG_STATE_HOME=$HOME/.local/state
rm -rf /tmp/run "$HOME"; mkdir -m 700 /tmp/run
mkdir -p "$HOME/My Apps" "$HOME/.local/bin" "$HOME/fakes" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME" \
    "$XDG_CACHE_HOME/nemo-speech/models/nvidia/nemotron-speech-streaming-en-0.6b/test"
touch "$XDG_CACHE_HOME/nemo-speech/models/nvidia/nemotron-speech-streaming-en-0.6b/test/model.gguf"
cp /dist/app.AppImage "$HOME/My Apps/Sayline test.AppImage"; chmod +x "$HOME/My Apps/Sayline test.AppImage"
# nemo-speech only in ~/.local/bin, which is not in PATH: the AppImage must find it.
cp /t/nemo-speech "$HOME/.local/bin/"; cp /t/ydotool /t/wl-copy /t/wl-paste /t/systemctl "$HOME/fakes/"
chmod +x "$HOME/.local/bin/"* "$HOME/fakes/"*
export PATH="$HOME/fakes:/usr/local/bin:/usr/bin:/bin"
# KWin 6.8 has no software compositing: it needs the container to get a render node.
if [ -e /dev/dri/renderD128 ]; then compose=O2; else compose=Q; fi
export WAYLAND_DISPLAY=nested-0 QT_QPA_PLATFORM=wayland XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland \
    KDE_SESSION_VERSION=${PLASMA:-6} KWIN_COMPOSE="$compose" QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1 \
    QT_LOGGING_RULES='kwin_scripting.debug=true;js.debug=true' USER_MARKER=kept \
    SAYLINE_LM=/models/model.gguf PULSE_SERVER=unix:/tmp/run/pulse/native
exec timeout 400 dbus-run-session -- bash /t/session.sh
