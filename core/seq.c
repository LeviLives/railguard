#include "seq.h"

#include <string.h>

/* RG_MUTATION deliberately breaks one rule so tests/model can prove the
 * checker notices. It is never defined in a normal build. */
#ifndef RG_MUTATION
#define RG_MUTATION 0
#endif

static uint8_t bit(uint8_t rail) { return (uint8_t)(1u << rail); }

/* A delay of N ms means "act N ticks after the event"; the tick that notices
 * the event is tick 0, so the countdown starts at N-1. Delays under 1 ms
 * still take one tick. */
static uint32_t delay_ticks(uint16_t ms)
{
#if RG_MUTATION == 3
    return ms;
#else
    return ms > 1u ? (uint32_t)ms - 1u : 0u;
#endif
}

static void clear_run_state(seq_t *s)
{
    for (uint8_t i = 0; i < RG_MAX_RAILS; i++) {
        s->t_en[i] = SEQ_T_NONE;
        s->t_pg[i] = SEQ_T_NONE;
        s->t_dis[i] = SEQ_T_NONE;
        s->uv_cnt[i] = 0;
        s->ov_cnt[i] = 0;
    }
    s->pg_cnt = 0;
    s->ot_cnt = 0;
    s->hb_age = 0;
    s->timer = 0;
    s->pg_mask = 0;
}

void seq_load_defaults(seq_cfg_t *cfg, const rg_board_t *board)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->num_rails = board->num_rails;
    for (uint8_t i = 0; i < board->num_rails; i++) {
        cfg->pg_mv[i] = board->rail[i].pg_mv;
        cfg->uv_mv[i] = board->rail[i].uv_mv;
        cfg->ov_mv[i] = board->rail[i].ov_mv;
        cfg->ramp_timeout_ms[i] = board->rail[i].ramp_timeout_ms;
        cfg->on_delay_ms[i] = board->rail[i].on_delay_ms;
        cfg->off_delay_ms[i] = board->rail[i].off_delay_ms;
    }
    cfg->fault_debounce = 3;
    cfg->pg_debounce = 2;
    cfg->ot_trip_dc = board->ot_trip_dc;
    cfg->hb_timeout_ms = 0;
}

void seq_init(seq_t *s, const rg_board_t *board)
{
    memset(s, 0, sizeof *s);
    seq_load_defaults(&s->cfg, board);
    clear_run_state(s);
    s->fault.rail = SEQ_NO_RAIL;
}

int seq_cmd_on(seq_t *s)
{
    if (s->state != SEQ_OFF) {
        return SEQ_ERR_STATE;
    }
    clear_run_state(s);
    s->idx = 0;
    s->en_mask = bit(0);
    s->t_en[0] = (int32_t)s->t;
    s->state = SEQ_RAMP;
    return SEQ_OK;
}

int seq_cmd_off(seq_t *s)
{
    if (s->state == SEQ_RAMP || s->state == SEQ_DELAY || s->state == SEQ_ON) {
        s->state = SEQ_SHUTDOWN;
        s->timer = 0;
        s->pg_mask = 0;
    }
    return SEQ_OK;
}

int seq_cmd_clear(seq_t *s)
{
    if (s->state == SEQ_FAULT) {
        s->fault.code = FAULT_NONE;
        s->fault.rail = SEQ_NO_RAIL;
        s->fault.value = 0;
        s->fault.t_ms = 0;
        s->state = SEQ_OFF;
    }
    return SEQ_OK;
}

/* Latch a fault and drop every rail in the same tick. */
static bool trip(seq_t *s, fault_code_t code, uint8_t rail, int32_t value)
{
    s->fault.code = (uint8_t)code;
    s->fault.rail = rail;
    s->fault.value = value;
    s->fault.t_ms = s->t;
    s->log[s->log_count % RG_FAULT_LOG_LEN] = s->fault;
    s->log_count++;

    for (uint8_t i = 0; i < s->cfg.num_rails; i++) {
        if (s->en_mask & bit(i)) {
            s->t_dis[i] = (int32_t)s->t;
        }
    }
    s->en_mask = 0;
    s->pg_mask = 0;
    s->state = SEQ_FAULT;
    return true;
}

/* Runs while rails are coming up or on. Order sets priority when two faults
 * land on the same tick: e-stop, temperature, then each rail (OV before UV),
 * then heartbeat. */
