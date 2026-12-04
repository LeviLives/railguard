/* Reference card: three rails of the kind found on an accelerator board,
 * brought up from the highest voltage to the core rail. Used by the simulator
 * so that every protection, including overvoltage, can be exercised. */
#include "rg_board.h"

const rg_board_t rg_board = {
    .name = "refcard",
    .num_rails = 3,
    .rail = {
        /* name    nom   pg    uv    ov    tout ondel offdel in  divider */
        { "P3V3", 3300, 2970, 2870, 3630,  50,  10,   5,     0,  2, 1 },
        { "P1V8", 1800, 1620, 1565, 1980,  50,   5,   5,     1,  1, 1 },
        { "P0V8",  800,  720,  695,  880,  50,   0,   5,     2,  1, 1 },
    },
    .ot_trip_dc = 850,
    .fan_t_low_dc = 350,
    .fan_t_high_dc = 700,
    .fan_min_permille = 200,
};
