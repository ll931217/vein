# Vein plugins

Vein shows CPU, memory and load averages by default. To change the plugin list, edit
`$XDG_CONFIG_HOME/vein/plugins.json` (usually `~/.config/vein/plugins.json`).
Vein reads the list at each status refresh. You can copy [plugins.example.json](plugins.example.json)
to add a date label after the resource monitor.

```json
{
  "disabled": ["alerts"],
  "plugins": ["resources", ["/usr/bin/date", "+%a %d %b"]]
}
```

- **disabled** hides named controls. Choose from `workspaces`, `audio`, `alerts`, `clock`, `tray` and `power`.
- **plugins** lists modules. Passive labels follow the configured order. An empty list hides all plugin labels. Omitting the list restores the resource monitor.
- Vein reads at most 16 KiB of JSON and considers the first 12 entries. Missing or invalid JSON restores the defaults.

## Agents

With Atria running and advertising the `agent` action, add `"agents"` to your existing plugin list. To keep the resource monitor and add the agent controls, use this configuration.

```json
{
  "plugins": ["resources", "agents"]
}
```

The control stays beside the bell, including in Focus mode. In `AI 2 · 3 pending`, two agents are working and three decisions need attention. Click for the dashboard or right-click for pending decisions. Both views are available at zero. Open the control center to find the same **Dashboard** and **Decisions** buttons under **Agents**. Reopen the control center after changing the configuration.

Vein reads `agents` and `attention` under `$XDG_RUNTIME_DIR/atria`. Counts above 99 display as `99+`. The plugin replaces the pending-only badge. It calls `~/.local/bin/atria api v1 run agent dashboard` or `~/.local/bin/atria api v1 run agent approvals` only when clicked. The badge hides when the client or v1 capability is missing.

## Resource monitor

The chip shows CPU usage, the RAM module shows memory usage, and the pulse
line shows system load. Each icon precedes its values. External plugins keep
their original text even when it starts with CPU, MEM or LOAD.

CPU measures busy time across all logical processors since the previous sample.
It counts idle and I/O wait as idle and excludes duplicate guest counters. The
first sample shows a dash while Vein establishes a baseline. Memory use is
the share of total RAM unavailable to new applications, based on Linux
`MemAvailable`. Load shows the 1, 5 and 15 minute system load averages from
`/proc/loadavg`. They count runnable and uninterruptible tasks, so values can
exceed one. Vein samples this plugin once per refresh even if listed twice.

## Add your own label

Give each plugin an array containing its absolute executable path followed by
literal arguments. Vein runs the program directly as your user with your
environment, so only configure trusted programs. It does no shell expansion.
Use an executable script with a shebang if you need a pipeline.

Print one short UTF-8 line to stdout and exit successfully. Vein drops blank
labels, control characters, multiline output, output over 256 bytes and failed
commands. Keep each command under 75 ms and the entire list under 150 ms.
Vein closes stdin, discards stderr and stops remaining processes in the plugin's
process group at the end of the call. A command can include up to 31 arguments.
