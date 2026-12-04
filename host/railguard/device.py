"""One Device class for both targets.

    dev = open_sim("build/host/sim-refcard")        # simulated board
    dev = open_serial("/dev/cu.usbmodem1103")       # NUCLEO-F446RE over ST-Link USB

Everything goes through the text protocol in docs/protocol.md. The only
difference between the targets is time and fault injection: the simulator
advances time on request and can break rails on command; on real hardware
time is the wall clock and faults are caused by hand.
"""

import subprocess
import time
from dataclasses import dataclass

FAULT_NAMES = ["NONE", "ESTOP", "OVERTEMP", "OV", "UV", "HEARTBEAT", "RAMP_TIMEOUT"]


class DeviceError(RuntimeError):
    """The device answered ERR <code> <name>."""

    def __init__(self, command, reply):
        super().__init__(f"{command!r} -> {reply}")
        parts = reply.split()
        self.code = int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else 0
        self.reply = reply


@dataclass
class RailConfig:
    name: str
    nominal_mv: int
    pg_mv: int
    uv_mv: int
    ov_mv: int
    ramp_timeout_ms: int
    on_delay_ms: int
    off_delay_ms: int


@dataclass
class Fault:
    code: int
    rail: int
    value: int
    t_ms: int

    @property
    def name(self):
        return FAULT_NAMES[self.code] if 0 <= self.code < len(FAULT_NAMES) else "?"


class _SimTransport:
    is_sim = True

    def __init__(self, exe):
        self.proc = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     text=True, bufsize=1)
        self.banner = self.proc.stdout.readline().strip()

    def exchange(self, line):
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()
        reply = self.proc.stdout.readline()
        if reply == "":
            raise RuntimeError("simulator exited")
        return reply.rstrip("\n")

    def advance(self, ms):
        if self.exchange(f"!run {int(ms)}") != "!ok":
            raise RuntimeError("simulator rejected !run")

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=5)


class _SerialTransport:
    is_sim = False

    def __init__(self, port, baud=115200, timeout=1.0):
        import serial  # pyserial; only needed for real hardware

        self.ser = serial.Serial(port, baud, timeout=timeout)
        self.banner = ""
        self.sync()

    def sync(self):
        """End any half-typed line left in the board's buffer and discard whatever it answers.

        An empty line gets no reply from the firmware, so this cannot be an ordinary exchange."""
        self.ser.write(b"\n")
        time.sleep(0.1)
        self.ser.reset_input_buffer()

    def exchange(self, line):
        self.ser.write((line + "\n").encode("ascii"))
        reply = self.ser.readline().decode("ascii", errors="replace")
        if not reply.endswith("\n"):
            raise TimeoutError(f"no reply to {line!r}")
        return reply.strip()

    def advance(self, ms):
        time.sleep(ms / 1000.0)

    def close(self):
        self.ser.close()


class Device:
    def __init__(self, transport):
        self._t = transport

    # --- plumbing ---

    @property
    def is_sim(self):
        return self._t.is_sim

    @property
    def banner(self):
        return self._t.banner

    def raw(self, command):
        """Send one line, return the reply exactly as received (including ERR replies)."""
        return self._t.exchange(command)

    def cmd(self, command):
        """Send one line; raise DeviceError on an ERR reply."""
        reply = self.raw(command)
        if reply.startswith("ERR"):
            raise DeviceError(command, reply)
        return reply

    def advance(self, ms):
        """Let ms milliseconds pass (simulated time, or a real sleep on hardware)."""
        self._t.advance(ms)

    def close(self):
        self._t.close()

    # --- identity and configuration ---

    def idn(self):
        return self.cmd("*IDN?")

    def reset(self):
        self.cmd("*RST")

    def num_rails(self):
        return int(self.cmd("CONF:NRAIL?"))

    def rail_config(self, rail):
        f = self.cmd(f"CONF:RAIL? {rail}").split(",")
        return RailConfig(f[0], *map(int, f[1:]))

    def debounce(self):
        fault, pg = map(int, self.cmd("CONF:DEB?").split(","))
        return fault, pg

    # --- sequencer ---

    def seq_on(self):
        self.cmd("SEQ:ON")

    def seq_off(self):
        self.cmd("SEQ:OFF")

    def state(self):
        """State name without the rail index, e.g. "RAMP"."""
        return self.cmd("SEQ:STAT?").split(",")[0]

    def enable_mask(self):
        return int(self.cmd("SEQ:EN?"))

    def cycles(self):
        return int(self.cmd("SEQ:CYC?"))

    def timings(self):
        """Per rail: (enabled, power-good, disabled) in ms since boot, -1 if it has not happened."""
        return [tuple(map(int, rail.split(","))) for rail in self.cmd("SEQ:TIM?").split(";")]

    def wait_state(self, wanted, timeout_ms):
        """Step 1 ms at a time until the state matches. Returns ms waited; raises on timeout."""
        waited = 0
        while True:
            state = self.state()
            if state == wanted:
                return waited
            if waited >= timeout_ms:
                raise TimeoutError(f"still {state} after {timeout_ms} ms, wanted {wanted}")
            self.advance(1)
            waited += 1

    # --- measurements ---

    def volts(self):
        return [int(v) for v in self.cmd("MEAS:VOLT:ALL?").split(",")]

    def volt_stats(self, rail):
        mn, mx, avg, n = map(int, self.cmd(f"MEAS:STAT? {rail}").split(","))
        return dict(min=mn, max=mx, avg=avg, n=n)

    def temp_c(self):
        return int(self.cmd("MEAS:TEMP?")) / 10.0

    def fan(self):
        duty, mode = self.cmd("FAN:DUTY?").split(",")
        return int(duty), mode

    # --- faults ---

    def estop_active(self):
        """True while the emergency-stop input is asserted (the button is held down)."""
        return self.cmd("SYST:ESTOP?") == "1"

    def fault(self):
        f = self.cmd("FAULT?").split(",")
        return Fault(*map(int, f[:4]))

    def fault_log(self):
        parts = self.cmd("FAULT:LOG?").split(";")
        return int(parts[0]), [Fault(*map(int, p.split(","))) for p in parts[1:]]

    def clear_fault(self):
        self.cmd("FAULT:CLR")

    # --- fault injection (simulator only) ---

    def _sim(self, directive):
        if not self.is_sim:
            raise NotImplementedError("fault injection is only available on the simulator")
        if self._t.exchange(directive) != "!ok":
            raise RuntimeError(f"simulator rejected {directive!r}")

    def sim_rail(self, rail, *, scale=None, tau_ms=None, stuck=None):
        if scale is not None:
            self._sim(f"!rail {rail} scale {int(scale * 1000)}")
        if tau_ms is not None:
            self._sim(f"!rail {rail} tau {int(tau_ms)}")
        if stuck is not None:
            self._sim(f"!rail {rail} stuck {int(stuck)}")

    def sim_temp(self, deg_c):
        self._sim(f"!temp {int(round(deg_c * 10))}")

    def sim_estop(self, pressed):
        self._sim(f"!estop {int(pressed)}")

    def sim_noise(self, mv):
        self._sim(f"!noise {int(mv)}")


def open_sim(exe):
    return Device(_SimTransport(exe))


def open_serial(port, baud=115200):
    return Device(_SerialTransport(port, baud))
