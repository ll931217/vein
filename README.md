# VEIN

Vein is a standalone i3/X11 and Hyprland/Wayland bar with optional Atria and x-cast integration. One process owns the 26 px bottom docks, samples system resources and handles StatusNotifier items. The same executable opens the control center on demand.

![Vein with workspace 2 selected, CPU, memory and load averages, audio, notifications, clock, tray and power](docs/screenshots/bar.png)

## Install

The Linux x86-64 release bundles the Blood bar, panel, fonts and optional helpers in one executable. It uses a session D-Bus and shared system libraries. The example package lists below cover i3. Install the runtime packages for your distribution first.

**Arch Linux**

```sh
sudo pacman -S --needed curl gtk3 libdbusmenu-gtk3 libpulse i3-wm
```

**Ubuntu 24.04**

```sh
sudo apt install curl libgtk-3-0t64 libdbusmenu-gtk3-4 libpulse-mainloop-glib0 i3-wm
```

Run the [installer](install.sh) as your regular user.

```sh
curl -fsSL https://github.com/ll931217/vein/releases/latest/download/install.sh | bash
```

It verifies the binary against the release’s SHA-256 checksum and installs it in `~/.local/bin`. It links `vein-panel` to `vein` for older shortcuts and saves an existing regular panel executable as `vein-panel.before-vein`. It leaves your i3 config untouched.

Start with `~/.local/bin/vein`. For automatic startup and **Super+B**, replace any conflicting bar or shortcut entries in `~/.config/i3/config` with these lines.

```i3
exec_always --no-startup-id $HOME/.local/bin/vein
bindsym $mod+b exec --no-startup-id $HOME/.local/bin/vein panel
```

### Hyprland

For Hyprland 0.57 with Lua configuration, use the source build below and install `gtk-layer-shell` and Hyprland in place of i3. Start `vein` from the compositor's startup hook and bind Super+B to `vein panel`. The native backend is selected when both `HYPRLAND_INSTANCE_SIGNATURE` and `WAYLAND_DISPLAY` are set. An isolated Atria session can install the binary under `~/.local/lib/atria-wayland/bin/`. Vein checks that directory for the session's Atria and x-cast executables first.

Each monitor has a `vein-bar` layer. The widest monitor hosts the tray. Click a numbered workspace to focus it, scroll to cycle, or hover over the strip to reveal configured empty slots. Special workspaces stay out of the strip. The `vein-panel` layer opens on the focused or clicked monitor. Its launcher accepts a zero-based monitor index. XRandR controls are hidden on Hyprland. DDC/CI brightness remains available on supported hardware.

