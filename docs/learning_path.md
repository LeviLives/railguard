# Learning path: understanding RailGuard piece by piece

The first version of this firmware was mostly written by an AI. This file is how I make it mine: seven short sessions, each one small idea, a picture from everyday life, a look at the real code, and one or two problems to try for a couple of minutes before opening the solution.

Order matters: each session uses the one before.

| # | Session | Files | Idea |
|---|---|---|---|
| 1 | The tick and the state machine | `core/seq.c` | A program that makes one small decision every millisecond |
| 2 | Debounce and latching | `core/seq.c` | Why one bad reading is ignored and a fault is remembered |
| 3 | From voltage to number | `core/telem.c` | ADC counts, dividers, integer maths |
| 4 | The wall between logic and hardware | `core/hal.h`, `port/sim/` | Why the same code runs on a PC |
| 5 | Registers | `port/stm32f446/hal_stm32.c` | Turning a pin on by writing a number to an address |
| 6 | Interrupts and the ring buffer | `core/ring.c`, `hal_stm32.c` | Two pieces of code sharing data safely |
| 7 | Before `main` | `startup.c`, `linker.ld` | What the chip does in its first microsecond |

---

## Session 1: the tick and the state machine

**Picture.** A lifeguard who looks at the pool once a second. Each look, they decide one thing based on what they see and what they were already doing. They never stare continuously; they just look often enough.

The sequencer is that lifeguard with a 1 ms look. `seq_tick()` runs once per millisecond, reads the voltages it is handed, and changes state at most once.

**Walk through it.** `refcard` board, rails rise in about 12 ms:

| Tick | State before | What it sees | State after |
|---:|---|---|---|
| 0 | OFF | `SEQ:ON` arrived | RAMP (rail 0 enabled) |
| 1..11 | RAMP | rail 0 below 2970 mV | RAMP |
| 12 | RAMP | rail 0 good for 2 samples | DELAY (wait 10 ms) |
| 22 | DELAY | timer ran out | RAMP (rail 1 enabled) |

**Problem 1.** The on-delay is 10 ms, yet `delay_ticks(10)` returns 9. Why 9?

<details><summary>Solution</summary>

The tick that notices power-good is already tick 0 of the wait. Counting down 9 more ticks and then acting on the next one makes the next rail turn on exactly 10 ticks after power-good. Why it matters: an off-by-one here is a real specification violation, and mutation 3 in `tests/model` plants exactly this bug to prove the tests catch it.
</details>

**Problem 2.** In which states does `SEQ:ON` do something, and what happens in the others?

<details><summary>Solution</summary>

Only in OFF. Anywhere else `seq_cmd_on` returns `SEQ_ERR_STATE` and the host sees `ERR 4 WRONG_STATE`. Why: turning on from FAULT without a person clearing the fault would defeat the latch.
</details>

## Session 2: debounce and latching

**Picture.** A smoke alarm that waits for three seconds of smoke before sounding, so burnt toast does not empty the building. Once it sounds, it keeps sounding until someone presses reset, even if the smoke clears, because someone needs to find out why.

**In the code.** `check_faults()` keeps a counter per rail. A bad sample adds one; a good sample resets it to zero; reaching `fault_debounce` (3) trips.

**Problem 1.** Undervoltage limit 2870 mV. The samples are 2900, 2800, 2800, 2900, 2800, 2800, 2800. On which sample does it trip?

<details><summary>Solution</summary>

The 7th. Counts go 0, 1, 2, 0, 1, 2, 3. The good sample in the middle resets the count. Why it matters: it must be three *in a row*, otherwise noise that dips now and then would add up to a false shutdown.
</details>

**Problem 2.** Why is undervoltage only checked after a rail has reached power-good, while overvoltage is checked from the moment it is enabled?

<details><summary>Solution</summary>

A rising rail starts at 0 V, which is below any undervoltage limit, so checking early would trip every time. Too high is dangerous at any moment, including during the rise. The "never comes up" case is covered by the ramp timeout instead.
</details>

## Session 3: from voltage to number

**Picture.** A ruler with 4,096 marks from 0 to 3.3 V. The Analog-to-Digital Converter (ADC) tells you which mark the voltage is nearest. One mark is 3300 / 4095, about 0.8 mV.

A 3.3 V pin cannot read a 5 V or 12 V rail directly, so a resistor divider scales it down first, and the firmware multiplies back up.

**Worked example.** The ADC reads 2048 on a rail with a 2:1 divider. Pin voltage is about 2048 x 3300 / 4095 = 1650 mV, so the rail is about 3300 mV. The firmware does all the multiplying first and one rounded division last: 2048 x 3300 x 2 / 4095 = 3300.8, reported as 3301 mV.

**Problem 1.** `telem_counts_to_mv` uses only whole numbers. Why not just use `float`?

<details><summary>Solution</summary>

This build has no floating-point library at all (the image checker fails if one is linked in). Whole-number maths is exact, fast, and behaves the same on the PC and the chip. The cost is that you must multiply before dividing and check that the intermediate value fits in 32 bits.
</details>

