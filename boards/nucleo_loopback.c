/* NUCLEO-F446RE with three jumper wires: each "rail" is an enable pin looped
 * straight back into an ADC input, so the sequencer sees a real 3.3 V edge.
 *
 *   D7 (PA8) -> A0 (PA0)      D8 (PA9) -> A1 (PA1)      D9 (PC7) -> A2 (PA4)
 *
 * Moving the D end of a wire to a GND pin is a real undervoltage fault. (Just
 * unplugging it is not reliable: an unconnected ADC input floats.) A 3.3 V pin
 * cannot go above the ADC reference, so the overvoltage check is disabled. */
#include "rg_board.h"

const rg_board_t rg_board = {
    .name = "nucleo-loopback",
    .num_rails = 3,
    .rail = {
        /* name   nom   pg    uv    ov  tout ondel offdel in  divider */
        { "LB0", 3300, 2970, 2640,  0,  50,  10,   5,     0,  1, 1 },
        { "LB1", 3300, 2970, 2640,  0,  50,   5,   5,     1,  1, 1 },
        { "LB2", 3300, 2970, 2640,  0,  50,   0,   5,     2,  1, 1 },
    },
    .ot_trip_dc = 850,
    .fan_t_low_dc = 350,
    .fan_t_high_dc = 700,
    .fan_min_permille = 200,
};
