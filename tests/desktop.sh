#!/usr/bin/env bash
# Run under xvfb-run and dbus-run-session, never on the user's display.
set -euo pipefail
: "${1:?expected path to a Vein build}"
export LC_ALL=C
export HOME
HOME=$(mktemp -d)
export XDG_CONFIG_HOME="$HOME/.config" XDG_CACHE_HOME="$HOME/.cache"
export XDG_RUNTIME_DIR="$HOME/runtime" NO_AT_BRIDGE=1
mkdir -m700 "$XDG_RUNTIME_DIR" "$XDG_RUNTIME_DIR/atria"
profile="$XDG_RUNTIME_DIR/atria/profile"
unset I3SOCK HYPRLAND_INSTANCE_SIGNATURE WAYLAND_DISPLAY
# Called indirectly by the EXIT trap on Ubuntu ShellCheck 0.9.
# shellcheck disable=SC2317,SC2329
cleanup() {
    if [[ -n ${bar:-} ]]; then kill "$bar" 2>/dev/null || true; fi
    if [[ -n ${wm:-} ]]; then kill "$wm" 2>/dev/null || true; fi
    rm -rf -- "$HOME"
}
trap 'cleanup' EXIT
bash install.sh --local "$1"
cd "$HOME"
bin=$HOME/.local/bin
export PATH="$bin:$PATH"
PATH="$HOME" "$bin/vein" --desktop-state > "$HOME/empty"
[[ $(grep -o '"available":false' "$HOME/empty" | wc -l) -eq 3 ]]
for tool in dunstctl playerctl wpctl pactl notify-send; do
    cat > "$bin/$tool" <<'SH'
#!/bin/sh
case "${0##*/} $*" in
    'wpctl get-volume '*) echo "Volume: 0.21 [MUTED]" ;;
    'pactl get-sink-volume '*) echo 'Volume: left: 65535 / 97% / 0 dB, right: 1234 / 14% / -15 dB' ;;
    'pactl get-sink-mute '*) echo 'Mute: no' ;;
    'playerctl status') echo Playing ;;
    'playerctl metadata xesam:title') echo 'An example track' ;;
    'playerctl metadata xesam:artist') echo 'Test artist' ;;
    'dunstctl is-paused') echo true ;;
    *) echo "${0##*/} $*" >> "$HOME/local-actions" ;;
esac
SH
    chmod +x "$bin/$tool"
done
"$bin/vein" --desktop-state > "$HOME/desktop"
for value in '"value":21' '"muted":true' '"paused":true' '"playing":true' '"title":"An example track"'; do
    grep -qF "$value" "$HOME/desktop"
done
"$bin/vein" --desktop "osd volume set 100"
grep -qx 'wpctl set-volume --limit 1.0 @DEFAULT_AUDIO_SINK@ 100%' "$HOME/local-actions"
grep -q 'notify-send .*int:value:0 Volume Muted' "$HOME/local-actions"
mv "$bin/wpctl" "$bin/wpctl.saved"
PATH="$bin" "$bin/vein" --desktop "osd volume up"
grep -qx 'pactl set-sink-volume @DEFAULT_SINK@ +3%' "$HOME/local-actions"
mv "$bin/wpctl.saved" "$bin/wpctl"
"$bin/vein" --desktop "history"
grep -qx 'dunstctl history-pop' "$HOME/local-actions"
"$bin/vein" --desktop "dnd toggle"
grep -qx 'dunstctl set-paused toggle' "$HOME/local-actions"
rm "$HOME/local-actions"
# Isolate the Wayland worker's bus requests even when the host runs Dunst.
cat > "$bin/busctl" <<'SH'
#!/bin/sh
test "$1 $2 $3" = "--user --auto-start=no --timeout=500ms" || exit 1
test "$4 $5 $6" = "call org.freedesktop.Notifications /app/hokum/Daemon" || exit 1
case "$7 $8" in
    'org.freedesktop.DBus.Properties Get')
        test "$9 ${10} ${11}" = "ss app.hokum.Daemon DoNotDisturb" || exit 1
        echo "v b ${PAUSED:-false}" ;;
    'app.hokum.Daemon SetDoNotDisturb') echo "$9 ${10}" >> "$HOME/local-actions" ;;
    *) exit 1 ;;
esac
SH
chmod +x "$bin/busctl"
native() { WAYLAND_DISPLAY=wayland-test HYPRLAND_INSTANCE_SIGNATURE=test "$bin/vein" "$@"; }
native --desktop-state > "$HOME/native"
grep -qF '"notifications":{"available":true,"paused":false}' "$HOME/native"
PAUSED=true native --desktop 'dnd toggle'
native --desktop 'dnd toggle'
[[ $(cat "$HOME/local-actions") == $'b false\nb true' ]]
rm "$HOME/local-actions"
if PAUSED=unavailable native --desktop 'dnd toggle'; then exit 1; fi
if native --desktop history; then exit 1; fi
[[ ! -e "$HOME/local-actions" ]]
"$bin/vein" --licenses > licenses
[[ $(grep -c 'SIL OPEN FONT LICENSE' licenses) -eq 2 ]]
printf '%s\n' '# i3 config file (v4)' 'font pango:monospace 10' > config
i3 -c "$HOME/config" &
wm=$!
for _ in {1..50}; do
    if i3-msg -t get_outputs >/dev/null 2>&1; then break; fi
    sleep .1
