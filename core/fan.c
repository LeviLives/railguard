#include "fan.h"

uint16_t fan_curve_permille(int16_t temp_dc, const fan_cfg_t *cfg)
{
    uint16_t min = cfg->min_permille > 1000u ? 1000u : cfg->min_permille;

    if (temp_dc >= cfg->t_high_dc) {
        return 1000u;
    }
    if (temp_dc <= cfg->t_low_dc || cfg->t_high_dc <= cfg->t_low_dc) {
        return min;
    }
    int32_t span = (int32_t)cfg->t_high_dc - cfg->t_low_dc;
    int32_t above = (int32_t)temp_dc - cfg->t_low_dc;
    return (uint16_t)(min + (above * (int32_t)(1000u - min)) / span);
}