**Problem 2.** Counts 4095, reference 3300 mV, divider 2:1. What is the largest intermediate value, and does it fit in an unsigned 32-bit number (about 4.29 billion)?

<details><summary>Solution</summary>

4095 x 3300 x 2 = 27,027,000. It fits easily. With a 20 V rail through a 7:1 divider it is still under 100 million.
</details>

## Session 4: the wall between logic and hardware

**Picture.** A wall socket. The lamp does not care whether the electricity comes from a dam or a battery, as long as the socket is the same shape.

`core/hal.h` is the socket: 15 functions such as `hal_adc_read` and `hal_rail_enable`. `port/stm32f446` plugs in the real chip; `port/sim` plugs in a made-up board where rails are numbers that rise a little each millisecond.

**Problem 1.** Open `core/seq.c`. Which `hal_` functions does it call?

<details><summary>Solution</summary>

None. It does not even include `hal.h`. It is handed measurements and returns a decision (`en_mask`). `core/app.c` is the only place that reads the hardware and applies the decision. Why: this is what lets a Python model be compared with it tick for tick.
</details>

**Problem 2.** What would you have to write to run RailGuard on a different microcontroller?

<details><summary>Solution</summary>

One new folder under `port/` implementing the 15 functions, plus start-up code for that chip, and a board file. Nothing in `core/` or `tests/` changes.
</details>

## Session 5: registers

**Picture.** A wall of light switches, each with a house number. Writing a 1 to the right bit at the right address flips the switch. The chip's reference manual is the directory of which address does what.

**In the code.** `gpio_write()` in `hal_stm32.c`:

```c
port->BSRR = high ? (1u << pin) : (1u << (pin + 16u));
```

Writing bit 8 of the "bit set/reset register" of port A drives pin PA8 high. Writing bit 24 (8 + 16) drives it low.

**Problem 1.** The serial port divider is `16,000,000 / 115,200`. What is it, and what baud rate do you really get?

<details><summary>Solution</summary>

138.9, rounded to 139. Real rate = 16,000,000 / 139 = 115,108 baud, 0.08 % slow. Serial ports tolerate a few percent, so this is fine.
</details>

**Problem 2.** The timer counts at 1 MHz and restarts every 1,000 counts. What is the PWM frequency, and what does `CCR3 = 250` do?

<details><summary>Solution</summary>

1 MHz / 1000 = 1 kHz. The pin is high while the count is below 250, so 25 % duty. That is why the firmware can copy "per mille" straight into the register.
</details>

## Session 6: interrupts and the ring buffer

**Picture.** A letterbox. The postman (the interrupt) drops letters in whenever they arrive; you (the main loop) take them out when you get to the door. Neither of you waits for the other, and the box works as long as each of you only touches your own end.

**In the code.** `ring_put` only ever writes `head`; `ring_get` only ever writes `tail`. That one rule is why no lock is needed.

**Problem 1.** The buffer has 256 slots but holds at most 255 bytes. Why?

<details><summary>Solution</summary>

`head == tail` means empty. If all 256 slots could fill, a full buffer would also have `head == tail`, and you could not tell full from empty. Keeping one slot free makes "full" look like "head is one step behind tail".
</details>

**Problem 2.** What happens to a byte that arrives when the receive buffer is full?

<details><summary>Solution</summary>

It is dropped. The line it belonged to then fails to parse and the host gets an error, which is better than the interrupt handler waiting and freezing the 1 ms control loop.
</details>

## Session 7: before `main`

**Picture.** Opening a shop in the morning. Before the first customer: find the keys (stack pointer), put out the stock that has price tags (variables with starting values, copied from flash), clear the empty shelves (zero the rest), then open the door (`main`).

**In the code.** `startup.c`: the first two words of flash are the stack pointer and the address of `Reset_Handler`. The processor loads them by itself at power-on; no code runs before that.

**Problem 1.** `make firmware-check` insists that word 1 of the image is an odd number. The reset function is at an even address. Why odd?

<details><summary>Solution</summary>

The lowest bit of a code address tells an ARM Cortex-M processor "this is Thumb code", the only kind it can run. The real address is the value with that bit cleared. If the bit is 0 the processor faults on its very first step.
</details>

**Problem 2.** Why are variables with starting values stored twice (once in flash, once in memory)?

<details><summary>Solution</summary>

Memory (RAM) is empty at power-on, and flash cannot be written like a normal variable. So the starting values live in flash and are copied into RAM by `Reset_Handler` before `main` runs. The linker script sets up both addresses (`_sidata` is where they are stored, `_sdata` is where they live).
</details>

---

## Being able to explain it

When I can answer these without looking, I own the project:

1. What happens, tick by tick, from `SEQ:ON` to state ON?
2. A rail sags for 2 ms and recovers. What does the firmware do? For 3 ms?
3. How do I know the Python model and the C code agree, and how do I know that test would notice if they did not?
4. What exactly has been proven on real hardware, and what has not?