done
"$bin/vein" &
bar=$!
timeout 8 xdotool search --sync --onlyvisible --name '^Vein$' >/dev/null
timeout 5 "$bin/vein"
# Start each transition with no docks so a stale window cannot pass the check.
for mode in gaming focus; do
    echo presentation > "$profile"
    for _ in {1..45}; do
        if ! xdotool search --onlyvisible --name '^Vein$' >/dev/null; then break; fi
        sleep .1
    done
    if xdotool search --onlyvisible --name '^Vein$' >/dev/null; then exit 1; fi
    kill -0 "$bar"
    echo "$mode" > "$profile"
    timeout 5 xdotool search --sync --onlyvisible --name '^Vein$' >/dev/null
done
# Clicking the agent count opens the review surface, never an approval itself.
ln -s "$HOME/release" "$bin/atria"
cat > "$HOME/release" <<'SH'
#!/bin/sh
echo "$*" > "$HOME/action"
exit "${API_STATUS:-0}"
SH
chmod +x "$bin/atria"
api="$XDG_RUNTIME_DIR/atria/api.json"
echo '{"version":1,"actions":["agent","notifications","osd","dnd","playback","profile"]}' > "$api"
for request in 'osd volume set 100' 'osd microphone mute' 'playback play-pause' 'playback next' 'playback previous' 'profile gaming'; do
    "$bin/vein" --desktop "$request"
    [[ $(cat "$HOME/action") == "api v1 run $request" ]]
done
native --desktop history
[[ $(cat "$HOME/action") == "api v1 run notifications" ]]
native --desktop "dnd toggle"
[[ $(cat "$HOME/action") == "api v1 run dnd toggle" ]]
if API_STATUS=69 native --desktop "dnd toggle"; then exit 1; fi
# A rejection may never be replayed directly. Only an explicit offline
# response permits local media controls, and DND stays under policy.
if API_STATUS=64 "$bin/vein" --desktop 'playback next'; then exit 1; fi
if API_STATUS=69 "$bin/vein" --desktop 'dnd toggle'; then exit 1; fi
[[ ! -e "$HOME/local-actions" ]]
API_STATUS=69 "$bin/vein" --desktop 'playback pause'
[[ $(cat "$HOME/local-actions") == 'playerctl pause' ]]
mv "$bin/atria" "$bin/atria.offline"
if "$bin/vein" --desktop 'dnd toggle'; then exit 1; fi
[[ $(cat "$HOME/local-actions") == 'playerctl pause' ]]
mv "$bin/atria.offline" "$bin/atria"
check_click() {
    rm -f "$HOME/action"
    xdotool mousemove "$1" 1010 click "$2"
    for _ in {1..30}; do
        [[ -s "$HOME/action" ]] && break
        sleep .1
    done
    [[ $(cat "$HOME/action") == "api v1 run $3" ]]
}
echo 3 > "$XDG_RUNTIME_DIR/atria/attention"
sleep .4
check_click 1102 1 "agent approvals"
# Pin interactive targets to the right edge without relying on the current date.
mkdir -p "$XDG_CONFIG_HOME/vein"
echo '{"disabled":["clock"],"plugins":["agents","resources"]}' > "$XDG_CONFIG_HOME/vein/plugins.json"
echo 0 > "$XDG_RUNTIME_DIR/atria/attention"
echo 0 > "$XDG_RUNTIME_DIR/atria/agents"
echo focus > "$profile"
sleep .5
check_click 1230 1 "agent dashboard"
check_click 1230 3 "agent approvals"
echo 2 > "$XDG_RUNTIME_DIR/atria/agents"
echo 5 > "$XDG_RUNTIME_DIR/atria/attention"
echo 9 > "$XDG_RUNTIME_DIR/atria/unread"
sleep .4
check_click 1230 1 "agent dashboard"
check_click 1230 3 "agent approvals"
check_click 1268 1 notifications
check_click 1097 1 notifications
check_click 1097 2 "dnd toggle"
check_click 1069 1 "osd volume mute"
check_click 1069 4 "osd volume up"
check_click 1069 5 "osd volume down"
rm "$profile"
# With no Python on PATH the panel and its native status controls still open.
ln -s "$(command -v i3-msg)" "$bin/i3-msg"
ln -s "$(command -v date)" "$bin/date"
# Recent GTK builds sandbox their image decoder with Bubblewrap.
if command -v bwrap >/dev/null; then ln -s "$(command -v bwrap)" "$bin/bwrap"; fi
timeout 15 env PATH="$bin" "$bin/vein" panel &
panel_pid=$!
timeout 8 xdotool search --sync --onlyvisible --name '^Vein Control Center$' >/dev/null
sleep .5
kill -0 "$panel_pid"
timeout 5 "$bin/vein-panel"
wait "$panel_pid"
# Verify Menu can launch the same executable, including from an arbitrary cwd.
xdotool mousemove 100 1010 click 1
timeout 8 xdotool search --sync --onlyvisible --name '^Vein Control Center$' >/dev/null
timeout 5 "$bin/vein-panel"
for _ in {1..50}; do
    if ! xdotool search --onlyvisible --name '^Vein Control Center$' >/dev/null; then
        kill -0 "$bar"
        exit 0
    fi
    sleep .1
done
echo 'Panel did not close' >&2
exit 1
