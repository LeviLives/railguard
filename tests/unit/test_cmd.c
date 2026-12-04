/* The whole application on the simulated board: commands in, replies out,
 * with the rail model running underneath. */
#include "test.h"

#include <stdlib.h>
#include "app.h"
#include "hal.h"
#include "hal_sim.h"

static app_t app;
static char  reply[1024];

static void fresh(void)
{
    hal_init();
    app_init(&app);
    size_t n = sim_uart_drain(reply, sizeof reply - 1);
    reply[n] = '\0';
}

static const char *ask(const char *cmd)
{
    sim_uart_feed(cmd);
    sim_uart_feed("\n");
    app_poll(&app);
    size_t n = sim_uart_drain(reply, sizeof reply - 1);
    reply[n] = '\0';
    if (n > 0 && reply[n - 1] == '\n') {
        reply[n - 1] = '\0';
    }
    return reply;
}

static void run_ms(int ms)
{
    while (ms-- > 0) {
        sim_step_ms();
        app_poll(&app);
    }
}

static void test_protocol(void)
{
    fresh();
    CHECK_STR(reply, "READY RailGuard " RG_VERSION "\n"); /* boot banner */
    CHECK_STR(ask("*IDN?"), "LeviGuo,RailGuard,refcard-sim," RG_VERSION);
    CHECK_STR(ask("*idn?"), "LeviGuo,RailGuard,refcard-sim," RG_VERSION); /* case-insensitive */
    CHECK_STR(ask("  SEQ:STAT?  "), "OFF");                               /* stray spaces */
    CHECK_STR(ask("CONF:NRAIL?"), "3");

    CHECK_STR(ask("BOGUS"), "ERR 1 UNKNOWN_COMMAND");
    CHECK_STR(ask("SEQ:O"), "ERR 1 UNKNOWN_COMMAND");      /* prefixes are not accepted */
    CHECK_STR(ask("SEQ:ONN"), "ERR 1 UNKNOWN_COMMAND");
    CHECK_STR(ask("MEAS:VOLT?"), "ERR 2 BAD_ARGUMENT");    /* missing argument */
    CHECK_STR(ask("MEAS:VOLT? x"), "ERR 2 BAD_ARGUMENT");
    CHECK_STR(ask("MEAS:VOLT? 0,1"), "ERR 2 BAD_ARGUMENT"); /* too many */
    CHECK_STR(ask("MEAS:VOLT? 1 2"), "ERR 2 BAD_ARGUMENT");
    CHECK_STR(ask("MEAS:VOLT? 1234567890"), "ERR 2 BAD_ARGUMENT"); /* would overflow */
    CHECK_STR(ask("SEQ:ON 1"), "ERR 2 BAD_ARGUMENT");
    CHECK_STR(ask("MEAS:VOLT? 3"), "ERR 3 OUT_OF_RANGE");
    CHECK_STR(ask("MEAS:VOLT? -1"), "ERR 3 OUT_OF_RANGE");
    CHECK_STR(ask("SEQ:\001ON"), "ERR 2 BAD_ARGUMENT");    /* control character in the line */

    char longline[200];
    memset(longline, 'A', sizeof longline - 1);
    longline[sizeof longline - 1] = '\0';
    CHECK_STR(ask(longline), "ERR 5 LINE_TOO_LONG");
    CHECK_STR(ask("SEQ:STAT?"), "OFF"); /* and the next command still works */

    /* blank lines and CR LF endings produce exactly one reply */
    sim_uart_feed("\r\n\r\n*IDN?\r\n\n");
    app_poll(&app);
    size_t n = sim_uart_drain(reply, sizeof reply - 1);
    reply[n] = '\0';
    CHECK_STR(reply, "LeviGuo,RailGuard,refcard-sim," RG_VERSION "\n");

    CHECK_STR(ask("SYST:ERR?"), "13,5"); /* thirteen rejected lines so far, the last one too long */
    CHECK_STR(ask("SYST:BOOT?"), "POWER_ON");
}

