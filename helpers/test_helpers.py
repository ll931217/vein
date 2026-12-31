"""Exercise Vein's embedded helpers without the user's services or credentials."""

import json
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path


class EmbeddedTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.home = Path(temp.name)
        self.bin = self.home / "bin"
        self.bin.mkdir()
        self.log = self.home / "commands"
        self.cache = self.home / ".cache" / "eww-usage"

    def tool(self, name, source):
        file = self.bin / name
        file.write_text(f"#!{sys.executable}\nimport sys\n" + source)
        file.chmod(0o700)

    def invoke(self, name, *args, **environment):
        code = Path(__file__).with_name(name + ".py").read_text(encoding="utf-8")
        if name == "network":
            # Never invoke a host's system network helper in tests.
            code = code.replace(
                "/usr/local/libexec/eww-network-preference",
                str(self.bin / "network-preference"),
            ).replace(
                "/usr/lib/polkit-gnome/polkit-gnome-authentication-agent-1",
                str(self.bin / "agent"),
            )
        result = subprocess.run(
            [sys.executable, "-I", "-c", code, *args],
            env={"HOME": str(self.home), "PATH": str(self.bin), **environment},
            cwd=self.home,
            capture_output=True,
            text=True,
            timeout=5,
            check=True,
        )
        return json.loads(result.stdout) if result.stdout else None

    def test_device_helper_cannot_dispatch_desktop_commands(self):
        for tool in ("atria", "x-cast"):
            self.tool(tool, 'open("commands", "a").write("unexpected")')
        (self.home / ".local").mkdir()
        (self.home / ".local/bin").symlink_to(self.bin)
        for command in (
            "agent:dashboard",
            "agent:approve",
            "notifications",
            "power",
            "focus",
        ):
            with (
                self.subTest(command=command),
                self.assertRaises(subprocess.CalledProcessError),
            ):
                self.invoke("devices", command)
        self.assertFalse(self.log.exists())

    def test_no_optional_services(self):
        self.assertFalse(self.invoke("network", "state")["available"])
        self.assertFalse(self.invoke("usage")["codex"]["available"])
        self.assertFalse(self.cache.exists())

    def test_hyprland_skips_xwayland_display_controls(self):
        self.tool("xrandr", 'open("commands", "a").write("unexpected")')
        env = {"WAYLAND_DISPLAY": "wayland-1", "HYPRLAND_INSTANCE_SIGNATURE": "test"}
        self.invoke("devices", "state", **env)
        with self.assertRaises(subprocess.CalledProcessError):
            self.invoke("devices", "gamma:DP-0:1:1:1", **env)
        self.assertFalse(self.log.exists())

    def test_refresh_preview_reverts_on_cancel_and_rejects_stale_rates(self):
        self.tool(
            "xrandr",
            """if sys.argv[1]=="--current":
    print("DP-0 connected primary\\n   2560x1440  59.95*+  120.00\\nHDMI-0 disconnected")
else:
    with open("commands","a") as log:
        print(sys.argv[-1],file=log)
""",
        )
        self.tool("zenity", "sys.exit(1)")
        self.invoke("devices", "rate:DP-0:120.00")
        self.assertEqual(self.log.read_text().splitlines(), ["120.00", "59.95"])
        with self.assertRaises(subprocess.CalledProcessError):
            self.invoke("devices", "rate:DP-0:165")
        self.tool("zenity", "sys.exit(0)")
        self.invoke("devices", "rate:DP-0:120.00")
        self.assertEqual(
            self.log.read_text().splitlines(), ["120.00", "59.95", "120.00"]
        )

    def test_device_actions_recheck_targets_and_cap_volume(self):
        app = {
            "index": 3,
            "properties": {"application.name": "Player"},
            "volume": {"left": {"value": 64000}},
        }
        self.tool(
            "pactl",
            f"""if sys.argv[1].startswith("set-"):
    open("commands","w").write(" ".join(sys.argv[1:]))
elif sys.argv[-1]=="sink-inputs":
    print({json.dumps([app])!r})
else:
    print("[]")
""",
        )
        self.tool(
            "bluetoothctl",
            """if sys.argv[1]=="devices":
    print("Device 01:23:45:67:89:AB Headphones")
else:
    print("Connected: yes\\nBattery Percentage: 0x4b (75)")
""",
        )
        rows = self.invoke("devices", "state")
        self.assertTrue(any("75%" in r["title"] for r in rows))
        self.invoke("devices", "full:3")
        self.assertEqual(self.log.read_text(), "set-sink-input-volume 3 100%")
        with self.assertRaises(subprocess.CalledProcessError):
            self.invoke("devices", "up:99")

    def test_network_only_prefers_connected_eligible_links(self):
        state = {
            "available": True,
            "interfaces": [
                {"index": 1, "name": "eth0", "connected": False, "eligible": True},
                {"index": 2, "name": "eth1", "connected": True, "eligible": True},
            ],
        }
        self.tool("network-preference", f"print({json.dumps(state)!r})")
        self.tool("pkexec", 'open("commands", "w").write(" ".join(sys.argv[1:]))')
        self.invoke("network", "prefer", "1")
        self.assertFalse(self.log.exists())
        self.invoke("network", "prefer", "2")
        self.assertTrue(self.log.read_text().endswith("network-preference prefer eth1"))

    def test_cached_windows_are_shown_offline(self):
        self.cache.mkdir(parents=True)
        item = {"label": "5h", "used": 34}
        for provider in ("codex", "claude"):
            (self.cache / (provider + ".json")).write_text(
                json.dumps({"windows": [item], "updated_at": time.time() - 900})
            )
        for data in self.invoke("usage").values():
            self.assertTrue(data["stale"])
            self.assertEqual(data["windows"][0]["remaining"], 66)

    def test_codex_quota_request_and_cache(self):
        self.tool(
            "codex",
            """import json
for line in sys.stdin:
    msg = json.loads(line)
    with open("commands", "a") as log:
        print(msg["method"], file=log)
    if "id" in msg:
        primary = {"usedPercent": 20, "windowDurationMins": 300}
        result = {"rateLimits": {"primary": primary}}
        print(json.dumps({"id": msg["id"], "result": result}), flush=True)
""",
        )
        for _ in range(2):
            data = self.invoke("usage")["codex"]
            self.assertEqual(data["windows"][0]["remaining"], 80)
        self.assertEqual(
            self.log.read_text().splitlines(),
            ["initialize", "initialized", "account/rateLimits/read"],
        )


if __name__ == "__main__":
    unittest.main()
