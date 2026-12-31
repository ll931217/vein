#!/bin/bash
# Real layer surfaces on private headless outputs. Never use the live compositor.
set -euo pipefail
export bin
bin=$(realpath -e "${1:?Pass a Vein executable}")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
unset DISPLAY WAYLAND_DISPLAY I3SOCK XAUTHORITY HYPRLAND_INSTANCE_SIGNATURE DBUS_SESSION_BUS_ADDRESS
export HOME="$tmp" XDG_RUNTIME_DIR="$tmp" XDG_CONFIG_HOME="$tmp/config" XDG_CACHE_HOME="$tmp/cache"
export XDG_STATE_HOME="$tmp/state" XDG_DATA_HOME="$tmp/data" XDG_SESSION_TYPE=wayland
export LIBGL_ALWAYS_SOFTWARE=1 AQ_NO_MODIFIERS=1 HYPRLAND_NO_SD_NOTIFY=1 HYPRLAND_NO_SD_VARS=1
timeout 45 dbus-run-session -- bash -euo pipefail <<'SESSION'
cd "$HOME"
mkdir atria bin
# Don't activate Dunst or a real PulseAudio server via the temporary bus.
printf '#!/bin/sh\necho false\n' >bin/dunstctl
chmod +x bin/dunstctl
export PATH="$HOME/bin:$PATH" PULSE_SERVER="unix:$HOME/no-audio"
wait_for() {
    for _ in {1..100}; do
        if "$@" >/dev/null 2>&1; then return; fi
        sleep .05
    done
    echo "Timed out waiting for $*" >&2
    return 1
}
cleanup() {
    if (( $? != 0 )); then tail -12 weston.log hypr.log || :; fi
    kill ${client:-} ${panel:-} ${bar:-} ${hypr:-} "$west" 2>/dev/null || :
}
weston --backend=headless --renderer=gl --no-config --socket=outer --idle-time=0 >weston.log 2>&1 & west=$!
trap cleanup EXIT
wait_for test -S "$HOME/outer"
echo 'hl.monitor({output="",mode="preferred",position="auto",scale=1})' >config.lua
WAYLAND_DISPLAY=outer Hyprland -c "$HOME/config.lua" >hypr.log 2>&1 & hypr=$!
wait_for test -S "$HOME/wayland-1"
instance=("$HOME"/hypr/*)
export HYPRLAND_INSTANCE_SIGNATURE="${instance[0]##*/}" WAYLAND_DISPLAY=wayland-1
wait_for hyprctl -j monitors
hyprctl output create headless FIRST
hyprctl output create headless SECOND
both() { hyprctl -j monitors | jq -e 'length==2 and all(.[]; .reserved[3]==26)'; }
layers() { hyprctl -j layers | jq -e "$1"; }
export NO_AT_BRIDGE=1 G_DEBUG=fatal-criticals
"$bin" & bar=$!
wait_for both
timeout 3 "$bin"
"$bin" panel 1 & panel=$!
wait_for layers 'any(.SECOND.levels["3"][]; .namespace=="vein-panel" and .h>300)'
"$bin" panel 1
wait "$panel"
panel=
echo presentation >atria/profile
wait_for layers '[..|objects|select(.namespace=="vein-bar")]|length==0'
echo gaming >atria/profile
wait_for both
hyprctl dispatch 'hl.dsp.focus({ workspace = 5 })'
weston-simple-shm >client.log 2>&1 & client=$!
mapped() { hyprctl -j clients | jq -e 'any(.[]; .mapped and .workspace.id==5)'; }
wait_for mapped
hyprctl dispatch 'hl.dsp.window.fullscreen({ action = "toggle" })'
fullscreen() { hyprctl -j clients | jq -e 'any(.[]; .fullscreen==2 and .size==[1920,1080])'; }
wait_for fullscreen
wait_for layers '[..|objects|select(.namespace=="vein-bar")|.alpha]|sort==[0,1]'
kill -0 "$bar"
echo "Vein Wayland bars, panel, profiles and single-display fullscreen passed"
SESSION
