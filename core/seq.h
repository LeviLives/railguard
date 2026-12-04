/* Power sequencer and fault manager.
 *
 * Pure logic: no hardware access and no clock of its own. The caller runs
 * seq_tick() once per millisecond with fresh measurements and then drives the
 * rail enable pins from seq->en_mask. That makes every decision reproducible
 * on a PC, which is how tests/model checks it against a Python model.
 *
 * The behaviour is specified in docs/design.md; keep the two in step. */
#ifndef RG_SEQ_H
#define RG_SEQ_H

#include <stdbool.h>
#include <stdint.h>
#include "rg_board.h"

#define RG_FAULT_LOG_LEN 8
#define SEQ_NO_RAIL      0xFFu
#define SEQ_T_NONE       (-1)

typedef enum {
    SEQ_OFF = 0,
    SEQ_RAMP,      /* rail `idx` is enabled, waiting for power-good */
    SEQ_DELAY,     /* rail `idx` is good, waiting on_delay before the next one */
    SEQ_ON,        /* every rail is up and monitored */
    SEQ_SHUTDOWN,  /* commanded off: disabling rails in reverse order */
    SEQ_FAULT      /* everything off, fault latched until cleared */
} seq_state_t;

typedef enum {
    FAULT_NONE = 0,
    FAULT_ESTOP,         /* emergency-stop input asserted */
    FAULT_OVERTEMP,
    FAULT_OV,
    FAULT_UV,
    FAULT_HEARTBEAT,     /* host stopped sending heartbeats */
    FAULT_RAMP_TIMEOUT   /* rail never reached power-good */
} fault_code_t;

enum { SEQ_OK = 0, SEQ_ERR_STATE = 1 };

typedef struct {
    uint8_t  code;
    uint8_t  rail;    /* SEQ_NO_RAIL when the fault is not tied to one rail */
    int32_t  value;   /* the measurement that tripped it (mV, tenths of a degree, ms) */
    uint32_t t_ms;
} fault_rec_t;

/* Run-time copy of the limits, so a host can adjust them without reflashing. */
typedef struct {
    uint8_t  num_rails;
    uint16_t pg_mv[RG_MAX_RAILS];
    uint16_t uv_mv[RG_MAX_RAILS];
    uint16_t ov_mv[RG_MAX_RAILS];
    uint16_t ramp_timeout_ms[RG_MAX_RAILS];
    uint16_t on_delay_ms[RG_MAX_RAILS];
    uint16_t off_delay_ms[RG_MAX_RAILS];
    uint8_t  fault_debounce;  /* consecutive bad samples before a trip */
    uint8_t  pg_debounce;     /* consecutive good samples before power-good */
    int16_t  ot_trip_dc;
    uint32_t hb_timeout_ms;   /* 0 = heartbeat check disabled */
} seq_cfg_t;

/* Everything the sequencer looks at in one tick. */
typedef struct {
    uint16_t mv[RG_MAX_RAILS];
    int16_t  temp_dc;
    bool     estop;
    bool     hb_kick;
} seq_in_t;

typedef struct {
    seq_cfg_t   cfg;
    seq_state_t state;
    uint8_t     idx;
    uint8_t     en_mask;       /* bit i set = rail i enable pin should be high */
    uint8_t     pg_mask;       /* bit i set = rail i reached power-good */
    uint32_t    t;             /* ticks (ms) since seq_init */
    uint32_t    timer;
    uint32_t    hb_age;
    uint8_t     pg_cnt;
    uint8_t     ot_cnt;
    uint8_t     uv_cnt[RG_MAX_RAILS];
    uint8_t     ov_cnt[RG_MAX_RAILS];
    int32_t     t_en[RG_MAX_RAILS];   /* tick each rail was enabled, SEQ_T_NONE if not yet */
    int32_t     t_pg[RG_MAX_RAILS];   /* tick each rail reached power-good */
    int32_t     t_dis[RG_MAX_RAILS];  /* tick each rail was disabled */
    fault_rec_t fault;                /* latched fault, code FAULT_NONE when clear */
    fault_rec_t log[RG_FAULT_LOG_LEN];
    uint32_t    log_count;            /* faults since init (the log keeps the newest 8) */
    uint32_t    cycles;               /* completed power-ups */
} seq_t;

void seq_load_defaults(seq_cfg_t *cfg, const rg_board_t *board);
void seq_init(seq_t *s, const rg_board_t *board);

int  seq_cmd_on(seq_t *s);     /* SEQ_ERR_STATE unless OFF */
int  seq_cmd_off(seq_t *s);    /* starts a reverse-order shutdown; no-op when already off */
int  seq_cmd_clear(seq_t *s);  /* FAULT -> OFF; no-op in other states */

void seq_tick(seq_t *s, const seq_in_t *in);

const char *seq_state_name(seq_state_t st);

#endif
