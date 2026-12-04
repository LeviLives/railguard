"""Validation suite plumbing.

The same tests run against two targets:

    pytest tests/system --target sim --board refcard            (default)
    pytest tests/system --target hw  --port /dev/cu.usbmodemXXXX

Tests that need a fault to be injected run automatically on the simulator.
On hardware they are skipped unless --interactive is given, in which case the
test prints what to do (ground a jumper, press the button) and waits for it.

Every measurement a test records ends up in reports/validation-<target>.md.
"""

import sys
import time
from datetime import datetime
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host"))

from railguard import open_serial, open_sim  # noqa: E402

_rows = []
_hw_idn = ""  # what the device on the serial port says it is


def pytest_addoption(parser):
    parser.addoption("--target", choices=["sim", "hw"], default="sim")
    parser.addoption("--board", default="refcard", help="simulator board: refcard or nucleo_loopback")
    parser.addoption("--port", default=None, help="serial port of the real board")
    parser.addoption("--interactive", action="store_true", help="hardware: run tests that need a person")
    parser.addoption("--cycles", type=int, default=None, help="power cycles in the soak test")


def pytest_configure(config):
    config.addinivalue_line("markers", "inject: needs a fault injected (automatic on sim, by hand on hardware)")


@pytest.fixture
def dev(request):
    cfg = request.config
    if cfg.getoption("--target") == "sim":
        exe = ROOT / "build" / "host" / f"sim-{cfg.getoption('--board')}"
        if not exe.exists():
            pytest.exit(f"{exe} not built: run `make sim BOARD={cfg.getoption('--board')}`", returncode=2)
        d = open_sim(exe)
    else:
        port = cfg.getoption("--port")
        if not port:
            pytest.exit("--target hw needs --port", returncode=2)
        d = open_serial(port)  # also clears any half-typed line left in the board's buffer
        d.cmd("*RST")
        global _hw_idn
        _hw_idn = d.idn()
    interactive = cfg.getoption("--interactive")
    if request.node.get_closest_marker("inject") and not d.is_sim and not interactive:
        d.close()
        pytest.skip("needs a fault injected by hand: rerun with --interactive")
    yield d
    try:
        if not d.is_sim:
            d.raw("*RST")
    finally:
        d.close()


@pytest.fixture
def operator(dev):
    """Ask the person at the bench to do something (hardware, --interactive only)."""

    def ask(instruction, seconds=15):
        print(f"\n>>> {instruction} (within {seconds} s)", flush=True)
        return time.monotonic() + seconds

    return ask


@pytest.fixture
def record(request):
    """record(metric, value, unit, limit, ok) -> adds a row to the report and asserts ok."""

    def _record(metric, value, unit, limit, ok):
        _rows.append((request.node.name, metric, value, unit, limit, bool(ok)))
        assert ok, f"{metric}: {value} {unit}, limit {limit}"

    return _record


@pytest.fixture
def soak_cycles(request, dev):
    n = request.config.getoption("--cycles")
    return n if n is not None else (200 if dev.is_sim else 20)


def pytest_sessionfinish(session, exitstatus):
    if not _rows:
        return
    cfg = session.config
    target = cfg.getoption("--target")
    # A "hw" run against tools/hil_rehearsal.py is still a simulator: say so, and never file it as hardware.
    rehearsal = target == "hw" and _hw_idn.split(",")[2:3] != [] and _hw_idn.split(",")[2].endswith("-sim")
    now = datetime.now()
    if target == "sim":
        name = f"validation-sim-{cfg.getoption('--board')}.md"
        title = f"sim ({cfg.getoption('--board')})"
        note = "Simulated board: these numbers check the firmware logic, not real hardware."
    elif rehearsal:
        name = "validation-rehearsal.md"
        title = "rehearsal (simulated board on a pseudo-serial port)"
        note = ("Rehearsal of the hardware run: the test tools' hardware code path against the simulator "
                "running in real time. No real hardware was involved.")
    else:
        name = f"validation-hw-{now:%Y%m%d-%H%M%S}.md"
        title = f"hw ({cfg.getoption('--port')})"
        note = f"Measured on the board ({_hw_idn}), {now:%Y-%m-%d %H:%M}."
    out = ROOT / "reports"
    out.mkdir(exist_ok=True)
    failed = sum(1 for r in _rows if not r[5])
    lines = [
        f"# RailGuard validation report: {title}",
        "",
        f"{len(_rows)} measurements, {failed} outside limits. {note}",
        "",
        "| Test | Measurement | Value | Limit | Result |",
        "|---|---|---:|---|---|",
    ]
    for test, metric, value, unit, limit, ok in _rows:
        lines.append(f"| {test.removeprefix('test_')} | {metric} | {value} {unit} | {limit} | {'pass' if ok else 'FAIL'} |")
    (out / name).write_text("\n".join(lines) + "\n")
