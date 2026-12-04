/* The application: samples the rails every millisecond, runs the sequencer,
 * drives the outputs and answers commands. Same code on the MCU and in the
 * simulator; only the HAL underneath changes. */
#ifndef RG_APP_H
#define RG_APP_H

#include <stdbool.h>
#include <stdint.h>
#include "fan.h"
#include "fmt.h"
#include "seq.h"
#include "telem.h"

#define APP_LINE_MAX 64
#define APP_OUT_MAX  320

typedef struct {
    seq_t        seq;
    telem_stat_t stat[RG_MAX_RAILS]; /* statistics while each rail is power-good */
    uint16_t     mv[RG_MAX_RAILS];
    int16_t      temp_dc;
    fan_cfg_t    fan_cfg;
    uint16_t     fan_duty;
    bool         fan_forced;
    bool         hb_kick;       /* a heartbeat arrived since the last tick */
    uint8_t      applied_en;    /* enable mask last written to the pins */
    uint32_t     ticks_done;
    char         line[APP_LINE_MAX + 1];
    uint8_t      line_len;
    bool         line_overflow;
    bool         line_bad;
    uint32_t     err_count;
    uint8_t      last_err;
} app_t;

void app_init(app_t *app);
void app_poll(app_t *app);           /* call as often as possible from the main loop */
void app_load_defaults(app_t *app);  /* rails off, limits and fan back to board defaults */

#endif
