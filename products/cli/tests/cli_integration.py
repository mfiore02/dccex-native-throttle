#!/usr/bin/env python3
"""End-to-end test: a scripted dnt-cli session against the fake station.

    cli_integration.py <path to dnt-cli> <path to fake_station.py>
"""

import os
import subprocess
import sys
import tempfile

SCRIPT = """\
wait 300                  # let the connection come up
key A3#
wait 200
turn a +5
wait 200
dir a rev
wait 200
key B4014#
wait 200
turn b +2
wait 200
key D1
wait 200
tap bell a
wait 200
route 2 train
press estop
wait 200
recent
key D3129#
wait 200
key D344014#
wait 200
key D33
wait 200
key D2A3#4##
wait 200
screen
view
quit
"""

EXPECTED_COMMANDS = [
    "<s>",
    "<t 3>",
    "<t 3 5 1>",
    "<t 3 0 0>",
    "<t 4014>",
    "<t 4014 2 1>",
    "<1>",
    "<F 3 1 1>",
    "<!>",
    "<0>",
    "<R 29>",
    "<W 4014>",
    "<R>",
    "<w 3 3 4>",
]


def main():
    cli, station_script = sys.argv[1], sys.argv[2]
    failures = []
    with tempfile.TemporaryDirectory() as tmp:
        log_path = os.path.join(tmp, "commands.txt")
        settings_path = os.path.join(tmp, "config", "dnt-cli", "settings")
        station = subprocess.Popen(
            [sys.executable, station_script, "--port", "0", "--log", log_path],
            stdout=subprocess.PIPE, text=True)
        try:
            port = station.stdout.readline().split()[1]
            result = subprocess.run(
                [cli, "--host", "127.0.0.1", "--port", port, "--settings", settings_path],
                input=SCRIPT, capture_output=True, text=True, timeout=30)
        finally:
            station.terminate()
            station.wait(timeout=5)

        output = result.stdout
        print(output)
        if result.returncode != 0:
            failures.append(f"dnt-cli exited with {result.returncode}: {result.stderr}")

        with open(log_path) as f:
            received = [line.strip() for line in f if line.strip()]
        if received != EXPECTED_COMMANDS:
            failures.append(f"station received {received}, expected {EXPECTED_COMMANDS}")

        for text in [
            f"connected to 127.0.0.1:{port}",
            "station: DCC-EX V-5.6.6 / FAKE / NONE G-0000000",
            "A 3 fwd 5 [F] | B --- | online",
            "A 3 rev 0 [R] | B --- | online",
            "A 3 rev 0 [R] | B 4014 fwd 2 [F] | online, power on",
            "A 3 rev 0 [R] fn 1 | B 4014 fwd 2 [F] | online, power on",
            "to train: F2",
            "1. 4014 fwd 0 STOP [cab B]",
            "2. 3 rev 0 STOP [cab A]",
            "| CV 29 = 6",
            "| Address 4014 written",
            "| Address 4014",
            "| Sent CV 3 = 4 to 3",
            "A 3 rev 0 [R] fn 1 STOP | B 4014 fwd 0 [F] STOP | online, power off",
            "bye",
        ]:
            if text not in output:
                failures.append(f"output is missing: {text}")

        # `screen` printed the display: 32 rows of 128 half-block characters.
        oled = [l for l in result.stdout.splitlines() if len(l) == 128 and set(l) <= set(" \u2580\u2584\u2588")]
        if len(oled) != 32:
            failures.append(f"screen printed {len(oled)} display rows, not 32")
        elif not any("\u2588" in l for l in oled):
            failures.append("screen printed a blank display")

        # Settings: saved by the session above, read back by the next one.
        try:
            with open(settings_path) as f:
                if "route 2 train\n" not in f.read():
                    failures.append("settings file is missing route 2 train")
        except OSError as e:
            failures.append(f"settings file not written: {e}")
        again = subprocess.run([cli, "--settings", settings_path], input="settings\nquit\n",
                               capture_output=True, text=True, timeout=30)
        for text in ["to train: F2", f"saved in {settings_path}"]:
            if text not in again.stdout:
                failures.append(f"second session output is missing: {text}")

        # A bad settings file is reported, not used, and not overwritten.
        bad = "route 99 train\n"
        with open(settings_path, "w") as f:
            f.write(bad)
        third = subprocess.run([cli, "--settings", settings_path], input="route 4 train\nquit\n",
                               capture_output=True, text=True, timeout=30)
        if "line 1: route: function must be 0 to 28" not in third.stdout:
            failures.append(f"bad settings file not reported: {third.stdout}")
        with open(settings_path) as f:
            if f.read() != bad:
                failures.append("bad settings file was overwritten")

    for f in failures:
        print("FAIL:", f)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
