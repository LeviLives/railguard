"""Reference model of the RailGuard power sequencer.

Written from docs/design.md, not from core/seq.c, so that a mistake in one is
unlikely to be repeated in the other. test_lockstep.py feeds both the same
inputs and compares their state after every 1 ms tick.
"""

from dataclasses import dataclass, field

OFF, RAMP, DELAY, ON, SHUTDOWN, FAULT = range(6)
STATE_NAMES = ["OFF", "RAMP", "DELAY", "ON", "SHUTDOWN", "FAULT"]

F_NONE, F_ESTOP, F_OVERTEMP, F_OV, F_UV, F_HEARTBEAT, F_RAMP_TIMEOUT = range(7)
FAULT_NAMES = ["NONE", "ESTOP", "OVERTEMP", "OV", "UV", "HEARTBEAT", "RAMP_TIMEOUT"]

CMD_NONE, CMD_ON, CMD_OFF, CMD_CLEAR = range(4)


@dataclass
class RailCfg:
    pg: int
    uv: int            # 0 = undervoltage check off
    ov: int            # 0 = overvoltage check off
    ramp_timeout: int
    on_delay: int
    off_delay: int


@dataclass
class Cfg:
    rails: list
    fault_debounce: int = 3
    pg_debounce: int = 2
    ot_trip: int = 850
    hb_timeout: int = 0   # 0 = heartbeat check off


@dataclass
class Fault:
    code: int = F_NONE
    rail: int = -1
    value: int = 0
    t: int = 0


def wait_ticks(delay_ms):
    """Ticks to let pass before acting, so the action lands delay_ms after the event (minimum 1)."""
    return max(delay_ms, 1) - 1


@dataclass
class SeqModel:
    cfg: Cfg
    state: int = OFF
    idx: int = 0
    enabled: set = field(default_factory=set)
    good: set = field(default_factory=set)
    t: int = 0
    countdown: int = 0
    pg_run: int = 0
    hot_run: int = 0
    hb_age: int = 0
    fault: Fault = field(default_factory=Fault)
    fault_total: int = 0
    cycles: int = 0

    def __post_init__(self):
        self._reset_run()

    def _reset_run(self):
        n = len(self.cfg.rails)
        self.t_en = [-1] * n
        self.t_pg = [-1] * n
        self.t_dis = [-1] * n
        self.low_run = [0] * n
        self.high_run = [0] * n
        self.pg_run = 0
        self.hot_run = 0
        self.hb_age = 0
        self.countdown = 0
        self.good = set()

    # --- commands: applied between ticks; return 0 = accepted, 1 = wrong state ---

    def command(self, cmd):
        if cmd == CMD_ON:
            if self.state != OFF:
                return 1
            self._reset_run()
            self.idx = 0
            self.enabled = {0}
            self.t_en[0] = self.t
            self.state = RAMP
        elif cmd == CMD_OFF:
            if self.state in (RAMP, DELAY, ON):
                self.state = SHUTDOWN
                self.countdown = 0
                self.good = set()
        elif cmd == CMD_CLEAR:
            if self.state == FAULT:
                self.fault = Fault()
                self.state = OFF
        return 0

    # --- one millisecond ---

    def tick(self, mv, temp, estop, kick):
        if self.state in (RAMP, DELAY, ON):
            tripped = self._protect(mv, temp, estop, kick)
        else:
            tripped = False

        if not tripped:
            if self.state == RAMP:
                self._ramp(mv)
            elif self.state == DELAY:
                self._delay()
            elif self.state == SHUTDOWN:
                self._shutdown()
        self.t += 1

    def _trip(self, code, rail, value):
        self.fault = Fault(code, rail, value, self.t)
        self.fault_total += 1
        for r in self.enabled:
            self.t_dis[r] = self.t
        self.enabled = set()
        self.good = set()
        self.state = FAULT
        return True

    def _protect(self, mv, temp, estop, kick):
        c = self.cfg
        if estop:
            return self._trip(F_ESTOP, -1, 0)

        if temp >= c.ot_trip:
            self.hot_run += 1
            if self.hot_run >= c.fault_debounce:
                return self._trip(F_OVERTEMP, -1, temp)
        else:
            self.hot_run = 0

        for r, rc in enumerate(c.rails):
            if r in self.enabled and rc.ov:
                if mv[r] > rc.ov:
                    self.high_run[r] += 1
                    if self.high_run[r] >= c.fault_debounce:
                        return self._trip(F_OV, r, mv[r])
                else:
                    self.high_run[r] = 0
            if r in self.good and rc.uv:
                if mv[r] < rc.uv:
                    self.low_run[r] += 1
                    if self.low_run[r] >= c.fault_debounce:
                        return self._trip(F_UV, r, mv[r])
                else:
                    self.low_run[r] = 0

        if c.hb_timeout:
            if kick:
                self.hb_age = 0
            else:
                self.hb_age += 1
                if self.hb_age >= c.hb_timeout:
                    return self._trip(F_HEARTBEAT, -1, self.hb_age)
        return False

    def _ramp(self, mv):
        rc = self.cfg.rails[self.idx]
        self.pg_run = self.pg_run + 1 if mv[self.idx] >= rc.pg else 0
        if self.pg_run >= self.cfg.pg_debounce:
            self.good.add(self.idx)
            self.low_run[self.idx] = 0
            self.t_pg[self.idx] = self.t
            if self.idx == len(self.cfg.rails) - 1:
                self.state = ON
                self.cycles += 1
            else:
                self.state = DELAY
                self.countdown = wait_ticks(rc.on_delay)
            return
        if self.t - self.t_en[self.idx] >= rc.ramp_timeout:
            self._trip(F_RAMP_TIMEOUT, self.idx, mv[self.idx])

    def _delay(self):
        if self.countdown:
            self.countdown -= 1
            return
        self.idx += 1
        self.enabled.add(self.idx)
        self.t_en[self.idx] = self.t
        self.pg_run = 0
        self.state = RAMP

    def _shutdown(self):
        if self.countdown:
            self.countdown -= 1
            return
        if self.enabled:
            last = max(self.enabled)
            self.enabled.discard(last)
            self.t_dis[last] = self.t
            self.countdown = wait_ticks(self.cfg.rails[last].off_delay)
        if not self.enabled:
            self.state = OFF
            self.countdown = 0

    # --- snapshot in the same layout tests/model/lockstep_main.c prints ---

    def snapshot(self, cmd_result):
        mask = lambda rails: sum(1 << r for r in rails)
        idx = self.idx if self.state in (RAMP, DELAY) else -1
        row = [cmd_result, self.state, idx, mask(self.enabled), mask(self.good),
               self.fault.code, self.fault.rail, self.fault.value, self.fault.t,
               self.fault_total, self.cycles]
        for r in range(len(self.cfg.rails)):
            row += [self.t_en[r], self.t_pg[r], self.t_dis[r]]
        return row