Start [Hokum](https://github.com/anomalyco/hokum) with `hokum service` in standalone Hyprland sessions. Atria starts it for you. Vein follows Hokum’s Do Not Disturb property on the session bus. The panel worker uses `busctl` with activation disabled to avoid launching another notification service.

For the isolated dual-output and fullscreen tests, install Cage, niri, Hyprland, Hokum, jq and Weston’s simple SHM client. Set `WLR_RENDER_DRM_DEVICE` to a usable render node and `HOKUM_TEST_BIN` to Hokum’s executable if it is outside your PATH. Run `bash tests/hyprland.sh ./vein`.

### Upgrades

Run the installer again to upgrade. Close the panel and restart Vein to load the new build. Repeated launches on the same display leave the running bar in place.

If **Performance** is missing from one panel, check which copy your shortcut launches. The standalone installer updates `~/.local/bin/vein`. Atria Wayland maintains a separate copy at `~/.local/lib/atria-wayland/bin/vein`. Each `vein-panel` link opens the copy beside it.

```sh
# If both are installed, matching hashes mean the launchers use identical builds.
sha256sum ~/.local/bin/vein-panel ~/.local/lib/atria-wayland/bin/vein-panel
```

To inspect the script and install a specific version, download it first.

```sh
curl -fLO https://github.com/ll931217/vein/releases/download/v0.1.0/install.sh
less install.sh
bash install.sh --version v0.1.0
```

## Controls

| Control | Action |
| --- | --- |
| VEIN | Click for x-cast or the control center if x-cast is absent. Right-click for the control center. |
| MENU or clock | Toggle the control center on this display. Super+B targets the focused display. |
| Workspace | Click to focus. Scroll to cycle through this display’s workspaces. |
| Chip / RAM stick / activity line | CPU busy percentage, memory usage and 1-, 5-, 15-minute load averages. |
| Tray beside power on primary display | Click, middle-click, right-click or scroll, depending on the application. |
| Speaker | Click to mute or unmute. Scroll in 5% steps. Open Menu for the exact volume. |
| Bell | Click to open the Atria drawer. Middle-click to toggle manual Do Not Disturb. Right-click to open the drawer on Wayland or recall the last notification on X11. Without Atria, left-click also toggles alerts. |
| Unread count | Open the notification drawer. Hidden when there are no unread notifications. |
| AI count | With the [agents plugin](PLUGINS.md#agents), click for the dashboard or right-click for pending decisions. Otherwise a badge opens decisions only when some are pending. |
| Power | Open the x-cast power menu. The icon appears when x-cast is installed. |

A red cross marks muted audio. A slashed red bell means notifications are paused. Dim icons indicate an unavailable service.

## Control center

Press **Super+B** or click **MENU** to open the panel. Scroll down for Codex and Claude usage limits and the calendar. Click **×** or toggle the panel again to close it.

| Playback, audio and network | Usage limits and calendar |
| --- | --- |
| ![Playback buttons, volume slider, notification controls and network preferences](docs/screenshots/controls.png) | ![Codex and Claude usage bars, reset times and monthly calendar](docs/screenshots/usage.png) |

Expand **Audio devices, apps, Bluetooth & displays** to switch default inputs and outputs, adjust individual streams, connect paired devices and preview refresh rates. The panel reads devices when expanded. A refresh change reverts unless confirmed within 12 seconds. Brightness presets and warm colour use XRandR gamma adjustments, which can replace custom colour calibration.

With the **agents** plugin enabled, **Dashboard** and **Decisions** open Atria panels directly from the control center. Opening either view leaves every decision pending.

**Toggle mic** mutes or unmutes the default input. **Recall** on X11 asks Dunst to show the last notification. On Wayland, use **Inbox** to browse Atria’s history. **Inbox** and **Desktop profiles** require Atria. **Power** opens x-cast’s confirmation menu. Unavailable shortcuts are disabled.

Expand **Performance** directly below **Desktop profiles** to change automatic fullscreen game detection, reduce background activity or open Inspector. On Atria Wayland it also shows refresh rates and controls GameMode detection, animations, startup and power effects. **Test** requires Gaming and a supported display. Atria restores the previous refresh rate on timeout, on leaving Gaming or when you choose **Restore**.

The panel screenshots use sample media, network and usage data and predate the expandable controls.

## Customize

Edit `~/.config/vein/plugins.json` and wait up to three seconds. See [the plugin guide](PLUGINS.md) for executable plugins and module switches.

## Optional Atria integration

Vein reads `$XDG_RUNTIME_DIR/atria/api.json` for version 1 capabilities. To check the running service, use `~/.local/bin/atria api v1 capabilities`. Vein calls `~/.local/bin/atria api v1 run` with the selected action for the notification drawer, profiles, agents, manual DND, default volume, microphone mute and media playback. Per-application volume and device selection remain local.

Vein can control audio and playback directly when Atria is absent or explicitly reports that it is offline. A refused or timed-out action is never retried locally. Without Atria, Vein toggles Hokum on Hyprland and Dunst on i3. When Atria is installed or its policy files are present, only Atria can change DND. The panel uses the manual setting in `dnd.json`. The bell reflects the effective notification daemon state, so it can stay paused after manual DND is disabled if a profile requires it.

The optional `theme.json` accepts version 1 or a legacy file without a version. The bar and open panel follow changes to `background`, `text`, `accent` and `focus` in `#RRGGBB` format, plus `font` (Adwaita Sans, OpenMono or JetBrains Mono) and `reduced_motion`. The product mark stays red. Missing files restore Vein’s defaults.

Vein follows optional files under `$XDG_RUNTIME_DIR/atria`. The maps `workspaces.json` and `apps.json` associate workspace numbers with display names and focused application classes. On i3, hold Super to show empty slots from 1 to 10 on the focused display. The bar keeps i3’s workspace identities and output assignments. Install a Nerd Font for application glyphs.

The `profile` file selects the bar layout. A fullscreen game covers the bar on its own monitor while bars on other monitors stay visible. When Atria publishes `background=quiet` during Gaming, Vein pauses passive plugins and hides agent counts until normal sampling resumes. Presentation hides all bars and suspends sampling. Focus keeps the workspace strip, clock and service icons while hiding the tray, power and resource readings. Development or a missing file restores your configured modules.

## Desktop integrations

- Audio uses PulseAudio or PipeWire’s PulseAudio server. Install `wpctl` or `pactl` for controls, Hokum on Hyprland or Dunst on i3 for notifications and `playerctl` for media.
- Python 3 enables the optional device, network and usage helpers. The bar, desktop status, playback and default audio controls work without it.
- Optional hardware controls use `pactl`, `bluetoothctl`, `xrandr`, `zenity` for refresh confirmation, `ddcutil` for hardware brightness and `nvidia-smi` for GPU load.
- Network controls integrate with iwd and iwgtk. Switching preferences requires `pkexec` and the optional `/usr/local/libexec/eww-network-preference` helper. Vein can display network status without it.
- Usage data comes from the Codex CLI and a compatible Claude status-line cache at `~/.cache/eww-usage/claude.json`. Vein runs independently of Eww and Quickshell.
- Run `vein --licenses` for the bundled Anton and OpenMono font licenses.

## Build from source

Use Blood 0.0.22, Clang and the development headers for GTK3, Xlib, Fontconfig, Cairo, Pango, libdbusmenu-gtk3 and libpulse. From the repository root, run

```sh
blood test
blood check
blood lint
python3 -IB helpers/test_helpers.py
bash tests/install.sh
clang -Wall -Wextra -Werror -fsyntax-only $(pkg-config --cflags dbusmenu-gtk3-0.4 libpulse-mainloop-glib) tray.c status.c assets.c wayland.c panel/layer.c
BLOOD_CPU=generic blood build vein.main -o vein
bash install.sh --local ./vein
```

For a new release, update the version in `package.blood` and `src/main.blood`, push to `main`, then run [Publish Linux release](.github/workflows/release.yml) from GitHub Actions. The workflow verifies the version, tests the installed bar and panel on a virtual display, then publishes the binary, checksum and installer.
