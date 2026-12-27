# VEIN

Vein is the i3/X11 bar for the x-cast desktop. One process owns the 26 px bottom docks, samples system resources and handles StatusNotifier items. A second Blood program opens the control center on demand.

![Vein with workspace 2 selected, CPU, memory and load averages, audio, notifications, clock, tray and power](docs/screenshots/bar.png)

## Controls

| Control | Action |
| --- | --- |
| VEIN | Click for x-cast. Right-click for the control center. |
| MENU or clock | Toggle the control center on this display. Super+B targets the focused display. |
| Workspace | Click to focus. Scroll to cycle through this display’s workspaces. |
| CPU / MEM / LOAD | CPU busy percentage, memory usage and 1-, 5-, 15-minute load averages. |
| Tray beside power on primary display | Click, middle-click, right-click or scroll, depending on the application. |
| Speaker | Click to mute or unmute. Scroll in 5% steps. Open Menu for the exact volume. |
| Bell | Click to pause or resume. Right-click to recall the last notification. |
| Power | Open the x-cast power menu. Super+Shift+Q also opens it. |

A red cross marks muted audio. A slashed red bell means notifications are paused. Dim icons indicate an unavailable service.

## Control center

Press **Super+B** or click **MENU** to open the panel. Scroll down for Codex and Claude usage limits and the calendar. Click **×** or toggle the panel again to close it.

| Playback, audio and network | Usage limits and calendar |
| --- | --- |
| ![Playback buttons, volume slider, notification controls and network preferences](docs/screenshots/controls.png) | ![Codex and Claude usage bars, reset times and monthly calendar](docs/screenshots/usage.png) |

The panel screenshots use sample media, network and usage data.

## Customize

Edit `~/.config/vein/plugins.json` and wait up to three seconds. See [the plugin guide](PLUGINS.md) for executable plugins and module switches.

## Build on Arch Linux

Use Blood 0.0.22, Clang, Xlib, Cairo, Fontconfig, Pango, GTK3, libdbusmenu-gtk3, libpulse, libpulse-mainloop-glib and a session bus. The dock uses Xlib directly for i3 struts and Cairo/Pango for drawing. The C bridge in `tray.c` connects to GIO and GTK for application icons and menus. The panel uses GTK3 through Blood FFI.

The bar listens for default sink and volume changes through PipeWire’s PulseAudio server and for Dunst pause changes over D-Bus. The C bridge in `status.c` shares the tray’s GLib event loop. Blood maps the latest values to icons. Only clicks, scrolling and the open panel need the desktop control helper.

The personal desktop supplies i3-msg, x-cast and the Python helpers in `~/.config/eww/` for audio, media, network and usage data. Keep those files when switching bars. The Eww daemon and Quickshell are unnecessary.

Run from the repository root with x-cast checked out alongside Vein.

```sh
set -eu
blood test
blood check
blood lint
clang -Wall -Wextra -Werror -fsyntax-only $(pkg-config --cflags dbusmenu-gtk3-0.4 libpulse-mainloop-glib) tray.c status.c
blood build -o vein
(cd panel && blood test && blood check && blood lint && blood build -o vein-panel)
install -d ~/.local/bin ~/.local/share/vein/fonts
install -m644 ../x-cast/assets/fonts/*.ttf ../x-cast/assets/fonts/*OFL.txt ~/.local/share/vein/fonts/
install -m755 vein ~/.local/bin/vein.new
install -m755 panel/vein-panel ~/.local/bin/vein-panel.new
mv ~/.local/bin/vein.new ~/.local/bin/vein
mv ~/.local/bin/vein-panel.new ~/.local/bin/vein-panel
```

Use these lines in the personal i3 config and its chezmoi template.

```i3
exec_always --no-startup-id $HOME/.local/bin/vein
bindsym $mod+b exec --no-startup-id $HOME/.local/bin/vein-panel
```

Repeated launches on the same X display exit quietly. To run a rebuilt executable, close the control center, stop the old Vein process and launch `~/.local/bin/vein` again. For rollback, restore the previous startup and Super+B lines, reload i3, and run `python3 ~/.config/eww/bar.py start` before stopping Vein.
