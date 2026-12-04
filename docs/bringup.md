# First run on the board

**Nothing in this file has been done yet.** The firmware has only run in the simulator. This is the plan for the first run on real hardware, and the place to write down what actually happens.

What is already known to work before you plug anything in:

- the firmware logic (all PC tests);
- the firmware image layout (`make firmware-check`);
- the PC side of the hardware test run: `make rehearse` runs the exact hardware command line against a real-time simulator on a pseudo-serial port.

What the first run will actually test: `port/stm32f446/` (the start-up code and the drivers that touch the chip's registers). Expect to find at least one mistake there. That is normal for a first bring-up, and finding and fixing it is the interesting part.

## You need

- NUCLEO-F446RE board and its USB cable
- 3 jumper wires (male to male)
- `pip install pyserial pytest`
- STM32CubeIDE installed (the Makefile uses its compiler and its flashing tool)

## 1. Wire it

Each "rail" is an output pin looped back into an Analog-to-Digital Converter (ADC) input. All six pins are on the Arduino-style headers.

| Wire | From (output) | To (ADC input) | Rail |
|---|---|---|---|
| 1 | D7 | A0 | LB0 |
| 2 | D8 | A1 | LB1 |
| 3 | D9 | A2 | LB2 |

To cause an undervoltage fault on purpose, unplug a wire from its **D** pin and touch that end to a GND pin, so the ADC input is held at 0 V. Do not just pull the wire out: an ADC input connected to nothing floats and can keep reading high. Never connect a D pin itself to GND while it is driven high.

Optional: the fan output is a 1 kHz Pulse-Width Modulation (PWM) signal on D6. An LED driver stage or an oscilloscope probe can go there.

## 2. Build and flash

```bash
make firmware firmware-check
```

```bash
make flash
```

`make flash` uses `STM32_Programmer_CLI` over the board's built-in debugger (ST-Link). The green LED (LD2) should be **off** afterwards: rails off, no fault.

## 3. First contact

Find the serial port:

```bash
ls /dev/cu.usbmodem*
```

Ask the board who it is (replace the port name with yours):

```bash
PYTHONPATH=host python3 -m railguard --port /dev/cu.usbmodem1103 status
```

Expected: identity `LeviGuo,RailGuard,nucleo-loopback-stm32f446,0.1.0`, state `OFF`, three rails near 0 mV, a temperature somewhere around room temperature to 40 C (the sensor is inside the chip and is only accurate to a few degrees), fault `NONE`.

If this works, the clock, the serial port in both directions, the interrupt handlers, the ADC and the start-up code are all basically alive.

## 4. Try it by hand

```bash
PYTHONPATH=host python3 -m railguard --port /dev/cu.usbmodem1103 shell
```

| Type | Expect |
|---|---|
| `SEQ:ON` | `OK`, and the green LED turns on |
| `SEQ:STAT?` | `ON` |
| `MEAS:VOLT:ALL?` | three values near 3300 |
| `SEQ:TIM?` | three groups of timestamps; the second rail enabled 10 ms after the first was good |
| (unplug wire 2 from D8 and touch that end to a GND pin) then `FAULT?` | `4,1,...,UV`, and the LED blinks |
| `FAULT:CLR` (wire back in D8 first) | `OK`, LED off |
| `SYST:ESTOP?` while holding the blue button | `1` |
| `SYST:BOOT?` after pressing the black reset button | `RESET_PIN` |

## 5. Run the validation suite

Automatic tests only:

```bash
make hil PORT=/dev/cu.usbmodem1103
```

With the tests that need you to ground a wire and press the button (`-s` shows the prompts):

```bash
python3 -m pytest -v -s tests/system --target hw --port /dev/cu.usbmodem1103 --interactive
```

A longer soak, 1,000 power cycles:

```bash
python3 -m pytest -v tests/system --target hw --port /dev/cu.usbmodem1103 -k soak --cycles 1000
```

In the rehearsal 14 tests pass and 4 are skipped (overvoltage, a rail that never starts, over-temperature and noise injection cannot be produced on this wiring). Each run writes `reports/validation-hw-<date>.md` with every measurement. A failing test on the first run is information: either a driver bug the simulator cannot show, or a limit in the test that does not fit real hardware. Write down which.

## 6. Measure it independently

The suite trusts the firmware's own timestamps. To check them from outside, put a logic analyser or oscilloscope on D7, D8, D9 and D6:

- D8 should rise about 10 ms after D7's rail was reported good, and D9 about 5 ms after D8's. Compare with `SEQ:TIM?`.
- On a fault, all three should fall together (within the same millisecond).
- D6 should be 1 kHz. After `FAN:DUTY 250` the high time should be 25 % of the period.

These measurements are what turn "the firmware says so" into evidence.

## Not covered yet

- **The watchdog.** There is no way to make the firmware hang on purpose, so the reset-on-hang path is untested. A test-only command that stops feeding the watchdog would let the suite check that `SYST:BOOT?` reports `WATCHDOG` afterwards.
- **Real regulators.** The loopback wires rise instantly and cannot overshoot.
- **Temperature trip** on hardware (needs a safe heat source or a test hook).

## If something does not work

| Symptom | Things to check |
|---|---|
| No `/dev/cu.usbmodem*` | Cable is charge-only; try another. The board's red power LED should be on |
| `make flash` cannot connect | Close STM32CubeIDE's debugger if it is attached; unplug and replug the board |
| No reply to `status` | Wrong port; another program has the port open. Press the black reset button and try again |
| Garbage characters | Baud rate. The firmware assumes the chip is on its internal 16 MHz clock |
| Fault `RAMP_TIMEOUT`, or a rail voltage that wanders | That jumper is on the wrong pin or loose (an unconnected ADC input floats). `FAULT?` names the rail |
| Board keeps restarting (`SYST:BOOT?` says `WATCHDOG`) | The main loop is stalling or crashing; attach the debugger in STM32CubeIDE and see where it stops |

## Bring-up log

| Date | What I did | What happened |
|---|---|---|
| | | |
