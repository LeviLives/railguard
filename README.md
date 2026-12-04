# RailGuard: power sequencing and health monitoring firmware for an STM32

RailGuard is firmware for the small helper chip that looks after a circuit board: it turns the board's power supplies ("rails") on in the right order, watches their voltages and the temperature, runs the fan, and shuts everything down safely the moment something is wrong. Servers and accelerator cards have a chip like this, usually called a Board Management Controller (BMC).

It targets an STM32F446RE microcontroller (the NUCLEO-F446RE board) and is written in C against the chip's registers directly, with no vendor driver library. The same firmware logic also runs on a PC inside a simulated board, which is how it is tested.

> **Status: tested on a PC, not yet run on the board.** Every test below runs against the simulator. The firmware cross-compiles for the STM32 (7 KB of flash) and its image passes static checks, but it has **not been flashed to hardware yet**, so nothing here is a hardware measurement. The first board bring-up is the next step: see [`docs/bringup.md`](docs/bringup.md).

## What it does

- **Power-up in order.** Enables rail 0, waits until its voltage is good, waits a set delay, then enables the next rail. Powers down in reverse order.
- **Fault protection.** Overvoltage, undervoltage, a rail that never comes up, over-temperature, an emergency-stop input, and a host that stops sending heartbeats. Any fault drops every rail in the same 1 ms tick and stays latched until a person clears it.
- **Telemetry.** Rail voltages, min/max/average, the chip temperature, timestamps of every enable and power-good event, and a log of the last 8 faults.
- **Fan control.** Pulse-Width Modulation (PWM) duty follows temperature along a straight line between two set points.
- **Text command interface.** 38 commands over a serial port, in the style test equipment uses (`SEQ:ON`, `MEAS:VOLT? 0`, `FAULT?`). See [`docs/protocol.md`](docs/protocol.md).
- **Self-protection.** A hardware watchdog timer resets the chip if the firmware ever hangs, and the firmware reports why it last restarted.

## How it is built

```
                 +--------------------------------------------+
  serial text -->|  core/  (plain C, no hardware access)      |
                 |  cmd -> app -> seq (sequencer + faults)    |
                 |               telem, fan, ring, fmt        |
                 +---------------------+----------------------+
                                       | hal.h (15 functions)
                    +------------------+-------------------+
                    |                                      |
          port/stm32f446/                            port/sim/
          registers, interrupts,                     a simulated board:
          startup code, linker script                rails that ramp, noise,
          (runs on the chip)                         injectable faults (runs on a PC)
```

| Path | Purpose |
|---|---|
| `core/seq.c` | The sequencer and fault manager: a state machine that runs once per millisecond |
| `core/cmd.c`, `core/app.c` | Command parser and the main loop that ties everything together |
| `core/telem.c`, `core/fan.c` | Converting Analog-to-Digital Converter (ADC) counts to millivolts and degrees; the fan curve |
| `core/hal.h` | Hardware Abstraction Layer (HAL): the only functions the core may call to touch hardware |
| `port/stm32f446/` | The STM32 side: `startup.c` (vector table, reset code), `linker.ld`, `hal_stm32.c` (drivers) |
| `port/sim/` | The PC side: a simulated board and a stdin/stdout front end |
| `boards/` | Tables describing a board's rails and limits. `refcard` is an imaginary 3.3 V / 1.8 V / 0.8 V card; `nucleo_loopback` is a bare Nucleo with three jumper wires |
| `host/railguard/` | Python library and command-line tool that talk to the firmware (simulator or serial port) |
| `tests/` | Unit tests in C, a model-based test, and the validation suite |
| `tools/check_elf.py` | Static checks on the compiled firmware image |
| `tools/hil_rehearsal.py` | Rehearses the hardware test run without a board |

The rules the sequencer follows are written down in [`docs/design.md`](docs/design.md).

## How it is tested

| Layer | What runs | Result |
|---|---|---|
| Unit tests | Each core module in C, built with AddressSanitizer and UndefinedBehaviorSanitizer (compiler checks for memory and arithmetic bugs) | 11,779 checks pass |
| Fuzzing | 200,000 random and malformed command lines with faults injected at random, checking safety rules after every line (for example "a latched fault means every enable pin is low") | 0 violations |
| Model-based test | The C sequencer and a separately written Python model get the same random inputs for 60 runs of 2,000 ticks each. Their state must match on every tick | 120,000 ticks match |
| Mutation check | Four deliberately broken sequencers (for example "power down in the wrong order") go through the same test | all 4 caught |
| Validation suite | 18 tests written like a bench test plan: sequence timing, each fault, a 200-cycle power-cycling soak, noise immunity, bad input. Writes a pass/fail report with every measurement | 18 pass on the simulated card; 17 pass and 1 is skipped on the simulated loopback board (it has no overvoltage check) |
| Hardware-run rehearsal | The suite's hardware command line, run against the simulator in real time on a pseudo-serial port, with a script playing the person at the bench. Checks the PC side of the cable before a board exists | 14 pass, 4 skipped (cannot be produced on the loopback wiring) |
| Firmware image | `tools/check_elf.py` reads the compiled ARM binary: vector table position and contents, stack pointer, memory map, no unexpected library code | 346 checks pass |

