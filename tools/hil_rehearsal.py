#!/usr/bin/env python3
"""Rehearse the hardware test run without a board.

Starts the simulator in real-time mode behind a pseudo-serial port, then runs
the validation suite exactly as it would run on a NUCLEO board:

    pytest tests/system --target hw --port <that port> --interactive

When a test asks the person at the bench to ground a jumper or press the button,
this script does it by telling the simulator. Everything on the PC side of the
cable (serial transport, real sleeps, hardware limits, skips, the report) is
exercised; the STM32 drivers are not, because there is no STM32 here.

usage: hil_rehearsal.py [extra pytest arguments]
"""
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SIM = ROOT / "build" / "host" / "sim-nucleo_loopback"


def main():
    if not SIM.exists():
        sys.exit(f"{SIM} not built: run `make sim BOARD=nucleo_loopback`")
    sim = subprocess.Popen([str(SIM), "--pty"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    first = sim.stdout.readline().split()
    if len(first) != 2 or first[0] != "PTY":
        sys.exit("simulator did not open a pseudo-serial port")
    port = first[1]
    print(f"rehearsal: simulator is listening on {port}", flush=True)

    def bench(directive):
        """Do something to the simulated board, as a person would to a real one."""
        sim.stdin.write(directive + "\n")
        sim.stdin.flush()
        if sim.stdout.readline().strip() != "!ok":
            sys.exit(f"simulator refused {directive!r}")

    cmd = [sys.executable, "-u", "-m", "pytest", "-v", "-s", "tests/system",
           "--target", "hw", "--port", port, "--interactive", *sys.argv[1:]]
    run = subprocess.Popen(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
    disturbed = False
    for line in run.stdout:
        sys.stdout.write(line)
        sys.stdout.flush()
        pull = re.search(r">>> Unplug the OUTPUT end of the jumper for rail (\d+)", line)
        if pull:
            time.sleep(0.3)
            bench(f"!rail {pull.group(1)} tau 0")
            bench(f"!rail {pull.group(1)} scale 0")  # the wire now ties the ADC input to ground
            disturbed = True
        elif ">>> Press the blue USER button" in line:
            time.sleep(0.3)
            bench("!estop 1")
            time.sleep(0.2)
            bench("!estop 0")
        elif "::test_" in line and disturbed:  # next test: put the wires back
            for rail in range(3):
                bench(f"!rail {rail} scale 1000")
                bench(f"!rail {rail} tau 5")
            disturbed = False
    code = run.wait()
    sim.stdin.close()
    sim.wait(timeout=5)
    sys.exit(code)


if __name__ == "__main__":
    main()