static void test_power_cycle_and_fault(void)
{
    fresh();
    CHECK_STR(ask("FAULT?"), "0,-1,0,0,NONE");
    CHECK_STR(ask("SEQ:ON"), "OK");
    CHECK_STR(ask("SEQ:STAT?"), "RAMP,0");
    run_ms(80);
    CHECK_STR(ask("SEQ:STAT?"), "ON");
    CHECK_STR(ask("SEQ:EN?"), "7");
    CHECK_STR(ask("SEQ:CYC?"), "1");
    CHECK(sim_rail_enabled(0) && sim_rail_enabled(1) && sim_rail_enabled(2));
    CHECK(sim_led());
    CHECK(abs(atoi(ask("MEAS:VOLT? 0")) - 3300) <= 5);
    CHECK(abs(atoi(ask("MEAS:VOLT? 1")) - 1800) <= 5);
    CHECK(abs(atoi(ask("MEAS:VOLT? 2")) - 800) <= 5);

    CHECK_STR(ask("SEQ:ON"), "ERR 4 WRONG_STATE");
    CHECK_STR(ask("CONF:UV 0,2800"), "ERR 4 WRONG_STATE"); /* limits are locked while running */

    int mn, mx, avg, cnt;
    CHECK_EQ(sscanf(ask("MEAS:STAT? 1"), "%d,%d,%d,%d", &mn, &mx, &avg, &cnt), 4);
    CHECK(mn >= 1620 && mn <= avg && avg <= mx && mx <= 1805 && cnt > 0);

    /* sag the 1.8 V rail to 80%: undervoltage, everything off, fault latched */
    sim_rail_scale(1, 800);
    run_ms(40);
    CHECK_STR(ask("SEQ:STAT?"), "FAULT");
    CHECK_STR(ask("SEQ:EN?"), "0");
    CHECK(!sim_rail_enabled(0) && !sim_rail_enabled(1) && !sim_rail_enabled(2));
    int code, rail, value, t;
    CHECK_EQ(sscanf(ask("FAULT?"), "%d,%d,%d,%d", &code, &rail, &value, &t), 4);
    CHECK_EQ(code, FAULT_UV);
    CHECK_EQ(rail, 1);
    CHECK(value < 1565 && value > 1400);
    CHECK_STR(ask("SEQ:ON"), "ERR 4 WRONG_STATE");

    sim_rail_scale(1, 1000);
    CHECK_STR(ask("FAULT:CLR"), "OK");
    CHECK_STR(ask("SEQ:STAT?"), "OFF");
    CHECK_STR(ask("FAULT?"), "0,-1,0,0,NONE");
    CHECK(strncmp(ask("FAULT:LOG?"), "1;4,1,", 6) == 0);

    /* comes back up cleanly, then a commanded shutdown */
    run_ms(50);
    CHECK_STR(ask("SEQ:ON"), "OK");
    run_ms(80);
    CHECK_STR(ask("SEQ:STAT?"), "ON");
    CHECK_STR(ask("SEQ:OFF"), "OK");
    run_ms(1);
    CHECK_STR(ask("SEQ:STAT?"), "SHUTDOWN");
    CHECK_STR(ask("SEQ:EN?"), "3");
    run_ms(20);
    CHECK_STR(ask("SEQ:STAT?"), "OFF");

    CHECK_STR(ask("*RST"), "OK");
    CHECK_STR(ask("FAULT:LOG?"), "0");
}

static void test_configuration(void)
{
    fresh();
    CHECK_STR(ask("CONF:RAIL? 0"), "P3V3,3300,2970,2870,3630,50,10,5");
    CHECK_STR(ask("CONF:UV 0,3000"), "ERR 3 OUT_OF_RANGE"); /* at or above power-good */
    CHECK_STR(ask("CONF:OV 0,2900"), "ERR 3 OUT_OF_RANGE"); /* at or below power-good */
    CHECK_STR(ask("CONF:PG 0,2800"), "ERR 3 OUT_OF_RANGE"); /* below the undervoltage trip */
    CHECK_STR(ask("CONF:PG 0,3700"), "ERR 3 OUT_OF_RANGE"); /* above the overvoltage trip */
    CHECK_STR(ask("CONF:UV 5,100"), "ERR 3 OUT_OF_RANGE");  /* no such rail */
    CHECK_STR(ask("CONF:TOUT 0,0"), "ERR 3 OUT_OF_RANGE");
    CHECK_STR(ask("CONF:TOUT 0,10001"), "ERR 3 OUT_OF_RANGE");
    CHECK_STR(ask("CONF:DEB 0"), "ERR 3 OUT_OF_RANGE");
    CHECK_STR(ask("CONF:UV 0"), "ERR 2 BAD_ARGUMENT");

    CHECK_STR(ask("CONF:UV 0,2800"), "OK");
    CHECK_STR(ask("CONF:OV 0,0"), "OK"); /* 0 switches the check off */
    CHECK_STR(ask("CONF:PG 0,2900"), "OK");
    CHECK_STR(ask("CONF:TOUT 0,30"), "OK");
    CHECK_STR(ask("CONF:ONDEL 0,20"), "OK");
    CHECK_STR(ask("CONF:OFFDEL 0,7"), "OK");
    CHECK_STR(ask("CONF:RAIL? 0"), "P3V3,3300,2900,2800,0,30,20,7");
    CHECK_STR(ask("CONF:DEB 5"), "OK");
    CHECK_STR(ask("CONF:DEB?"), "5,2");
    CHECK_STR(ask("CONF:OT 600"), "OK");
    CHECK_STR(ask("CONF:OT?"), "600");

    CHECK_STR(ask("*RST"), "OK"); /* back to the board defaults */
    CHECK_STR(ask("CONF:RAIL? 0"), "P3V3,3300,2970,2870,3630,50,10,5");
    CHECK_STR(ask("CONF:DEB?"), "3,2");
}

