#include "cmd.h"

#include <stddef.h>
#include "hal.h"

#define CMD_MAX_ARGS 3
#define MV_MAX       20000
#define MS_MAX       10000

typedef int (*cmd_fn)(app_t *app, const int32_t *argv, out_t *out);

typedef struct {
    const char *name;
    uint8_t     argc;
    cmd_fn      fn;
} cmd_entry_t;

/* ---- small helpers ------------------------------------------------------ */

static char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* True when the first `len` characters of `token` equal `name`, ignoring case. */
static bool name_matches(const char *name, const char *token, size_t len)
{
    size_t i = 0;
    for (; i < len; i++) {
        if (name[i] == '\0' || upper(token[i]) != name[i]) {
            return false;
        }
    }
    return name[i] == '\0';
}

/* Comma-separated decimal integers, at most nine digits each. */
static int parse_args(const char *p, int32_t *argv, uint8_t *argc)
{
    *argc = 0;
    while (*p == ' ') {
        p++;
    }
    if (*p == '\0') {
        return CMD_OK;
    }
    for (;;) {
        if (*argc >= CMD_MAX_ARGS) {
            return CMD_ERR_ARG;
        }
        bool neg = false;
        if (*p == '-') {
            neg = true;
            p++;
        }
        if (*p < '0' || *p > '9') {
            return CMD_ERR_ARG;
        }
        int32_t v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            if (++digits > 9) {
                return CMD_ERR_ARG;
            }
            v = v * 10 + (*p - '0');
            p++;
        }
        argv[(*argc)++] = neg ? -v : v;
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0') {
            return CMD_OK;
        }
        if (*p != ',') {
            return CMD_ERR_ARG;
        }
        p++;
        while (*p == ' ') {
            p++;
        }
    }
}

static bool rail_ok(const app_t *app, int32_t v)
{
    return v >= 0 && v < app->seq.cfg.num_rails;
}

static bool in_range(int32_t v, int32_t lo, int32_t hi)
{
    return v >= lo && v <= hi;
}

static const char *fault_name(uint8_t code)
{
    switch (code) {
    case FAULT_NONE:         return "NONE";
    case FAULT_ESTOP:        return "ESTOP";
    case FAULT_OVERTEMP:     return "OVERTEMP";
    case FAULT_OV:           return "OV";
    case FAULT_UV:           return "UV";
    case FAULT_HEARTBEAT:    return "HEARTBEAT";
    case FAULT_RAMP_TIMEOUT: return "RAMP_TIMEOUT";
    default:                 return "?";
    }
}

static void out_fault(out_t *out, const fault_rec_t *f)
{
    out_u32(out, f->code);
    out_ch(out, ',');
    out_i32(out, f->rail == SEQ_NO_RAIL ? -1 : (int32_t)f->rail);
    out_ch(out, ',');
    out_i32(out, f->value);
    out_ch(out, ',');
    out_u32(out, f->t_ms);
}

/* ---- identity and system ------------------------------------------------ */

static int c_idn(app_t *app, const int32_t *argv, out_t *out)
{
    (void)app; (void)argv;
    out_str(out, "LeviGuo,RailGuard,");
    out_str(out, rg_board.name);
    out_ch(out, '-');
    out_str(out, hal_port_name());
    out_str(out, "," RG_VERSION);
    return CMD_OK;
}

static int c_rst(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv; (void)out;
    app_load_defaults(app);
    return CMD_OK;
}

static int c_uptime(app_t *app, const int32_t *argv, out_t *out)
{
    (void)app; (void)argv;
    out_u32(out, hal_millis());
    return CMD_OK;
}

static int c_boot(app_t *app, const int32_t *argv, out_t *out)
{
    (void)app; (void)argv;
    out_str(out, hal_reset_cause());
    return CMD_OK;
}

static int c_err(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_u32(out, app->err_count);
    out_ch(out, ',');
    out_u32(out, app->last_err);
    return CMD_OK;
}

/* The raw emergency-stop input, whatever the sequencer state. Lets a test
 * (or a person at the bench) see the button without tripping anything. */
static int c_estop(app_t *app, const int32_t *argv, out_t *out)
{
    (void)app; (void)argv;
    out_u32(out, hal_estop() ? 1u : 0u);
    return CMD_OK;
}

/* ---- sequencer ---------------------------------------------------------- */

static int c_seq_on(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv; (void)out;
    return seq_cmd_on(&app->seq) == SEQ_OK ? CMD_OK : CMD_ERR_STATE;
}

static int c_seq_off(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv; (void)out;
    seq_cmd_off(&app->seq);
    return CMD_OK;
}

