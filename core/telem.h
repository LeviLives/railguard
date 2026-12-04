/* Telemetry maths: ADC counts to engineering units, plus running statistics.
 * Integer-only so results are identical on the MCU and on a PC. */
#ifndef RG_TELEM_H
#define RG_TELEM_H

#include <stdbool.h>
#include <stdint.h>

#define TELEM_ADC_FULL_SCALE 4095u /* 12-bit converter */

typedef struct {
    uint16_t last;
    uint16_t min;
    uint16_t max;
    uint32_t ema_q8; /* exponential moving average, mV * 256 */
    uint32_t n;
} telem_stat_t;

/* Rail voltage in mV from a raw reading taken through a num:den divider. Rounds to nearest. */
uint16_t telem_counts_to_mv(uint16_t counts, uint16_t vref_mv, uint8_t div_num, uint8_t div_den);

/* Die temperature in tenths of a degree C from the factory 30 C / 110 C calibration points. */
int16_t telem_temp_dc(uint16_t raw, uint16_t cal30, uint16_t cal110);

void     telem_stat_reset(telem_stat_t *st);
void     telem_stat_update(telem_stat_t *st, uint16_t mv);
uint16_t telem_stat_avg(const telem_stat_t *st);

#endif
