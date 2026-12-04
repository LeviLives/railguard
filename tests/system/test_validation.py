"""Board validation suite: each test states a requirement, measures it through
the command interface, and records the number next to its limit.

Limits come from the board itself (CONF:RAIL?), so the same suite validates
any board definition, simulated or real."""

import time

import pytest

from railguard import DeviceError

UP_TIMEOUT_MS = 500


def power_up(dev):
    dev.seq_on()
    return dev.wait_state("ON", UP_TIMEOUT_MS)


def rails(dev):
    return [dev.rail_config(i) for i in range(dev.num_rails())]


def wait_for_fault(dev, deadline):
    """Hardware, interactive: poll until the operator has caused a fault."""
    while time.monotonic() < deadline:
        if dev.state() == "FAULT":
            return True
        time.sleep(0.02)
    return False


# ---------------------------------------------------------------- basics ----

def test_identity(dev, record):
    idn = dev.idn().split(",")
    record("identity fields", len(idn), "", "= 4", len(idn) == 4)
    assert idn[1] == "RailGuard"
    assert dev.state() == "OFF"
    assert dev.enable_mask() == 0
    assert dev.fault().code == 0
    if dev.is_sim:
        assert dev.banner.startswith("READY RailGuard")


def test_rails_are_off_at_rest(dev, record):
    dev.advance(50)
    for cfg, mv in zip(rails(dev), dev.volts()):
        record(f"{cfg.name} while off", mv, "mV", "< 10% of nominal", mv < cfg.nominal_mv // 10)


# ------------------------------------------------------------ sequencing ----

def test_power_up_sequence(dev, record):
    cfgs = rails(dev)
    took = power_up(dev)
    record("time to all rails good", took, "ms", f"<= {UP_TIMEOUT_MS}", took <= UP_TIMEOUT_MS)
    assert dev.enable_mask() == (1 << len(cfgs)) - 1
    assert dev.cycles() == 1

    tim = dev.timings()
    for i, cfg in enumerate(cfgs):
        en, pg, _ = tim[i]
        ramp = pg - en
        record(f"{cfg.name} ramp to power-good", ramp, "ms", f"< {cfg.ramp_timeout_ms}",
               0 < ramp < cfg.ramp_timeout_ms)
        if i + 1 < len(cfgs):
            gap = tim[i + 1][0] - pg
            want = max(cfg.on_delay_ms, 1)
            record(f"{cfg.name} good -> {cfgs[i + 1].name} enable", gap, "ms", f"= {want}", gap == want)

    dev.advance(50)  # let the rails settle
    for cfg, mv in zip(cfgs, dev.volts()):
        hi = cfg.ov_mv if cfg.ov_mv else cfg.nominal_mv * 110 // 100
        record(f"{cfg.name} settled voltage", mv, "mV", f"{cfg.pg_mv}..{hi}", cfg.pg_mv <= mv <= hi)
    assert dev.state() == "ON"
    assert dev.fault().code == 0


def test_power_down_is_reverse_order(dev, record):
    cfgs = rails(dev)
    power_up(dev)
    dev.seq_off()
    dev.wait_state("OFF", 500)
    assert dev.enable_mask() == 0
    tim = dev.timings()
    for i in range(len(cfgs) - 1, 0, -1):
        gap = tim[i - 1][2] - tim[i][2]
        want = max(cfgs[i].off_delay_ms, 1)
        record(f"{cfgs[i].name} off -> {cfgs[i - 1].name} off", gap, "ms", f"= {want}", gap == want)
    assert dev.fault().code == 0, "a commanded shutdown must not raise a fault"


def test_on_is_refused_unless_off(dev):
    power_up(dev)
    with pytest.raises(DeviceError) as err:
        dev.seq_on()
    assert err.value.code == 4
    assert dev.state() == "ON"


def test_soak_power_cycles(dev, record, soak_cycles):
    """Repeat the power cycle many times: no faults, and the timing never drifts."""
    totals = []
    for _ in range(soak_cycles):
        totals.append(power_up(dev))
        dev.seq_off()
        dev.wait_state("OFF", 500)
        dev.advance(50)  # let the rails discharge so every cycle starts from zero
    count, _ = dev.fault_log()
    record("power cycles completed", dev.cycles(), "", f"= {soak_cycles}", dev.cycles() == soak_cycles)
    record("faults during soak", count, "", "= 0", count == 0)
    spread = max(totals) - min(totals)
    record("power-up time spread", spread, "ms", "<= 2" if dev.is_sim else "<= 20",
           spread <= (2 if dev.is_sim else 20))


# ------------------------------------------------------------ protection ----

@pytest.mark.inject
def test_undervoltage_shuts_everything_down(dev, record, operator):
    cfgs = rails(dev)
    victim = len(cfgs) - 1 if dev.is_sim else 1
    if cfgs[victim].uv_mv == 0:
        pytest.skip("undervoltage check disabled on this rail")
    power_up(dev)
    dev.advance(30)
    if dev.is_sim:
        dev.sim_rail(victim, scale=0.5, tau_ms=1)  # hard sag to half of nominal
        dev.advance(10)
    else:
        # Not "pull the wire out": an unconnected ADC input floats and can keep reading high.
        deadline = operator(f"Unplug the OUTPUT end of the jumper for rail {victim} ({cfgs[victim].name}) "
                            "and touch it to a GND pin")
        assert wait_for_fault(dev, deadline), "no fault seen"

    assert dev.state() == "FAULT"
    f = dev.fault()
    assert (f.name, f.rail) == ("UV", victim)
    record(f"{cfgs[victim].name} voltage at trip", f.value, "mV", f"< {cfgs[victim].uv_mv}",
           f.value < cfgs[victim].uv_mv)
    assert dev.enable_mask() == 0, "every rail must be disabled"
    tim = dev.timings()
    same_tick = all(t[2] == f.t_ms for t in tim)
    record("rails dropped in the tick the fault latched", int(same_tick), "", "= 1", same_tick)
    if dev.is_sim:
        debounce, _ = dev.debounce()
        dev.clear_fault()
        dev.sim_rail(victim, scale=1.0, tau_ms=5)
        dev.advance(50)
        power_up(dev)
        dev.advance(30)
        t_inject = int(dev.cmd("SYST:UPT?"))
        dev.sim_rail(victim, scale=0.5, tau_ms=1)
        dev.advance(10)
        response = dev.fault().t_ms - t_inject + 1
        record("sag to shutdown", response, "ms", f"<= {debounce + 1}", response <= debounce + 1)


@pytest.mark.inject
def test_overvoltage_trips(dev, record):
    cfgs = rails(dev)
    if not dev.is_sim or cfgs[0].ov_mv == 0:
        pytest.skip("overvoltage cannot be produced on this board")
    power_up(dev)
    dev.advance(30)
    dev.sim_rail(0, scale=1.2, tau_ms=1)
    dev.advance(10)
    f = dev.fault()
    assert dev.state() == "FAULT" and (f.name, f.rail) == ("OV", 0)
    record(f"{cfgs[0].name} voltage at trip", f.value, "mV", f"> {cfgs[0].ov_mv}", f.value > cfgs[0].ov_mv)
    assert dev.enable_mask() == 0


@pytest.mark.inject
def test_rail_that_never_starts_times_out(dev, record):
    cfgs = rails(dev)
    if not dev.is_sim:
        pytest.skip("on hardware: start with one jumper removed and run test_undervoltage instead")
    dev.sim_rail(1, stuck=True)
    dev.seq_on()
    dev.wait_state("FAULT", 500)
    f = dev.fault()
    assert (f.name, f.rail) == ("RAMP_TIMEOUT", 1)
    tim = dev.timings()
    waited = f.t_ms - tim[1][0]
    record(f"{cfgs[1].name} gave up after", waited, "ms", f"= {cfgs[1].ramp_timeout_ms}",
           waited == cfgs[1].ramp_timeout_ms)
    assert tim[2][0] == -1, "the next rail must never be enabled"
    assert dev.enable_mask() == 0


@pytest.mark.inject
def test_over_temperature_trips(dev, record):
    if not dev.is_sim:
        pytest.skip("needs a heat source; simulator only")
    trip = int(dev.cmd("CONF:OT?")) / 10
    power_up(dev)
    dev.sim_temp(trip - 5)
    dev.advance(300)
    assert dev.state() == "ON", "must not trip below the limit"
    dev.sim_temp(trip + 5)
    dev.advance(300)
    f = dev.fault()
    assert dev.state() == "FAULT" and f.name == "OVERTEMP"
    record("temperature at trip", f.value / 10, "C", f">= {trip}", f.value / 10 >= trip)


@pytest.mark.inject
def test_emergency_stop(dev, record, operator):
    power_up(dev)
    if dev.is_sim:
        t0 = int(dev.cmd("SYST:UPT?"))
        dev.sim_estop(True)
        dev.advance(2)
        response = dev.fault().t_ms - t0 + 1
        record("e-stop to shutdown", response, "ms", "<= 1", response <= 1)
    else:
        assert not dev.estop_active(), "the button reads as pressed before anyone touched it"
        deadline = operator("Press the blue USER button (B1)")
        assert wait_for_fault(dev, deadline), "no fault seen"
    assert dev.state() == "FAULT" and dev.fault().name == "ESTOP"
    assert dev.enable_mask() == 0
    if dev.is_sim:
        assert dev.estop_active()
        dev.sim_estop(False)
        assert not dev.estop_active()
    else:
        # A person holds a button far longer than a test takes: wait until it is let go,
        # or the next test would start with the emergency stop still active.
        release_by = time.monotonic() + 10
        while dev.estop_active():
            assert time.monotonic() < release_by, "the button is still held down"
            time.sleep(0.02)
    assert dev.state() == "FAULT", "releasing the button must not clear the fault"


def test_heartbeat_watchdog(dev, record):
    """The host must keep saying it is alive; if it stops, the rails come down."""
    timeout_ms = 200
    dev.cmd(f"HB:TIM {timeout_ms}")
    power_up(dev)
    for _ in range(10):  # 10 kicks, 50 ms apart: stays up
        dev.advance(50)
        dev.cmd("HB:KICK")
    assert dev.state() == "ON"
    t_last = int(dev.cmd("SYST:UPT?"))
    dev.advance(timeout_ms + 100)  # host goes quiet
    f = dev.fault()
    assert dev.state() == "FAULT" and f.name == "HEARTBEAT"
    silent = f.t_ms - t_last
    tol = 2 if dev.is_sim else 30
    record("silence before shutdown", silent, "ms", f"{timeout_ms} +/- {tol}", abs(silent - timeout_ms) <= tol)
    assert dev.enable_mask() == 0


def test_fault_latches_until_cleared(dev):
    power_up(dev)
    dev.cmd("HB:TIM 20")  # then never send a heartbeat
    dev.advance(100)
    assert dev.state() == "FAULT"
    dev.cmd("HB:TIM 0")
    dev.advance(200)
    assert dev.state() == "FAULT", "a fault must not clear by itself"
    with pytest.raises(DeviceError) as err:
        dev.seq_on()
    assert err.value.code == 4
    dev.clear_fault()
    assert dev.state() == "OFF"
    total, log = dev.fault_log()
    assert total == 1 and log[0].name == "HEARTBEAT", "history must survive the clear"
    power_up(dev)


# ------------------------------------------------- interface robustness ----

def test_bad_input_is_rejected_cleanly(dev, record):
    cases = {
        "NOT:A:COMMAND": 1, "SEQ:ONN": 1,
        "MEAS:VOLT?": 2, "MEAS:VOLT? abc": 2, "MEAS:VOLT? 1,2": 2, "CONF:UV 0": 2,
        "MEAS:VOLT? 99": 3, "FAN:DUTY 1001": 3, "CONF:TOUT 0,0": 3, "HB:TIM -5": 3,
        "X" * 200: 5,
    }
    wrong = 0
    for line, code in cases.items():
        reply = dev.raw(line)
        if not reply.startswith(f"ERR {code} "):
            wrong += 1
            print(f"{line[:30]!r}: expected ERR {code}, got {reply!r}")
    record("malformed lines rejected with the right code", len(cases) - wrong, "", f"= {len(cases)}", wrong == 0)
    assert dev.state() == "OFF", "bad input must not change anything"
    assert dev.idn().split(",")[1] == "RailGuard", "and the interface must still answer"
    errors, last = map(int, dev.cmd("SYST:ERR?").split(","))
    assert errors >= len(cases) and last == 5


def test_limits_are_validated_and_locked_while_on(dev):
    cfg = dev.rail_config(0)
    for bad in (f"CONF:UV 0,{cfg.pg_mv}", f"CONF:PG 0,{cfg.uv_mv}", "CONF:UV 9,100"):
        assert dev.raw(bad).startswith("ERR 3"), bad
    if cfg.ov_mv:
        assert dev.raw(f"CONF:OV 0,{cfg.pg_mv}").startswith("ERR 3")
    dev.cmd(f"CONF:TOUT 0,{cfg.ramp_timeout_ms + 5}")
    assert dev.rail_config(0).ramp_timeout_ms == cfg.ramp_timeout_ms + 5
    power_up(dev)
    assert dev.raw(f"CONF:TOUT 0,{cfg.ramp_timeout_ms}").startswith("ERR 4"), "limits must be locked while on"
    dev.seq_off()
    dev.wait_state("OFF", 500)
    dev.reset()
    assert dev.rail_config(0) == cfg, "*RST restores board defaults"


# ---------------------------------------------------- telemetry and fan ----

def test_telemetry_statistics(dev, record):
    cfgs = rails(dev)
    power_up(dev)
    dev.advance(50)  # settle before measuring
    dev.cmd("MEAS:STAT:CLR")
    dev.advance(200)
    for i, cfg in enumerate(cfgs):
        st = dev.volt_stats(i)
        assert st["n"] >= 100
        assert st["min"] <= st["avg"] <= st["max"]
        ripple = st["max"] - st["min"]
        limit = cfg.nominal_mv // 20
        record(f"{cfg.name} min-to-max over 200 ms", ripple, "mV", f"<= {limit}", ripple <= limit)


def test_noise_does_not_cause_false_trips(dev, record):
    if not dev.is_sim:
        pytest.skip("noise injection is simulator only; the soak test covers real noise")
    dev.sim_noise(40)
    power_up(dev)
    dev.advance(3000)
    count, _ = dev.fault_log()
    record("false trips in 3 s with +/-40 mV noise", count, "", "= 0", count == 0 and dev.state() == "ON")


def test_fan_control(dev, record):
    temp = dev.temp_c()
    record("temperature reading", temp, "C", "-20..100", -20 <= temp <= 100)
    duty, mode = dev.fan()
    assert mode == "AUTO" and 0 <= duty <= 1000
    dev.cmd("FAN:DUTY 250")
    dev.advance(250)
    assert dev.fan() == (250, "FORCED"), "a forced duty must hold across thermal updates"
    dev.cmd("FAN:AUTO")
    assert dev.fan()[1] == "AUTO"
    if dev.is_sim:
        points = {30.0: 200, 52.5: 600, 76.0: 1000}
        for deg, want in points.items():
            dev.sim_temp(deg)
            dev.advance(200)
            got = dev.fan()[0]
            record(f"fan duty at {deg} C", got / 10, "%", f"{want / 10} +/- 1", abs(got - want) <= 10)