static int c_seq_stat(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_str(out, seq_state_name(app->seq.state));
    if (app->seq.state == SEQ_RAMP || app->seq.state == SEQ_DELAY) {
        out_ch(out, ',');
        out_u32(out, app->seq.idx);
    }
    return CMD_OK;
}

static int c_seq_en(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_u32(out, app->seq.en_mask);
    return CMD_OK;
}

static int c_seq_tim(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    for (uint8_t i = 0; i < app->seq.cfg.num_rails; i++) {
        if (i != 0) {
            out_ch(out, ';');
        }
        out_i32(out, app->seq.t_en[i]);
        out_ch(out, ',');
        out_i32(out, app->seq.t_pg[i]);
        out_ch(out, ',');
        out_i32(out, app->seq.t_dis[i]);
    }
    return CMD_OK;
}

static int c_seq_cyc(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_u32(out, app->seq.cycles);
    return CMD_OK;
}

/* ---- measurements ------------------------------------------------------- */

static int c_meas_volt(app_t *app, const int32_t *argv, out_t *out)
{
    if (!rail_ok(app, argv[0])) {
        return CMD_ERR_RANGE;
    }
    out_u32(out, app->mv[argv[0]]);
    return CMD_OK;
}

static int c_meas_volt_all(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    for (uint8_t i = 0; i < app->seq.cfg.num_rails; i++) {
        if (i != 0) {
            out_ch(out, ',');
        }
        out_u32(out, app->mv[i]);
    }
    return CMD_OK;
}

static int c_meas_stat(app_t *app, const int32_t *argv, out_t *out)
{
    if (!rail_ok(app, argv[0])) {
        return CMD_ERR_RANGE;
    }
    const telem_stat_t *st = &app->stat[argv[0]];
    out_u32(out, st->min);
    out_ch(out, ',');
    out_u32(out, st->max);
    out_ch(out, ',');
    out_u32(out, telem_stat_avg(st));
    out_ch(out, ',');
    out_u32(out, st->n);
    return CMD_OK;
}

static int c_meas_stat_clr(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv; (void)out;
    for (uint8_t i = 0; i < RG_MAX_RAILS; i++) {
        telem_stat_reset(&app->stat[i]);
    }
    return CMD_OK;
}

static int c_meas_temp(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_i32(out, app->temp_dc);
    return CMD_OK;
}

/* ---- faults ------------------------------------------------------------- */

static int c_fault(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_fault(out, &app->seq.fault);
    out_ch(out, ',');
    out_str(out, fault_name(app->seq.fault.code));
    return CMD_OK;
}

static int c_fault_clr(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv; (void)out;
    seq_cmd_clear(&app->seq);
    return CMD_OK;
}

static int c_fault_log(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    const seq_t *s = &app->seq;
    uint32_t stored = s->log_count < RG_FAULT_LOG_LEN ? s->log_count : RG_FAULT_LOG_LEN;
    out_u32(out, s->log_count);
    for (uint32_t k = 0; k < stored; k++) { /* oldest first */
        uint32_t pos = (s->log_count - stored + k) % RG_FAULT_LOG_LEN;
        out_ch(out, ';');
        out_fault(out, &s->log[pos]);
    }
    return CMD_OK;
}

/* ---- configuration (only while the rails are off) ----------------------- */

static int c_conf_nrail(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_u32(out, app->seq.cfg.num_rails);
    return CMD_OK;
}

static int c_conf_rail(app_t *app, const int32_t *argv, out_t *out)
{
    if (!rail_ok(app, argv[0])) {
        return CMD_ERR_RANGE;
    }
    uint8_t i = (uint8_t)argv[0];
    const seq_cfg_t *c = &app->seq.cfg;
    out_str(out, rg_board.rail[i].name);
    out_ch(out, ',');
    out_u32(out, rg_board.rail[i].nominal_mv);
    out_ch(out, ',');
    out_u32(out, c->pg_mv[i]);
    out_ch(out, ',');
    out_u32(out, c->uv_mv[i]);
    out_ch(out, ',');
    out_u32(out, c->ov_mv[i]);
    out_ch(out, ',');
    out_u32(out, c->ramp_timeout_ms[i]);
    out_ch(out, ',');
    out_u32(out, c->on_delay_ms[i]);
    out_ch(out, ',');
    out_u32(out, c->off_delay_ms[i]);
    return CMD_OK;
}