The validation suite talks to the firmware only through the serial protocol, so the same file runs against the simulator or a real board (`--target sim` or `--target hw`). Example reports are in [`reports/`](reports/).

**A bug the tests found.** The first version gave the first rail 1 ms less time to come up than the others before declaring a timeout, because it counted ticks instead of measuring from the moment the rail was enabled. The validation test "a rail that never starts times out" exposed the mismatch. The fix measures from the enable timestamp for every rail, and the Python model and the unit test were updated to pin that rule down.

## Running it

You need a C compiler, `make`, and Python 3.10+ with `pytest`.

```bash
make test        # unit tests, fuzzing, model test, validation suite on both simulated boards
```

```bash
make rehearse    # the hardware test run, against a real-time simulator on a pseudo-serial port
```

Talk to the simulated card by hand (`!run 60` advances simulated time by 60 ms):

```bash
make sim
PYTHONPATH=host python3 -m railguard --sim build/host/sim-refcard shell
```

What you type, and what comes back:

| You type | Reply | Meaning |
|---|---|---|
| `SEQ:ON` | `OK` | start the power-up sequence |
| `!run 60` | `!ok` | let 60 ms pass in the simulator |
| `SEQ:STAT?` | `ON` | all three rails are up |
| `MEAS:VOLT:ALL?` | `3298,1799,790` | rail voltages in millivolts (the last rail is still settling) |
| `SEQ:TIM?` | `0,12,-1;22,34,-1;39,51,-1` | per rail: enabled at, power-good at, disabled at (ms; -1 = not yet) |

Build the firmware (needs `arm-none-eabi-gcc`; the Makefile also finds the copy bundled with STM32CubeIDE on macOS):

```bash
make firmware firmware-check
```

## On the board

The `nucleo_loopback` board needs only a NUCLEO-F446RE and three jumper wires. Each "rail" is an output pin wired straight back to an ADC input, so moving a wire to ground is a real undervoltage fault. Wiring, flashing and running the suite on hardware are in [`docs/bringup.md`](docs/bringup.md).

## Roadmap

1. **First bring-up on the Nucleo.** Flash it, run the validation suite with `--target hw`, and add the hardware report here.
2. **Measure, not just assert.** Check the sequence timing and the PWM frequency and duty with a logic analyser or oscilloscope, and compare with what the firmware reports.
3. **Real rails.** Drive load switches or regulators with proper voltage dividers instead of the loopback wires.
4. **Continuous Integration (CI) on hardware.** Run the suite on a board from a self-hosted runner.

## How this was built

I'm building this with AI pair programming (Claude Code). The AI wrote most of this first version: the firmware core, the STM32 port, the simulator and the tests, to a specification we worked out from what board-management firmware does. I'm learning it piece by piece ([`docs/learning_path.md`](docs/learning_path.md)) and doing the hardware bring-up and measurements myself.

## Glossary

| Term | Meaning |
|---|---|
| Rail | One power supply voltage on a board (for example 3.3 V) |
| Power-good | The moment a rail's voltage has risen above its "good" threshold |
| Sequencing | Turning rails on and off in a required order with required delays |
| BMC (Board Management Controller) | A small processor that manages power, cooling and health on a board |
| MCU (Microcontroller Unit) | A small computer on one chip, here the STM32F446RE |
| ADC (Analog-to-Digital Converter) | Turns a voltage into a number the firmware can read |
| PWM (Pulse-Width Modulation) | Switching a pin on and off quickly; the fraction of time it is on sets the average power |
| UART (Universal Asynchronous Receiver-Transmitter) | The serial port |
| HAL (Hardware Abstraction Layer) | A thin layer of functions that hides the hardware from the rest of the code |
| Watchdog | A timer that resets the chip unless the firmware keeps restarting it |
| Debounce | Requiring several bad readings in a row before acting, so one noisy sample does not cause a shutdown |
| Fuzzing | Throwing large amounts of random input at code to find crashes and rule violations |
| ELF (Executable and Linkable Format) | The file format of the compiled firmware |
| Vector table | The list at the start of the firmware telling the processor where to start and which function handles each interrupt |
