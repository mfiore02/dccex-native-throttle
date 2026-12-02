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
        station = subprocess.Popen(
            [sys.executable, station_script, "--port", "0", "--log", log_path],
            stdout=subprocess.PIPE, text=True)
        try:
            port = station.stdout.readline().split()[1]
            result = subprocess.run(
                [cli, "--host", "127.0.0.1", "--port", port],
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

    for f in failures:
        print("FAIL:", f)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