/* Shared checks for the per-rail setters. Returns CMD_OK and the rail index. */
static int conf_rail_guard(const app_t *app, const int32_t *argv, int32_t lo, int32_t hi, uint8_t *rail)
{
    if (app->seq.state != SEQ_OFF) {
        return CMD_ERR_STATE;
    }
    if (!rail_ok(app, argv[0]) || !in_range(argv[1], lo, hi)) {
        return CMD_ERR_RANGE;
    }
    *rail = (uint8_t)argv[0];
    return CMD_OK;
}

static int c_conf_pg(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    uint8_t i;
    int err = conf_rail_guard(app, argv, 1, MV_MAX, &i);
    if (err != CMD_OK) {
        return err;
    }
    seq_cfg_t *c = &app->seq.cfg;
    /* Power-good must sit above the undervoltage trip and below the overvoltage trip. */
    if (argv[1] <= c->uv_mv[i] || (c->ov_mv[i] != 0 && argv[1] >= c->ov_mv[i])) {
        return CMD_ERR_RANGE;
    }
    c->pg_mv[i] = (uint16_t)argv[1];
    return CMD_OK;
}

static int c_conf_uv(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    uint8_t i;
    int err = conf_rail_guard(app, argv, 0, MV_MAX, &i);
    if (err != CMD_OK) {
        return err;
    }
    if (argv[1] >= app->seq.cfg.pg_mv[i]) {
        return CMD_ERR_RANGE;
    }
    app->seq.cfg.uv_mv[i] = (uint16_t)argv[1];
    return CMD_OK;
}

static int c_conf_ov(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    uint8_t i;
    int err = conf_rail_guard(app, argv, 0, MV_MAX, &i);
    if (err != CMD_OK) {
        return err;
    }
    if (argv[1] != 0 && argv[1] <= app->seq.cfg.pg_mv[i]) {
        return CMD_ERR_RANGE;
    }
    app->seq.cfg.ov_mv[i] = (uint16_t)argv[1];
    return CMD_OK;
}

static int c_conf_tout(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    uint8_t i;
    int err = conf_rail_guard(app, argv, 1, MS_MAX, &i);
    if (err == CMD_OK) {
        app->seq.cfg.ramp_timeout_ms[i] = (uint16_t)argv[1];
    }
    return err;
}

static int c_conf_ondel(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    uint8_t i;
    int err = conf_rail_guard(app, argv, 0, MS_MAX, &i);
    if (err == CMD_OK) {
        app->seq.cfg.on_delay_ms[i] = (uint16_t)argv[1];
    }
    return err;
}

static int c_conf_offdel(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    uint8_t i;
    int err = conf_rail_guard(app, argv, 0, MS_MAX, &i);
    if (err == CMD_OK) {
        app->seq.cfg.off_delay_ms[i] = (uint16_t)argv[1];
    }
    return err;
}

static int c_conf_ot(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    if (app->seq.state != SEQ_OFF) {
        return CMD_ERR_STATE;
    }
    if (!in_range(argv[0], -400, 1500)) {
        return CMD_ERR_RANGE;
    }
    app->seq.cfg.ot_trip_dc = (int16_t)argv[0];
    return CMD_OK;
}

static int c_conf_ot_q(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_i32(out, app->seq.cfg.ot_trip_dc);
    return CMD_OK;
}

static int c_conf_deb(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    if (app->seq.state != SEQ_OFF) {
        return CMD_ERR_STATE;
    }
    if (!in_range(argv[0], 1, 20)) {
        return CMD_ERR_RANGE;
    }
    app->seq.cfg.fault_debounce = (uint8_t)argv[0];
    return CMD_OK;
}

static int c_conf_deb_q(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_u32(out, app->seq.cfg.fault_debounce);
    out_ch(out, ',');
    out_u32(out, app->seq.cfg.pg_debounce);
    return CMD_OK;
}

/* ---- host heartbeat ----------------------------------------------------- */

static int c_hb_tim(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    if (!in_range(argv[0], 0, 600000)) {
        return CMD_ERR_RANGE;
    }
    app->seq.cfg.hb_timeout_ms = (uint32_t)argv[0];
    app->seq.hb_age = 0;
    return CMD_OK;
}

static int c_hb_tim_q(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_u32(out, app->seq.cfg.hb_timeout_ms);
    return CMD_OK;
}

static int c_hb_kick(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv; (void)out;
    app->hb_kick = true;
    return CMD_OK;
}

/* ---- fan ---------------------------------------------------------------- */

static int c_fan_duty(app_t *app, const int32_t *argv, out_t *out)
{
    (void)out;
    if (!in_range(argv[0], 0, 1000)) {
        return CMD_ERR_RANGE;
    }
    app->fan_forced = true;
    app->fan_duty = (uint16_t)argv[0];
    hal_fan_set_permille(app->fan_duty);
    return CMD_OK;
}

