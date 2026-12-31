#!/bin/bash
# Real layer surfaces on private headless outputs. Never use the live compositor.
set -euo pipefail
export bin
bin=$(realpath -e "${1:?Pass a Vein executable}")
tmp=$(mktemp -d)
cleanup_home() {
    for _ in {1..60}; do
        if ! mountpoint -q "$tmp/doc"; then break; fi
        sleep .05
    done
    rm -rf --one-file-system -- "$tmp"
}
trap cleanup_home EXIT
export render=${WLR_RENDER_DRM_DEVICE:?Set WLR_RENDER_DRM_DEVICE to a usable render node}
[[ $render == /dev/dri/renderD* && -c $render ]]
export hokum
hokum=$(realpath -e "${HOKUM_TEST_BIN:-$(command -v hokum)}")
unset DISPLAY WAYLAND_DISPLAY I3SOCK XAUTHORITY HYPRLAND_INSTANCE_SIGNATURE DBUS_SESSION_BUS_ADDRESS
export HOME="$tmp" XDG_RUNTIME_DIR="$tmp" XDG_CONFIG_HOME="$tmp/config" XDG_CACHE_HOME="$tmp/cache"
export XDG_STATE_HOME="$tmp/state" XDG_DATA_HOME="$tmp/data" XDG_SESSION_TYPE=wayland
export MESA_SHADER_CACHE_DISABLE=true AQ_NO_MODIFIERS=1 HYPRLAND_NO_SD_NOTIFY=1 HYPRLAND_NO_SD_VARS=1
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/isolated-bus" AQ_DRM_DEVICES=/dev/null
ulimit -c 0
timeout 45 dbus-run-session -- bash -euo pipefail <<'SESSION'
cd "$HOME"
mkdir atria
export PULSE_SERVER="unix:$HOME/no-audio" GTK_A11Y=none
wait_for() {
    for _ in {1..100}; do
        if "$@" >/dev/null 2>&1; then return; fi
        sleep .05
    done
    echo "Timed out waiting for $*" >&2
    return 1
}
cleanup() {
    if (( $? != 0 )); then tail -n 8 cage.log hypr.log hokum.log | cut -c1-200 || :; fi
    kill ${client:-} ${panel:-} ${bar:-} ${daemon:-} 2>/dev/null || :
    sleep .1
    if [[ -n ${hypr:-} ]]; then kill "$hypr" 2>/dev/null || :; wait "$hypr" || :; fi
    pkill -P "$outer" -x niri 2>/dev/null || :
    kill "$outer" 2>/dev/null || :
    wait "$outer" || :
}
# Cage creates a virtual output. Niri supplies xdg-shell v6 to Hyprland.
touch niri.kdl
WLR_BACKENDS=headless WLR_RENDER_DRM_DEVICE="$render" WLR_RENDERER=gles2 cage -- niri -c "$HOME/niri.kdl" \
    -- sh -c 'echo "$WAYLAND_DISPLAY" > "$HOME/inner"' >cage.log 2>&1 & outer=$!
trap cleanup EXIT
wait_for test -s "$HOME/inner"
echo 'hl.monitor({output="",mode="preferred",position="auto",scale=1})' >config.lua
WAYLAND_DISPLAY=$(cat "$HOME/inner") Hyprland -c "$HOME/config.lua" >hypr.log 2>&1 & hypr=$!
wait_for test -S "$HOME/wayland-2"
instance=("$HOME"/hypr/*)
export HYPRLAND_INSTANCE_SIGNATURE="${instance[0]##*/}" WAYLAND_DISPLAY=wayland-2
wait_for hyprctl -j monitors
hyprctl output create headless SECOND
both() { hyprctl -j monitors | jq -e 'length==2 and all(.[]; .reserved[3]==26)'; }
layers() { hyprctl -j layers | jq -e "$1"; }
export NO_AT_BRIDGE=1 G_DEBUG=fatal-criticals
"$bin" & bar=$!
wait_for both
"$bin" --desktop-state | jq -e '.notifications.available == false'
"$hokum" service >hokum.log 2>&1 & daemon=$!
available() { "$bin" --desktop-state | jq -e '.notifications == {"available":true, "paused":false}'; }
wait_for available
"$bin" --desktop 'dnd toggle'
"$bin" --desktop-state | jq -e '.notifications.paused'
"$hokum" dnd off
wait_for available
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
size=$(hyprctl -j monitors | jq -c '.[]|select(.activeWorkspace.id==5)|[.width,.height]')
fullscreen() { hyprctl -j clients | jq -e --argjson size "$size" 'any(.[]; .fullscreen==2 and .size==$size)'; }
wait_for fullscreen
wait_for layers '[..|objects|select(.namespace=="vein-bar")|.alpha]|sort==[0,1]'
kill -0 "$bar"
echo "Vein Wayland bars, Hokum, panel, profiles and single-display fullscreen passed"
SESSION
