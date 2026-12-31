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
unset I3SOCK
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
# Hidden profiles must relinquish struts without exiting or losing the selection.
for mode in gaming presentation; do
    echo "$mode" > "$profile"
    for _ in {1..45}; do
        if ! xdotool search --onlyvisible --name '^Vein$' >/dev/null; then break; fi
        sleep .1
    done
    if xdotool search --onlyvisible --name '^Vein$' >/dev/null; then exit 1; fi
    kill -0 "$bar"
    echo focus > "$profile"
    timeout 5 xdotool search --sync --onlyvisible --name '^Vein$' >/dev/null
done
# Clicking the agent count opens the review surface, never an approval itself.
cat > "$bin/atria" <<'SH'
#!/bin/sh
echo "$@" > "$HOME/action"
SH
chmod +x "$bin/atria"
check_click() {
    rm -f "$HOME/action"
    xdotool mousemove "$1" 1010 click "$2"
    for _ in {1..30}; do
        [[ -s "$HOME/action" ]] && break
        sleep .1
    done
    [[ $(cat "$HOME/action") == "$3" ]]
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
rm "$profile"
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
