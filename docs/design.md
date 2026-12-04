# RailGuard design

This is the specification the firmware is written to. `core/seq.c` implements it, `tests/model/seq_model.py` implements it a second time in Python, and the model-based test checks that the two agree on every tick. If you change a rule here, change both.

Abbreviations are spelled out on first use; there is a glossary in the [README](../README.md#glossary).

## The picture

Think of a building where the lights have to come on floor by floor: ground floor first, and only once it is fully lit do you start the next. If any floor's lights flicker out, or the fire alarm goes, everything is switched off at once and stays off until someone resets it by hand.

Rails on a board work the same way. Chips often need their supplies in a set order (for example 3.3 V for input/output before 0.8 V for the core), and a supply that sags or overshoots can damage them.

## Time

Everything runs on a 1 millisecond (ms) tick. Once per tick the firmware:

1. reads every rail voltage with the Analog-to-Digital Converter (ADC), and the emergency-stop input;
2. runs the sequencer once (`seq_tick`);
3. writes the rail enable pins to match the sequencer's decision.

Every 100 ticks it also reads the temperature and updates the fan.

Because the sequencer only sees the numbers handed to it each tick and keeps no clock of its own, the same code gives the same answers on a PC as on the chip.

## States

```
              SEQ:ON                 last rail good
      OFF ------------> RAMP <----+ -----------------> ON
       ^                  |       |                     |
       |        rail good |       | delay over          | SEQ:OFF
       |                  v       |                     v
       |                DELAY ----+                 SHUTDOWN
       |                                                |
       +------------------------------------------------+
                       all rails disabled

   any fault while in RAMP, DELAY or ON  ->  FAULT  --(FAULT:CLR)-->  OFF
```

| State | Meaning |
|---|---|
| OFF | Every rail is disabled. The only state that accepts `SEQ:ON` and limit changes |
| RAMP | Rail `idx` has just been enabled; waiting for its voltage to reach power-good |
| DELAY | Rail `idx` is good; waiting its `on_delay` before enabling the next rail |
| ON | Every rail is up and being monitored |
| SHUTDOWN | Commanded off: disabling rails one by one, last rail first |
| FAULT | Every rail is disabled and the cause is latched until `FAULT:CLR` |

## Power-up rules

1. `SEQ:ON` in state OFF enables rail 0 and enters RAMP. In any other state it is refused.
2. A rail is **power-good** after `pg_debounce` (default 2) consecutive samples at or above its `pg_mv` threshold.
3. After rail *i* becomes power-good, rail *i+1* is enabled exactly `max(on_delay, 1)` ms later.
4. When the last rail becomes power-good the state is ON and the power-cycle counter goes up by one.
5. **Ramp timeout:** if a rail has not reached power-good `ramp_timeout` ms after it was enabled, that is a fault. The time is measured from the enable timestamp, so every rail gets the same allowance.

Worked example, the `refcard` board in the simulator (rails take about 12 ms to rise):

| Time (ms) | Event |
|---:|---|
| 0 | `SEQ:ON`: P3V3 enabled |
| 12 | P3V3 power-good; its on-delay is 10 ms |
| 22 | P1V8 enabled |
| 34 | P1V8 power-good; its on-delay is 5 ms |
| 39 | P0V8 enabled |
| 51 | P0V8 power-good: state ON |

`SEQ:TIM?` reports exactly these numbers: `0,12,-1;22,34,-1;39,51,-1`.

## Power-down rules

1. `SEQ:OFF` in RAMP, DELAY or ON enters SHUTDOWN. In other states it does nothing.
2. Rails are disabled in reverse order: the last one enabled goes first.
3. After disabling rail *i*, the sequencer waits `max(off_delay, 1)` ms before disabling the one before it.
4. When no rail is enabled the state is OFF.

## Faults

Faults are checked every tick while the state is RAMP, DELAY or ON.

| Code | Name | Trips when | Watched |
|---:|---|---|---|
| 1 | ESTOP | the emergency-stop input is active | always, no debounce |
| 2 | OVERTEMP | temperature at or above `ot_trip` for `fault_debounce` samples | always |
| 3 | OV (overvoltage) | a rail above `ov_mv` for `fault_debounce` samples | from the moment the rail is enabled |
| 4 | UV (undervoltage) | a rail below `uv_mv` for `fault_debounce` samples | only after the rail has reached power-good |
| 5 | HEARTBEAT | no `HB:KICK` from the host for `hb_timeout` ms | only if the timeout is not 0 |
| 6 | RAMP_TIMEOUT | a rail not power-good in time (see above) | while that rail is ramping |

Rules:

- **Debounce.** `fault_debounce` (default 3) consecutive bad samples are needed; one good sample resets the count. A single noisy reading never causes a shutdown, and a real fault is acted on within 3 ms.
- **One tick to safe.** When a fault trips, every rail is disabled in that same tick. There is no reverse-order sequence: getting power off fast matters more than order.
- **Latched.** The state stays FAULT, with the cause, the rail, the measured value and the time recorded, until `FAULT:CLR`. `SEQ:ON` is refused in FAULT.
- **Priority** when two faults land on the same tick: emergency stop, then over-temperature, then each rail in order (overvoltage before undervoltage), then heartbeat.
- **Why undervoltage waits for power-good:** a rail that is still rising is below its undervoltage limit by definition. The ramp timeout covers that phase instead.
- A threshold of 0 disables that check for that rail.

## Limits can only change while OFF

The host can adjust thresholds and delays at run time (`CONF:...`), but only in state OFF, and the firmware refuses combinations that make no sense: undervoltage < power-good < overvoltage must always hold. `*RST` restores the board file's defaults.

## Structure

```
core/       portable C: no register access, no clock, no dynamic memory
  seq       sequencer and fault manager (this document)
  telem     ADC counts -> millivolts and degrees; min/max/average
  fan       temperature -> fan duty
  cmd       text command parser, table-driven
  app       main loop: read UART, run one tick per ms, feed the watchdog
  ring      byte queue between an interrupt handler and the main loop
  fmt       bounded text output (no printf)
hal.h       the 15 functions the core may call
port/sim        hal.h on a PC, with a simulated board behind it
port/stm32f446  hal.h on the chip, plus startup code and linker script
boards/     one table per board: rails, thresholds, delays, fan curve
```

Design choices worth knowing:

- **The core never touches hardware.** That is what lets the tests run the real firmware logic on a PC, and it is why porting to another chip means writing one file.
- **No dynamic memory and no `printf`.** Everything is statically sized. The image checker fails the build if `malloc` or `printf` gets linked in.
- **Outputs are written once per tick, after the decision.** There is never a moment where half the pins reflect an old decision.
- **The main loop never blocks.** UART data moves through interrupt-driven queues; if a reply cannot be queued it is dropped rather than stalling the control loop.

## The STM32 port in one table

| Function | Peripheral | Pin (Arduino header name) |
|---|---|---|
| Rail enables 0, 1, 2 | General-Purpose Input/Output (GPIO) outputs | PA8 (D7), PA9 (D8), PC7 (D9) |
| Rail sense 0, 1, 2 | ADC1 channels 0, 1, 4 | PA0 (A0), PA1 (A1), PA4 (A2) |
| Temperature | ADC1 channel 18 (sensor inside the chip), factory calibration values | none |
| Fan | Timer 2 channel 3, 1 kHz PWM | PB10 (D6) |
| Serial port | USART2, 115200 baud, interrupt-driven | PA2, PA3 (to the on-board debugger's USB serial port) |
| Emergency stop | GPIO input | PC13 (the blue button) |
| Status light | GPIO output | PA5 (the green LED) |
| 1 ms tick | SysTick timer | none |
| Watchdog | Independent watchdog, about 1 s | none |

Clock: the internal 16 MHz oscillator the chip starts on. Nothing here needs more speed, and it avoids clock set-up as a source of bring-up problems.

Start-up (`port/stm32f446/startup.c`): the processor reads the stack pointer and the reset function's address from the first two words of flash, the reset function copies initial values of variables from flash to memory and zeroes the rest, then calls `main`.

## What is checked, and how

| Claim | Checked by |
|---|---|
| The sequencer follows this document | Model-based test against `seq_model.py`, 60 seeds x 2,000 ticks |
| That test can actually fail | 4 mutated sequencers, each must be caught |
| No input over the serial port can break a safety rule | 200,000-line fuzz with random fault injection |
| Timing and fault behaviour as seen from outside | Validation suite, 18 tests, through the protocol only |
| The firmware image can boot | `tools/check_elf.py` |
| It works on the real chip | **Not checked yet.** See [bringup.md](bringup.md) |
