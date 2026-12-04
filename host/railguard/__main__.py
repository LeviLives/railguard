"""Small command-line front end.

    python3 -m railguard --sim build/host/sim-refcard shell
    python3 -m railguard --port /dev/cu.usbmodem1103 status
    python3 -m railguard --port /dev/cu.usbmodem1103 monitor --seconds 10 > rails.csv
"""

import argparse
import sys

from . import open_serial, open_sim


def main():
    ap = argparse.ArgumentParser(prog="railguard")
    target = ap.add_mutually_exclusive_group(required=True)
    target.add_argument("--sim", metavar="EXE", help="path to a simulator binary")
    target.add_argument("--port", help="serial port of the board")
    sub = ap.add_subparsers(dest="action", required=True)
    sub.add_parser("status", help="print state, voltages, temperature and fault")
    sub.add_parser("shell", help="type protocol commands by hand ('!run 50' advances the simulator)")
    mon = sub.add_parser("monitor", help="log telemetry as CSV")
    mon.add_argument("--seconds", type=float, default=5.0)
    mon.add_argument("--period-ms", type=int, default=100)
    args = ap.parse_args()

    dev = open_sim(args.sim) if args.sim else open_serial(args.port)
    try:
        if args.action == "status":
            print("id:      ", dev.idn())
            print("state:   ", dev.cmd("SEQ:STAT?"))
            names = [dev.rail_config(i).name for i in range(dev.num_rails())]
            print("rails:   ", ", ".join(f"{n} {v} mV" for n, v in zip(names, dev.volts())))
            print("temp:    ", f"{dev.temp_c():.1f} C, fan {dev.fan()[0] / 10:.1f}% ({dev.fan()[1]})")
            f = dev.fault()
            print("fault:   ", f.name if f.code == 0 else f"{f.name} rail {f.rail} value {f.value} at {f.t_ms} ms")
        elif args.action == "shell":
            for line in sys.stdin:
                line = line.strip()
                if line:
                    print(dev.raw(line))
        elif args.action == "monitor":
            names = [dev.rail_config(i).name for i in range(dev.num_rails())]
            print(",".join(["t_ms", "state"] + [f"{n}_mV" for n in names] + ["temp_C", "fan_permille"]))
            steps = int(args.seconds * 1000 / args.period_ms)
            for _ in range(steps):
                row = [dev.cmd("SYST:UPT?"), dev.state()] + list(map(str, dev.volts()))
                row += [f"{dev.temp_c():.1f}", str(dev.fan()[0])]
                print(",".join(row), flush=True)
                dev.advance(args.period_ms)
    finally:
        dev.close()


if __name__ == "__main__":
    main()
