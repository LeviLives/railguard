#include "app.h"

#include <string.h>
#include "cmd.h"
#include "hal.h"

#define THERMAL_PERIOD_MS 100u

static void set_fan(app_t *app, uint16_t permille)
{
    app->fan_duty = permille;
    hal_fan_set_permille(permille);
}

static void update_thermal(app_t *app)
{
    uint16_t cal30, cal110;
    hal_temp_cal(&cal30, &cal110);
    app->temp_dc = telem_temp_dc(hal_temp_read_raw(), cal30, cal110);
    if (!app->fan_forced) {
        set_fan(app, fan_curve_permille(app->temp_dc, &app->fan_cfg));
    }
}

static void sample_rails(app_t *app)
{
    uint16_t vref = hal_adc_vref_mv();
    for (uint8_t i = 0; i < rg_board.num_rails; i++) {
        const rg_rail_t *r = &rg_board.rail[i];
        app->mv[i] = telem_counts_to_mv(hal_adc_read(r->sense_input), vref, r->div_num, r->div_den);
        if (app->seq.pg_mask & (1u << i)) {
            telem_stat_update(&app->stat[i], app->mv[i]);
        }
    }
}

static void apply_outputs(app_t *app)
{
    uint8_t changed = app->applied_en ^ app->seq.en_mask;
    for (uint8_t i = 0; i < rg_board.num_rails; i++) {
        if (changed & (1u << i)) {
            hal_rail_enable(i, (app->seq.en_mask & (1u << i)) != 0);
        }
    }
    app->applied_en = app->seq.en_mask;

    /* Status LED: solid when all rails are up, fast blink on a latched fault. */
    bool led = app->seq.state == SEQ_ON;
    if (app->seq.state == SEQ_FAULT) {
        led = ((app->seq.t / 100u) & 1u) != 0;
    }
    hal_led(led);
}

static void app_tick(app_t *app)
{
    sample_rails(app);
    if (app->seq.t % THERMAL_PERIOD_MS == 0) {
        update_thermal(app);
    }

    seq_in_t in;
    memset(&in, 0, sizeof in);
    for (uint8_t i = 0; i < rg_board.num_rails; i++) {
        in.mv[i] = app->mv[i];
    }
    in.temp_dc = app->temp_dc;
    in.estop = hal_estop();
    in.hb_kick = app->hb_kick;
    app->hb_kick = false;

    seq_tick(&app->seq, &in);
    apply_outputs(app);
}

static void send_reply(out_t *out)
{
    out_ch(out, '\n');
    hal_uart_write(out->buf, out->len);
}

static void finish_line(app_t *app)
{
    char buf[APP_OUT_MAX];
    out_t out;
    out_init(&out, buf, sizeof buf - 1u); /* keep room for the newline */

    int err;
    if (app->line_overflow) {
        err = CMD_ERR_OVERFLOW;
        cmd_write_error(&out, err);
    } else if (app->line_bad) {
        err = CMD_ERR_ARG;
        cmd_write_error(&out, err);
    } else {
        app->line[app->line_len] = '\0';
        err = cmd_execute(app, app->line, &out);
    }
    if (err != CMD_OK) {
        app->err_count++;
        app->last_err = (uint8_t)err;
    }
    out.cap = sizeof buf;
    send_reply(&out);
}

static void app_rx_byte(app_t *app, uint8_t b)
{
    if (b == '\r' || b == '\n') {
        if (app->line_len > 0 || app->line_overflow || app->line_bad) {
            finish_line(app);
        }
        app->line_len = 0;
        app->line_overflow = false;
        app->line_bad = false;
        return;
    }
    if (app->line_overflow) {
        return; /* swallow the rest of an over-long line */
    }
    if (b < 0x20u || b > 0x7Eu) {
        app->line_bad = true;
        return;
    }
    if (app->line_len >= APP_LINE_MAX) {
        app->line_overflow = true;
        return;
    }
    app->line[app->line_len++] = (char)b;
}

void app_load_defaults(app_t *app)
{
    for (uint8_t i = 0; i < rg_board.num_rails; i++) {
        hal_rail_enable(i, false);
        telem_stat_reset(&app->stat[i]);
    }
    uint32_t t = app->seq.t;
    seq_init(&app->seq, &rg_board);
    app->seq.t = t; /* time keeps running across a reset-to-defaults */
    app->applied_en = 0;
    app->hb_kick = false;
    app->fan_cfg.t_low_dc = rg_board.fan_t_low_dc;
    app->fan_cfg.t_high_dc = rg_board.fan_t_high_dc;
    app->fan_cfg.min_permille = rg_board.fan_min_permille;
    app->fan_forced = false;
    update_thermal(app);
}

void app_init(app_t *app)
{
    memset(app, 0, sizeof *app);
    app_load_defaults(app);
    app->ticks_done = hal_millis();

    static const char banner[] = "READY RailGuard " RG_VERSION "\n";
    hal_uart_write(banner, sizeof banner - 1u);
}

void app_poll(app_t *app)
{
    int b;
    while ((b = hal_uart_read()) >= 0) {
        app_rx_byte(app, (uint8_t)b);
    }

    /* One sequencer tick per elapsed millisecond; catch up if the loop was late. */
    uint32_t now = hal_millis();
    while (app->ticks_done != now) {
        app_tick(app);
        app->ticks_done++;
    }
    hal_watchdog_kick();
}
