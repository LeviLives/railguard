/* Board description: which rails exist, their limits and how they are sensed.
 * One board file in boards/ defines `rg_board`; the core never hard-codes a rail. */
#ifndef RG_BOARD_H
#define RG_BOARD_H

#include <stdint.h>

#define RG_VERSION   "0.1.0"
#define RG_MAX_RAILS 4

typedef struct {
    const char *name;
    uint16_t nominal_mv;
    uint16_t pg_mv;           /* power-good threshold: the rail counts as up at or above this */
    uint16_t uv_mv;           /* undervoltage trip once the rail is up (0 = check disabled) */
    uint16_t ov_mv;           /* overvoltage trip while the rail is enabled (0 = check disabled) */
    uint16_t ramp_timeout_ms; /* longest the rail may take to reach power-good */
    uint16_t on_delay_ms;     /* wait after power-good before the next rail is enabled */
    uint16_t off_delay_ms;    /* wait after this rail is disabled before the previous one is */
    uint8_t  sense_input;     /* logical ADC input; the port maps it to a physical channel */
    uint8_t  div_num;         /* rail_mv = pin_mv * div_num / div_den (resistor divider) */
    uint8_t  div_den;
} rg_rail_t;

typedef struct {
    const char *name;
    uint8_t   num_rails;
    rg_rail_t rail[RG_MAX_RAILS];
    int16_t   ot_trip_dc;        /* over-temperature trip, tenths of a degree C */
    int16_t   fan_t_low_dc;      /* fan runs at fan_min_permille at or below this */
    int16_t   fan_t_high_dc;     /* fan runs at 100% at or above this */
    uint16_t  fan_min_permille;
} rg_board_t;

extern const rg_board_t rg_board;

#endif