static bool check_faults(seq_t *s, const seq_in_t *in)
{
    const seq_cfg_t *c = &s->cfg;

    if (in->estop) {
        return trip(s, FAULT_ESTOP, SEQ_NO_RAIL, 0);
    }

    if (in->temp_dc >= c->ot_trip_dc) {
        if (++s->ot_cnt >= c->fault_debounce) {
            return trip(s, FAULT_OVERTEMP, SEQ_NO_RAIL, in->temp_dc);
        }
    } else {
        s->ot_cnt = 0;
    }

    for (uint8_t i = 0; i < c->num_rails; i++) {
#if RG_MUTATION == 4
        bool ov_watched = (s->pg_mask & bit(i)) != 0;
#else
        bool ov_watched = (s->en_mask & bit(i)) != 0;
#endif
        if (ov_watched && c->ov_mv[i] != 0) {
            if (in->mv[i] > c->ov_mv[i]) {
                if (++s->ov_cnt[i] >= c->fault_debounce) {
                    return trip(s, FAULT_OV, i, in->mv[i]);
                }
            } else {
                s->ov_cnt[i] = 0;
            }
        }
        /* Undervoltage only means something once the rail has been up. */
        if ((s->pg_mask & bit(i)) && c->uv_mv[i] != 0) {
            if (in->mv[i] < c->uv_mv[i]) {
#if RG_MUTATION == 1
                if (++s->uv_cnt[i] > c->fault_debounce) {
#else
                if (++s->uv_cnt[i] >= c->fault_debounce) {
#endif
                    return trip(s, FAULT_UV, i, in->mv[i]);
                }
            } else {
                s->uv_cnt[i] = 0;
            }
        }
    }

    if (c->hb_timeout_ms != 0) {
        if (in->hb_kick) {
            s->hb_age = 0;
        } else if (++s->hb_age >= c->hb_timeout_ms) {
            return trip(s, FAULT_HEARTBEAT, SEQ_NO_RAIL, (int32_t)s->hb_age);
        }
    }
    return false;
}

static void step_ramp(seq_t *s, const seq_in_t *in)
{
    const seq_cfg_t *c = &s->cfg;
    uint8_t i = s->idx;

    if (in->mv[i] >= c->pg_mv[i]) {
        s->pg_cnt++;
    } else {
        s->pg_cnt = 0;
    }

    if (s->pg_cnt >= c->pg_debounce) {
        s->pg_mask |= bit(i);
        s->uv_cnt[i] = 0;
        s->t_pg[i] = (int32_t)s->t;
        if (i + 1u >= c->num_rails) {
            s->state = SEQ_ON;
            s->cycles++;
        } else {
            s->state = SEQ_DELAY;
            s->timer = delay_ticks(c->on_delay_ms[i]);
        }
    } else if ((int32_t)s->t - s->t_en[i] >= (int32_t)c->ramp_timeout_ms[i]) {
        /* Measured from the tick the rail was enabled, so every rail gets the same allowance. */
        trip(s, FAULT_RAMP_TIMEOUT, i, in->mv[i]);
    }
}

static void step_delay(seq_t *s)
{
    if (s->timer != 0) {
        s->timer--;
        return;
    }
    s->idx++;
    s->en_mask |= bit(s->idx);
    s->t_en[s->idx] = (int32_t)s->t;
    s->pg_cnt = 0;
    s->state = SEQ_RAMP;
}

static void step_shutdown(seq_t *s)
{
    if (s->timer != 0) {
        s->timer--;
        return;
    }
    /* Last rail up is the first one down. */
    for (uint8_t n = s->cfg.num_rails; n > 0; n--) {
#if RG_MUTATION == 2
        uint8_t i = (uint8_t)(s->cfg.num_rails - n);
#else
        uint8_t i = (uint8_t)(n - 1u);
#endif
        if (s->en_mask & bit(i)) {
            s->en_mask &= (uint8_t)~bit(i);
            s->t_dis[i] = (int32_t)s->t;
            s->timer = delay_ticks(s->cfg.off_delay_ms[i]);
            break;
        }
    }
    if (s->en_mask == 0) {
        s->state = SEQ_OFF;
        s->timer = 0;
    }
}

void seq_tick(seq_t *s, const seq_in_t *in)
{
    bool active = s->state == SEQ_RAMP || s->state == SEQ_DELAY || s->state == SEQ_ON;

    if (!(active && check_faults(s, in))) {
        switch (s->state) {
        case SEQ_RAMP:     step_ramp(s, in); break;
        case SEQ_DELAY:    step_delay(s);    break;
        case SEQ_SHUTDOWN: step_shutdown(s); break;
        case SEQ_OFF:
        case SEQ_ON:
        case SEQ_FAULT:
        default:
            break;
        }
    }
    s->t++;
}

const char *seq_state_name(seq_state_t st)
{
    switch (st) {
    case SEQ_OFF:      return "OFF";
    case SEQ_RAMP:     return "RAMP";
    case SEQ_DELAY:    return "DELAY";
    case SEQ_ON:       return "ON";
    case SEQ_SHUTDOWN: return "SHUTDOWN";
    case SEQ_FAULT:    return "FAULT";
    default:           return "?";
    }
}
