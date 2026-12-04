/* Fan duty from temperature: flat minimum, linear ramp, then full speed. */
#ifndef RG_FAN_H
#define RG_FAN_H

#include <stdint.h>

typedef struct {
    int16_t  t_low_dc;
    int16_t  t_high_dc;
    uint16_t min_permille;
} fan_cfg_t;

/* Duty in parts per thousand (0..1000). */
uint16_t fan_curve_permille(int16_t temp_dc, const fan_cfg_t *cfg);

#endif
