#include "telem.h"

uint16_t telem_counts_to_mv(uint16_t counts, uint16_t vref_mv, uint8_t div_num, uint8_t div_den)
{
    if (counts > TELEM_ADC_FULL_SCALE) {
        counts = TELEM_ADC_FULL_SCALE;
    }
    if (div_den == 0) {
        return 0;
    }
    uint32_t den = (uint32_t)TELEM_ADC_FULL_SCALE * div_den;
    uint32_t mv = ((uint32_t)counts * vref_mv * div_num + den / 2u) / den;
    return mv > UINT16_MAX ? UINT16_MAX : (uint16_t)mv;
}

int16_t telem_temp_dc(uint16_t raw, uint16_t cal30, uint16_t cal110)
{
    int32_t span = (int32_t)cal110 - (int32_t)cal30;
    if (span <= 0) {
        return INT16_MIN; /* calibration data missing or corrupt */
    }
    /* 80.0 C between the two calibration points. */
    int32_t dc = 300 + (((int32_t)raw - (int32_t)cal30) * 800) / span;
    if (dc > INT16_MAX) {
        dc = INT16_MAX;
    } else if (dc < INT16_MIN + 1) {
        dc = INT16_MIN + 1;
    }
    return (int16_t)dc;
}

void telem_stat_reset(telem_stat_t *st)
{
    st->last = 0;
    st->min = 0;
    st->max = 0;
    st->ema_q8 = 0;
    st->n = 0;
}

void telem_stat_update(telem_stat_t *st, uint16_t mv)
{
    st->last = mv;
    if (st->n == 0) {
        st->min = mv;
        st->max = mv;
        st->ema_q8 = (uint32_t)mv << 8;
    } else {
        if (mv < st->min) {
            st->min = mv;
        }
        if (mv > st->max) {
            st->max = mv;
        }
        /* avg += (sample - avg) / 8 */
        int32_t diff = (int32_t)((uint32_t)mv << 8) - (int32_t)st->ema_q8;
        st->ema_q8 = (uint32_t)((int32_t)st->ema_q8 + diff / 8);
    }
    if (st->n != UINT32_MAX) {
        st->n++;
    }
}

uint16_t telem_stat_avg(const telem_stat_t *st)
{
    return (uint16_t)((st->ema_q8 + 128u) >> 8);
}
