/* Throw 200,000 hostile lines at the command interface while faults are being
 * injected underneath. It must never crash (the build runs under the address
 * and undefined-behaviour sanitizers), every reply must be a well-formed line,
 * and the safety rules below must hold after every step. */
#include "test.h"

#include "app.h"
#include "hal.h"
#include "hal_sim.h"

#define FUZZ_ITERATIONS 200000

static app_t    app;
static uint32_t rng = 0x1234567u;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static const char *const k_words[] = {
    "*IDN?", "*RST", "SYST:UPT?", "SYST:BOOT?", "SYST:ERR?", "SYST:ESTOP?", "SEQ:ON", "SEQ:OFF", "SEQ:STAT?",
    "SEQ:EN?", "SEQ:TIM?", "SEQ:CYC?", "MEAS:VOLT?", "MEAS:VOLT:ALL?", "MEAS:STAT?",
    "MEAS:STAT:CLR", "MEAS:TEMP?", "FAULT?", "FAULT:CLR", "FAULT:LOG?", "CONF:NRAIL?",
    "CONF:RAIL?", "CONF:PG", "CONF:UV", "CONF:OV", "CONF:TOUT", "CONF:ONDEL", "CONF:OFFDEL",
    "CONF:OT", "CONF:OT?", "CONF:DEB", "CONF:DEB?", "HB:TIM", "HB:TIM?", "HB:KICK", "FAN:DUTY",
    "FAN:DUTY?", "FAN:AUTO",
};
#define N_WORDS (sizeof k_words / sizeof k_words[0])

static size_t make_line(char *line, size_t cap)
{
    size_t n = 0;
    switch (rnd() % 4u) {
    case 0: /* pure noise, any byte except NUL */
        n = rnd() % 150u;
        for (size_t i = 0; i < n; i++) {
            line[i] = (char)(1u + rnd() % 255u);
        }
        break;
    case 1: /* a real command with numeric arguments, valid or not */
        n = (size_t)snprintf(line, cap, "%s %d,%d", k_words[rnd() % N_WORDS],
                             (int)(rnd() % 6u) - 1, (int)(rnd() % 30000u) - 5000);
        break;
    case 2: /* a real command with one argument */
        n = (size_t)snprintf(line, cap, "%s %d", k_words[rnd() % N_WORDS], (int)(rnd() % 1200u) - 100);
        break;
    default: /* a real command followed by junk */
        n = (size_t)snprintf(line, cap, "%s", k_words[rnd() % N_WORDS]);
        for (size_t extra = rnd() % 8u; extra > 0 && n + 1 < cap; extra--) {
            line[n++] = (char)(0x20u + rnd() % 0x5Fu);
        }
        break;
    }
    line[n] = '\0';
    return n;
}

void test_fuzz(void)
{
    static char out[8192];
    char        line[200];
    long        bad_reply = 0, bad_state = 0, replies = 0;
    long        saw_on = 0, saw_fault = 0;

    hal_init();
    app_init(&app);
    sim_uart_drain(out, sizeof out);

    for (int iter = 0; iter < FUZZ_ITERATIONS; iter++) {
        make_line(line, sizeof line);
        sim_uart_feed(line);
        sim_uart_feed("\n");
        app_poll(&app);

        size_t n = sim_uart_drain(out, sizeof out - 1);
        out[n] = '\0';
        if (n > 0 && out[n - 1] != '\n') {
            bad_reply++; /* a reply must be whole lines */
        }
        size_t line_len = 0;
        for (size_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)out[i];
            if (c == '\n') {
                if (line_len == 0 || line_len > APP_OUT_MAX) {
                    bad_reply++;
                }
                line_len = 0;
                replies++;
            } else {
                if (c < 0x20u || c > 0x7Eu) {
                    bad_reply++; /* only printable text may come back */
                }
                line_len++;
            }
        }

        /* shake the board now and then: half the time break something, half the time heal it */
        if (rnd() % 8u == 0) {
            uint8_t rail = (uint8_t)(rnd() % 3u);
            switch (rnd() % 10u) {
            case 0: sim_rail_scale(rail, (uint16_t)(600u + rnd() % 700u)); break;
            case 1: sim_rail_stuck(rail, true); break;
            case 2: sim_set_temp_dc((int16_t)(200 + (int)(rnd() % 800u))); break;
            case 3: sim_set_estop(true); break;
            case 4: sim_set_noise_mv((uint16_t)(rnd() % 30u)); break;
            default: /* healthy board */
                for (uint8_t i = 0; i < 3; i++) {
                    sim_rail_scale(i, 1000);
                    sim_rail_stuck(i, false);
                }
                sim_set_temp_dc(300);
                sim_set_estop(false);
                sim_set_noise_mv(0);
                break;
            }
            for (uint32_t ms = 1u + rnd() % 20u; ms > 0; ms--) {
                sim_step_ms();
                app_poll(&app);
            }
        }

        /* Outputs are written once per tick, so let one tick run before checking them. */
        sim_step_ms();
        app_poll(&app);

        /* safety rules that must hold no matter what was sent */
        const seq_t *s = &app.seq;
        saw_on += s->state == SEQ_ON;
        saw_fault += s->state == SEQ_FAULT;
        uint8_t all = (uint8_t)((1u << s->cfg.num_rails) - 1u);
        if ((s->en_mask & (uint8_t)~all) != 0) {
            bad_state++; /* never drive a rail that does not exist */
        }
        if ((s->state == SEQ_OFF || s->state == SEQ_FAULT) && s->en_mask != 0) {
            bad_state++; /* off means off */
        }
        if (s->state == SEQ_ON && s->en_mask != all) {
            bad_state++;
        }
        if (s->state == SEQ_FAULT && s->fault.code == FAULT_NONE) {
            bad_state++; /* a fault state always says why */
        }
        for (uint8_t i = 0; i < s->cfg.num_rails; i++) {
            if (sim_rail_enabled(i) != ((s->en_mask >> i) & 1u)) {
                bad_state++; /* pins always match the sequencer */
            }
            if (s->cfg.uv_mv[i] >= s->cfg.pg_mv[i] ||
                (s->cfg.ov_mv[i] != 0 && s->cfg.ov_mv[i] <= s->cfg.pg_mv[i])) {
                bad_state++; /* no command may leave the limits inconsistent */
            }
        }
    }

    printf("fuzz: %d lines sent, %ld replies, %ld ticks fully on, %ld ticks in fault\n",
           FUZZ_ITERATIONS, replies, saw_on, saw_fault);
    CHECK_EQ(bad_reply, 0);
    CHECK_EQ(bad_state, 0);
    CHECK(replies > FUZZ_ITERATIONS / 2);
    CHECK(saw_on > 100);     /* it did get fully powered up along the way */
    CHECK(saw_fault > 100);  /* and into a latched fault */
}