static void test_thermal_and_heartbeat(void)
{
    fresh();
    run_ms(100);
    CHECK(abs(atoi(ask("MEAS:TEMP?")) - 300) <= 3);
    CHECK_STR(ask("FAN:DUTY?"), "200,AUTO"); /* cool: minimum speed */

    sim_set_temp_dc(525);
    run_ms(100);
    int duty = atoi(ask("FAN:DUTY?"));
    CHECK(duty >= 590 && duty <= 605); /* halfway up the curve */
    CHECK_EQ(sim_fan_permille(), duty);
    sim_set_temp_dc(760);
    run_ms(100);
    CHECK_STR(ask("FAN:DUTY?"), "1000,AUTO");

    CHECK_STR(ask("FAN:DUTY 333"), "OK");
    run_ms(200);
    CHECK_STR(ask("FAN:DUTY?"), "333,FORCED"); /* forced value survives thermal updates */
    CHECK_EQ(sim_fan_permille(), 333);
    CHECK_STR(ask("FAN:DUTY 1001"), "ERR 3 OUT_OF_RANGE");
    CHECK_STR(ask("FAN:AUTO"), "OK");
    CHECK_STR(ask("FAN:DUTY?"), "1000,AUTO");

    /* over-temperature trips only while the rails are on */
    sim_set_temp_dc(900);
    run_ms(200);
    CHECK_STR(ask("SEQ:STAT?"), "OFF");
    sim_set_temp_dc(300);
    run_ms(100);
    CHECK_STR(ask("SEQ:ON"), "OK");
    run_ms(80);
    sim_set_temp_dc(900);
    run_ms(110);
    CHECK_STR(ask("SEQ:STAT?"), "FAULT");
    CHECK(strncmp(ask("FAULT?"), "2,-1,", 5) == 0);
    sim_set_temp_dc(300);
    ask("FAULT:CLR");

    /* host heartbeat */
    CHECK_STR(ask("HB:TIM 50"), "OK");
    CHECK_STR(ask("HB:TIM?"), "50");
    run_ms(200); /* no heartbeat needed while off */
    CHECK_STR(ask("SEQ:STAT?"), "OFF");
    ask("SEQ:ON");
    for (int i = 0; i < 6; i++) {
        run_ms(30);
        CHECK_STR(ask("HB:KICK"), "OK");
    }
    CHECK_STR(ask("SEQ:STAT?"), "ON");
    run_ms(60); /* host goes quiet */
    CHECK_STR(ask("SEQ:STAT?"), "FAULT");
    CHECK(strncmp(ask("FAULT?"), "5,-1,50,", 8) == 0);
    CHECK_STR(ask("HB:TIM 600001"), "ERR 3 OUT_OF_RANGE");

    /* e-stop input */
    ask("FAULT:CLR");
    ask("HB:TIM 0");
    ask("SEQ:ON");
    run_ms(80);
    CHECK_STR(ask("SYST:ESTOP?"), "0");
    sim_set_estop(true);
    CHECK_STR(ask("SYST:ESTOP?"), "1"); /* the raw input, readable before the next tick acts on it */
    run_ms(1);
    CHECK_STR(ask("SEQ:STAT?"), "FAULT");
    CHECK(strncmp(ask("FAULT?"), "1,-1,", 5) == 0);
    sim_set_estop(false);
    CHECK_STR(ask("SYST:ESTOP?"), "0");
    CHECK_STR(ask("SEQ:STAT?"), "FAULT"); /* letting go does not clear the latch */
}

static void test_noise_immunity(void)
{
    /* +/-40 mV of ADC noise must not cause a false trip in 2 s. */
    fresh();
    sim_set_noise_mv(40);
    ask("SEQ:ON");
    run_ms(2000);
    CHECK_STR(ask("SEQ:STAT?"), "ON");
    CHECK_STR(ask("FAULT:LOG?"), "0");
}

void test_cmd(void)
{
    test_protocol();
    test_power_cycle_and_fault();
    test_configuration();
    test_thermal_and_heartbeat();
    test_noise_immunity();
}
