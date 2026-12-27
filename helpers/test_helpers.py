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

    def invoke(self, name, *args):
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
            env={"HOME": str(self.home), "PATH": str(self.bin)},
            cwd=self.home,
            capture_output=True,
            text=True,
            timeout=5,
            check=True,
        )
        return json.loads(result.stdout) if result.stdout else None

    def test_no_optional_services(self):
        data = self.invoke("control", "state")
        for service in ("volume", "music", "notifications"):
            self.assertFalse(data[service]["available"])
        self.assertFalse(self.invoke("network", "state")["available"])
        self.assertFalse(self.invoke("usage")["codex"]["available"])
        self.assertFalse(self.cache.exists())

    def test_audio_and_notifications(self):
        self.tool(
            "wpctl",
            """if sys.argv[1] == "get-volume":
    print("Volume: 0.21 [MUTED]")
else:
    with open("commands", "a") as log:
        print(*sys.argv[1:], file=log)
""",
        )
        self.tool(
            "dunstctl",
            """if sys.argv[1] == "is-paused":
    print("true")
else:
    with open("commands", "a") as log:
        print(*sys.argv[1:], file=log)
""",
        )
        data = self.invoke("control", "state")
        self.assertEqual(data["volume"]["value"], 21)
        self.assertTrue(data["volume"]["muted"])
        self.assertTrue(data["notifications"]["paused"])
        self.invoke("control", "volume", "set", "150")
        self.invoke("control", "notifications", "history")
        self.assertEqual(
            self.log.read_text().splitlines(),
            ["set-volume --limit 1.0 @DEFAULT_AUDIO_SINK@ 100%", "history-pop"],
        )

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
