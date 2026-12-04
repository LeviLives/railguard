# RailGuard command protocol

Plain text over the serial port: 115200 baud, 8 data bits, no parity, 1 stop bit. The style follows SCPI (Standard Commands for Programmable Instruments), the convention bench instruments such as power supplies and multimeters use.

## Rules

- One command per line, ended by a newline (`\n`; a carriage return before it is ignored). Lines longer than 64 characters are rejected.
- Command names are not case-sensitive. A name ending in `?` asks for a value.
- Arguments follow the name after a space, as whole decimal numbers separated by commas: `CONF:PG 0,3000`.
- Every command gets exactly one reply line: the value asked for, `OK`, or an error.
- Units: millivolts (mV), milliseconds (ms), tenths of a degree Celsius, and tenths of a percent for fan duty ("per mille": 500 = 50.0 %).
- After a reset the firmware prints `READY RailGuard <version>` once.

## Errors

| Reply | Meaning |
|---|---|
| `ERR 1 UNKNOWN_COMMAND` | no command with that name |
| `ERR 2 BAD_ARGUMENT` | wrong number of arguments, or one is not a number |
| `ERR 3 OUT_OF_RANGE` | a number is outside its allowed range, or would break a rule (see CONF) |
| `ERR 4 WRONG_STATE` | not allowed in the current state (for example `SEQ:ON` while a fault is latched) |
| `ERR 5 LINE_TOO_LONG` | the line or its reply did not fit |

## Commands

### Identity and system

| Command | Reply | Example reply |
|---|---|---|
| `*IDN?` | maker, product, board-port, version | `LeviGuo,RailGuard,refcard-sim,0.1.0` |
| `*RST` | `OK`. Disables every rail at once, clears faults, logs and counters, restores the board's default limits | |
| `SYST:UPT?` | ms since start-up | `70` |
| `SYST:BOOT?` | why the chip last restarted: `POWER_ON`, `RESET_PIN`, `SOFTWARE`, `WATCHDOG`, `UNKNOWN` | `POWER_ON` |
| `SYST:ERR?` | number of rejected lines so far, code of the last one | `5,2` |
| `SYST:ESTOP?` | `1` while the emergency-stop input is active (button held), else `0`. Reads the pin directly, in any state | `0` |

### Sequencer

| Command | Reply | Example reply |
|---|---|---|
| `SEQ:ON` | `OK`, or `ERR 4` unless the state is OFF | |
| `SEQ:OFF` | `OK`. Starts a reverse-order shutdown; harmless when already off | |
| `SEQ:STAT?` | `OFF`, `ON`, `SHUTDOWN`, `FAULT`, or `RAMP,<rail>` / `DELAY,<rail>` | `RAMP,1` |
| `SEQ:EN?` | which enable pins are high, as a bit mask (bit 0 = rail 0) | `7` |
| `SEQ:TIM?` | per rail `enabled,power-good,disabled` timestamps in ms (-1 = has not happened), rails separated by `;` | `0,12,-1;22,34,-1;39,51,-1` |
| `SEQ:CYC?` | completed power-ups since start-up or `*RST` | `1` |

### Measurements

| Command | Reply | Example reply |
|---|---|---|
| `MEAS:VOLT? <rail>` | latest voltage, mV | `3298` |
| `MEAS:VOLT:ALL?` | every rail, mV | `3298,1799,790` |
| `MEAS:STAT? <rail>` | min, max, average (mV) and sample count while the rail was power-good | `3119,3298,3297,47` |
| `MEAS:STAT:CLR` | `OK`. Restarts the statistics | |
| `MEAS:TEMP?` | temperature, tenths of a degree C | `300` |

### Faults

| Command | Reply | Example reply |
|---|---|---|
| `FAULT?` | code, rail (-1 = none), measured value, time (ms), name | `4,2,560,63,UV` |
| `FAULT:CLR` | `OK`. FAULT -> OFF; harmless otherwise | |
| `FAULT:LOG?` | total fault count, then up to the newest 8 as `code,rail,value,time`, oldest first | `1;4,2,560,63` |

Fault codes: 0 NONE, 1 ESTOP, 2 OVERTEMP, 3 OV, 4 UV, 5 HEARTBEAT, 6 RAMP_TIMEOUT. The measured value is in mV for rail faults, tenths of a degree for OVERTEMP and ms for HEARTBEAT.

### Configuration

Setters work only in state OFF (`ERR 4` otherwise). Changes last until `*RST` or a restart.

| Command | Meaning | Range |
|---|---|---|
| `CONF:NRAIL?` | number of rails | |
| `CONF:RAIL? <rail>` | name, nominal, power-good, undervoltage, overvoltage (mV), ramp timeout, on-delay, off-delay (ms). Example: `P3V3,3300,2970,2870,3630,50,10,5` | |
| `CONF:PG <rail>,<mV>` | power-good threshold | 1..20000, above undervoltage and below overvoltage |
| `CONF:UV <rail>,<mV>` | undervoltage trip, 0 = off | 0..20000, below power-good |
| `CONF:OV <rail>,<mV>` | overvoltage trip, 0 = off | 0..20000, above power-good |
| `CONF:TOUT <rail>,<ms>` | ramp timeout | 1..10000 |
| `CONF:ONDEL <rail>,<ms>` | delay after this rail is good before the next is enabled | 0..10000 |
| `CONF:OFFDEL <rail>,<ms>` | delay after this rail is disabled before the previous one is | 0..10000 |
| `CONF:OT <tenths C>` / `CONF:OT?` | over-temperature trip | -400..1500 |
| `CONF:DEB <samples>` | bad samples in a row needed for a fault | 1..20 |
| `CONF:DEB?` | fault debounce, power-good debounce. Example: `3,2` | |

### Heartbeat

| Command | Meaning | Range |
|---|---|---|
| `HB:TIM <ms>` / `HB:TIM?` | shut down if no `HB:KICK` arrives for this long while the rails are up; 0 = off (default) | 0..600000 |
| `HB:KICK` | "the host is still alive" | |

### Fan

| Command | Meaning | Range |
|---|---|---|
| `FAN:DUTY <per mille>` | force the duty | 0..1000 |
| `FAN:DUTY?` | duty and mode. Example: `200,AUTO` or `500,FORCED` | |
| `FAN:AUTO` | go back to following temperature | |

## Simulator only

The PC simulator accepts extra lines starting with `!`. They reply `!ok` or `!err`. The firmware core never sees them; they play the part of the physical world.

| Line | Effect |
|---|---|
| `!run <ms>` | let simulated time pass |
| `!rail <i> scale <per mille>` | rail settles at this fraction of nominal (500 = half: an undervoltage) |
| `!rail <i> tau <ms>` | how fast the rail rises and falls |
| `!rail <i> stuck <0 or 1>` | rail ignores its enable pin and stays at 0 V |
| `!temp <tenths C>` | set the temperature |
| `!estop <0 or 1>` | emergency-stop input |
| `!noise <mV>` | random noise on every voltage reading |

## Example session

```
*IDN?                 LeviGuo,RailGuard,refcard-sim,0.1.0
SEQ:ON                OK
!run 60               !ok
SEQ:STAT?             ON
!rail 2 scale 500     !ok          (rail 2 sags to half)
!run 10               !ok
SEQ:STAT?             FAULT
FAULT?                4,2,560,63,UV
SEQ:ON                ERR 4 WRONG_STATE
FAULT:CLR             OK
SEQ:STAT?             OFF
```
