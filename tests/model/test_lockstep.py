"""Lockstep check of core/seq.c against the Python reference model.

Each seed builds a random board (1 to 4 rails, random limits and delays) and
2,000 ms of random stimulus: rails that ramp at different speeds, sag, spike or
never start; temperature excursions; e-stop presses; a host heartbeat that
sometimes stops; and commands at awkward moments. The C sequencer and the model
must agree on every field after every tick.

The mutation tests rebuild the sequencer with one rule deliberately broken and
require this same check to notice, which shows the check has teeth.
"""

import random
import subprocess
from pathlib import Path

import pytest

import seq_model as m

ROOT = Path(__file__).resolve().parents[2]
SEEDS = range(60)
TICKS = 2000


def make_cfg(rng):
    rails = []
    for _ in range(rng.randint(1, 4)):
        nominal = rng.choice([800, 1200, 1800, 3300, 5000])
        rails.append(dict(
            nominal=nominal,
            cfg=m.RailCfg(
                pg=nominal * 90 // 100,
                uv=0 if rng.random() < 0.1 else nominal * 85 // 100,
                ov=0 if rng.random() < 0.1 else nominal * 110 // 100,
                ramp_timeout=rng.randint(3, 40),
                on_delay=rng.randint(0, 12),
                off_delay=rng.randint(0, 8),
            ),
            tau=rng.choice([1, 1, 2, 3, 6]),
        ))
    cfg = m.Cfg(
        rails=[r["cfg"] for r in rails],
        fault_debounce=rng.randint(1, 4),
        pg_debounce=rng.randint(1, 3),
        ot_trip=850,
        hb_timeout=rng.choice([0, 0, 20, 50]),
    )
    return cfg, rails


def generate(seed):
    """Return (script text for the C driver, expected rows from the model, coverage)."""
    rng = random.Random(seed)
    cfg, rails = make_cfg(rng)
    model = m.SeqModel(cfg)
    n = len(rails)

    lines = [f"cfg {n} {cfg.fault_debounce} {cfg.pg_debounce} {cfg.ot_trip} {cfg.hb_timeout}"]
    for r in cfg.rails:
        lines.append(f"rail {r.pg} {r.uv} {r.ov} {r.ramp_timeout} {r.on_delay} {r.off_delay}")

    volts = [0.0] * n
    scale = [1.0] * n          # where each rail settles, relative to nominal
    glitch = [0] * n           # ticks left on a temporary sag or spike
    stuck = [False] * n
    hot = 0
    estop_left = 0
    kick_rate = rng.choice([0.5, 0.5, 0.03])
    expected = []
    seen_states, seen_faults = set(), set()

    for _ in range(TICKS):
        # --- command for this tick ---
        cmd = m.CMD_NONE
        roll = rng.random()
        if roll < 0.004:
            cmd = rng.choice([m.CMD_ON, m.CMD_OFF, m.CMD_CLEAR])   # any command, any time
        elif model.state == m.OFF and roll < 0.2:
            cmd = m.CMD_ON
            for r in range(n):          # each power-up gets its own trouble
                stuck[r] = rng.random() < 0.06
                scale[r] = rng.choice([1.0] * 8 + [0.89, 1.18])
                glitch[r] = 0
        elif model.state == m.ON and roll < 0.02:
            cmd = m.CMD_OFF
        elif model.state in (m.RAMP, m.DELAY) and roll < 0.008:
            cmd = m.CMD_OFF
        elif model.state == m.FAULT and roll < 0.1:
            cmd = m.CMD_CLEAR

        # --- the board ---
        for r in range(n):
            if glitch[r] == 0 and rng.random() < 0.004:
                glitch[r] = rng.randint(1, 6)
                scale[r] = rng.choice([0.5, 0.8, 0.86, 1.12, 1.3])
            elif glitch[r] > 0:
                glitch[r] -= 1
                if glitch[r] == 0:
                    scale[r] = 1.0
            target = rails[r]["nominal"] * scale[r] if (r in model.enabled and not stuck[r]) else 0.0
            volts[r] += (target - volts[r]) / rails[r]["tau"]
        if hot == 0 and rng.random() < 0.002:
            hot = rng.randint(1, 6)
        temp = 300 + rng.randint(-5, 5)
        if hot > 0:
            hot -= 1
            temp = 850 + rng.randint(0, 100)
        if estop_left == 0 and rng.random() < 0.0008:
            estop_left = rng.randint(1, 3)
        estop = estop_left > 0
        estop_left = max(0, estop_left - 1)
        kick = rng.random() < kick_rate

        mv = [max(0, min(65535, int(round(v)))) for v in volts]
        lines.append(" ".join(map(str, [cmd, int(estop), int(kick), temp] + mv)))

        result = model.command(cmd)
        model.tick(mv, temp, estop, kick)
        expected.append(model.snapshot(result))
        seen_states.add(model.state)
        seen_faults.add(model.fault.code)

    return "\n".join(lines) + "\n", expected, seen_states, seen_faults


def run_c(exe, script):
    out = subprocess.run([str(exe)], input=script, capture_output=True, text=True, timeout=60)
    assert out.returncode == 0, out.stderr
    return [[int(x) for x in line.split()] for line in out.stdout.splitlines()]


def first_mismatch(exe, seed):
    """None when C and model agree for the whole run, else (tick, expected, actual)."""
    script, expected, _, _ = generate(seed)
    actual = run_c(exe, script)
    if len(actual) != len(expected):
        return (min(len(actual), len(expected)), None, None)
    for tick, (exp, act) in enumerate(zip(expected, actual)):
        if exp != act:
            return (tick, exp, act)
    return None


@pytest.mark.parametrize("seed", SEEDS)
def test_c_matches_model(seed):
    exe = ROOT / "build/host/seq_lockstep"
    mismatch = first_mismatch(exe, seed)
    assert mismatch is None, (
        f"seed {seed}: first divergence at tick {mismatch[0]}\n"
        f"  model: {mismatch[1]}\n  C:     {mismatch[2]}"
    )


def test_stimulus_reaches_everything():
    """The random runs are only worth something if they visit every state and every fault."""
    states, faults = set(), set()
    for seed in SEEDS:
        _, _, s, f = generate(seed)
        states |= s
        faults |= f
    assert states == set(range(6)), [m.STATE_NAMES[s] for s in set(range(6)) - states]
    assert faults == set(range(7)), [m.FAULT_NAMES[f] for f in set(range(7)) - faults]


MUTATIONS = {
    1: "undervoltage trips one sample late",
    2: "shutdown turns rails off in the wrong order",
    3: "delays are one tick too long",
    4: "overvoltage ignored until power-good",
}


@pytest.mark.parametrize("mutation", sorted(MUTATIONS))
def test_broken_sequencer_is_caught(mutation):
    exe = ROOT / f"build/host/seq_lockstep_m{mutation}"
    caught = [seed for seed in SEEDS if first_mismatch(exe, seed) is not None]
    assert caught, f"mutation {mutation} ({MUTATIONS[mutation]}) was not detected by any seed"
    print(f"mutation {mutation} ({MUTATIONS[mutation]}): caught by {len(caught)}/{len(SEEDS)} seeds")