static int c_fan_auto(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv; (void)out;
    app->fan_forced = false;
    app->fan_duty = fan_curve_permille(app->temp_dc, &app->fan_cfg);
    hal_fan_set_permille(app->fan_duty);
    return CMD_OK;
}

static int c_fan_duty_q(app_t *app, const int32_t *argv, out_t *out)
{
    (void)argv;
    out_u32(out, app->fan_duty);
    out_str(out, app->fan_forced ? ",FORCED" : ",AUTO");
    return CMD_OK;
}

/* ---- dispatch ----------------------------------------------------------- */

static const cmd_entry_t k_cmds[] = {
    { "*IDN?",          0, c_idn },
    { "*RST",           0, c_rst },
    { "SYST:UPT?",      0, c_uptime },
    { "SYST:BOOT?",     0, c_boot },
    { "SYST:ERR?",      0, c_err },
    { "SYST:ESTOP?",    0, c_estop },
    { "SEQ:ON",         0, c_seq_on },
    { "SEQ:OFF",        0, c_seq_off },
    { "SEQ:STAT?",      0, c_seq_stat },
    { "SEQ:EN?",        0, c_seq_en },
    { "SEQ:TIM?",       0, c_seq_tim },
    { "SEQ:CYC?",       0, c_seq_cyc },
    { "MEAS:VOLT?",     1, c_meas_volt },
    { "MEAS:VOLT:ALL?", 0, c_meas_volt_all },
    { "MEAS:STAT?",     1, c_meas_stat },
    { "MEAS:STAT:CLR",  0, c_meas_stat_clr },
    { "MEAS:TEMP?",     0, c_meas_temp },
    { "FAULT?",         0, c_fault },
    { "FAULT:CLR",      0, c_fault_clr },
    { "FAULT:LOG?",     0, c_fault_log },
    { "CONF:NRAIL?",    0, c_conf_nrail },
    { "CONF:RAIL?",     1, c_conf_rail },
    { "CONF:PG",        2, c_conf_pg },
    { "CONF:UV",        2, c_conf_uv },
    { "CONF:OV",        2, c_conf_ov },
    { "CONF:TOUT",      2, c_conf_tout },
    { "CONF:ONDEL",     2, c_conf_ondel },
    { "CONF:OFFDEL",    2, c_conf_offdel },
    { "CONF:OT",        1, c_conf_ot },
    { "CONF:OT?",       0, c_conf_ot_q },
    { "CONF:DEB",       1, c_conf_deb },
    { "CONF:DEB?",      0, c_conf_deb_q },
    { "HB:TIM",         1, c_hb_tim },
    { "HB:TIM?",        0, c_hb_tim_q },
    { "HB:KICK",        0, c_hb_kick },
    { "FAN:DUTY",       1, c_fan_duty },
    { "FAN:DUTY?",      0, c_fan_duty_q },
    { "FAN:AUTO",       0, c_fan_auto },
};

void cmd_write_error(out_t *out, int code)
{
    static const char *const names[] = {
        "OK", "UNKNOWN_COMMAND", "BAD_ARGUMENT", "OUT_OF_RANGE", "WRONG_STATE", "LINE_TOO_LONG",
    };
    out_reset(out);
    out_str(out, "ERR ");
    out_u32(out, (uint32_t)code);
    out_ch(out, ' ');
    out_str(out, (code >= 0 && code <= CMD_ERR_OVERFLOW) ? names[code] : "?");
}

int cmd_execute(app_t *app, const char *line, out_t *out)
{
    while (*line == ' ') {
        line++;
    }
    size_t len = 0;
    while (line[len] != '\0' && line[len] != ' ') {
        len++;
    }

    int err = CMD_ERR_UNKNOWN;
    for (size_t i = 0; i < sizeof k_cmds / sizeof k_cmds[0]; i++) {
        if (!name_matches(k_cmds[i].name, line, len)) {
            continue;
        }
        int32_t argv[CMD_MAX_ARGS] = { 0 };
        uint8_t argc = 0;
        err = parse_args(line + len, argv, &argc);
        if (err == CMD_OK && argc != k_cmds[i].argc) {
            err = CMD_ERR_ARG;
        }
        if (err == CMD_OK) {
            err = k_cmds[i].fn(app, argv, out);
        }
        break;
    }

    if (err != CMD_OK || out->truncated) {
        cmd_write_error(out, err != CMD_OK ? err : CMD_ERR_OVERFLOW);
        return err != CMD_OK ? err : CMD_ERR_OVERFLOW;
    }
    if (out->len == 0) {
        out_str(out, "OK");
    }
    return CMD_OK;
}
