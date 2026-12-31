"""On-demand hardware controls. Only generated, revalidated action IDs cross the UI."""

import fcntl
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path


def run(*args, timeout=2):
    try:
        return subprocess.run(
            args,
            text=True,
            capture_output=True,
            timeout=timeout,
            check=True,
            env={**os.environ, "LC_ALL": "C"},
            errors="replace",
        ).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return None


def row(title, *buttons):
    return {
        "title": " ".join(title.split())[:160],
        "buttons": [{"label": label, "id": key} for label, key in buttons],
    }


def audio():
    for kind, label in (("sink", "Output"), ("source", "Input"), ("sink-input", "App")):
        try:
            items = json.loads(run("pactl", "-f", "json", "list", kind + "s") or "[]")
        except ValueError:
            continue
        current = run("pactl", "get-default-" + kind) if kind != "sink-input" else None
        for item in items:
            index = item["index"]
            if kind != "sink-input":
                if item["name"].endswith(".monitor"):
                    continue
                active = item["name"] == current
                title = f"{label} · {item['description']}"
                if active:
                    yield row("✓ " + title)
                else:
                    yield row(title, ("Use", f"{kind}:{index}"))
            else:
                title = item["properties"].get("application.name") or "Playback"
                level = max((c["value"] for c in item["volume"].values()), default=0)
                percent = round(100 * level / 65536)
                steps = []
                if percent:
                    steps.append(("−5", f"down:{index}"))
                if percent < 100:
                    steps.append(
                        ("+5", f"up:{index}" if percent <= 95 else f"full:{index}")
                    )
                yield row(f"{title} · {percent}%", *steps)


def bluetooth():
    paired = run("bluetoothctl", "devices", "Paired")
    if paired is None:
        return
    if not paired:
        yield row("Bluetooth · no paired devices")
    for line in paired.splitlines():
        match = re.fullmatch(r"Device ([0-9A-F:]{17}) (.+)", line)
        if not match:
            continue
        address, name = match.groups()
        info = run("bluetoothctl", "info", address) or ""
        if "Connected: " not in info:
            continue
        disconnect = "Connected: yes" in info
        battery = re.search(r"Battery Percentage: .*?\((\d+)\)", info)
        title = name + (f" · {battery[1]}%" if battery else "")
        op = "disconnect" if disconnect else "connect"
        yield row(title, (op.title(), f"{op}:{address}"))


def modes():
    output = None
    for line in (run("xrandr", "--current") or "").splitlines():
        if not line.startswith(" "):
            match = re.match(r"^([\w.-]+) connected ", line)
            output = match[1] if match else None
        elif output and "*" in line:
            mode, *rates = line.split()
            active = next(r.strip("*+") for r in rates if "*" in r)
            yield output, mode, active, [r.strip("*+") for r in rates if "*" not in r]


def displays():
    for name, mode, active, rates in modes():
        yield row(f"{name} · {mode} · {active} Hz")
        if shutil.which("zenity"):
            for i in range(0, len(rates), 3):
                yield row(
                    "", *((r + " Hz", f"rate:{name}:{r}") for r in rates[i : i + 3])
                )
        yield row(
            "Software brightness",
            ("60%", f"light:{name}:0.6"),
            ("80%", f"light:{name}:0.8"),
            ("100%", f"light:{name}:1"),
        )
        yield row(
            "Colour temperature",
            ("Warm", f"gamma:{name}:1:0.85:0.68"),
            ("Normal", f"gamma:{name}:1:1:1"),
        )
    if shutil.which("ddcutil"):
        for bus in re.findall(
            r"/dev/i2c-(\d+)", run("ddcutil", "detect", "--brief", timeout=4) or ""
        ):
            yield row(
                f"DDC brightness · bus {bus}",
                ("−5", f"dimmer:{bus}"),
                ("+5", f"brighter:{bus}"),
            )


def devices():
    yield from audio()
    yield from bluetooth()
    yield from displays()
    gpu = run("nvidia-smi", "--query-gpu=utilization.gpu", "--format=csv,noheader")
    if gpu:
        yield row(f"GPU · {gpu}")


def refresh(name, rate):
    # Serialize previews even across different panels. Never leave the new mode
    # active when the dialog fails to start, times out or closes via Escape.
    lock = Path(os.environ.get("XDG_RUNTIME_DIR", Path.home())) / "vein-display.lock"
    with lock.open("a") as handle:
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
        for output, mode, active, rates in modes():
            if output != name or rate not in rates:
                continue
            base = ("xrandr", "--output", output, "--mode", mode, "--rate")
            if run(*base, rate, timeout=5) is None:
                run(*base, active, timeout=5)
                return False
            keep = run(
                "zenity",
                "--question",
                "--default-cancel",
                "--timeout=12",
                "--text",
                f"Keep {output} at {rate} Hz? Reverting in 12 seconds.",
                timeout=15,
            )
            return keep is not None or run(*base, active) is not None
    return False


def apply(key):
    local = Path.home() / ".local/bin"
    if key in ("agent:dashboard", "agent:approvals"):
        return (
            run(local / "atria", "agent", key.partition(":")[2], timeout=5) is not None
        )
    if key in (
        "notifications",
        "power",
        "gaming",
        "development",
        "focus",
        "presentation",
    ):
        if key == "power":
            args = [local / "x-cast", "power"]
        else:
            args = [
                local / "atria",
                *([] if key == "notifications" else ["profile"]),
                key,
            ]
        return run(*args, timeout=5) is not None
    op, _, target = key.partition(":")
    choices = {
        "sink": audio,
        "source": audio,
        "up": audio,
        "down": audio,
        "full": audio,
        "connect": bluetooth,
        "disconnect": bluetooth,
        "gamma": displays,
        "light": displays,
        "rate": displays,
        "brighter": displays,
        "dimmer": displays,
    }
    if op not in choices or not any(
        key == b["id"] for r in choices[op]() for b in r["buttons"]
    ):
        return False
    if op in ("sink", "source"):
        return run("pactl", "set-default-" + op, target) is not None
    if op in ("up", "down", "full"):
        return (
            run(
                "pactl",
                "set-sink-input-volume",
                target,
                {"up": "+5%", "down": "-5%", "full": "100%"}[op],
            )
            is not None
        )
    if op in ("connect", "disconnect"):
        return run("bluetoothctl", op, target, timeout=15) is not None
    if op in ("brighter", "dimmer"):
        return (
            run(
                "ddcutil",
                "--bus",
                target,
                "setvcp",
                "10",
                "+" if op == "brighter" else "-",
                "5",
                timeout=5,
            )
            is not None
        )
    output, value = target.split(":", 1)
    if op == "rate":
        return refresh(output, value)
    return (
        run(
            "xrandr",
            "--output",
            output,
            "--gamma" if op == "gamma" else "--brightness",
            value,
        )
        is not None
    )


if __name__ == "__main__":
    if sys.argv[1:] == ["state"]:
        print(json.dumps(list(devices())))
    elif len(sys.argv) != 2 or not apply(sys.argv[1]):
        run(
            "notify-send",
            "-a",
            "Vein",
            "Control unavailable",
            "Refresh the panel and try again.",
        )
        sys.exit(1)
