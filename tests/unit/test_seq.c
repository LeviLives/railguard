/* Directed tests for the sequencer: one behaviour per block, with the exact
 * tick each thing must happen on. Board: boards/refcard.c. */
#include "test.h"

#include "seq.h"

static seq_t    s;
static seq_in_t in;
static int      ovr_rail = -1; /* rail whose reading is forced, -1 = none */
static uint16_t ovr_mv;

static void fresh(void)
{
    seq_init(&s, &rg_board);
    memset(&in, 0, sizeof in);
    in.temp_dc = 300;
    ovr_rail = -1;
}

/* One tick with ideal rails: an enabled rail reads nominal, a disabled one 0. */
static void tick(void)
{
    for (uint8_t i = 0; i < rg_board.num_rails; i++) {
        in.mv[i] = (s.en_mask & (1u << i)) ? rg_board.rail[i].nominal_mv : 0;
    }
    if (ovr_rail >= 0) {
        in.mv[ovr_rail] = ovr_mv;
    }
    seq_tick(&s, &in);
}

static void ticks(int n)
{
    while (n-- > 0) {
        tick();
    }
}

static void power_up(void)
{
    fresh();
    CHECK_EQ(seq_cmd_on(&s), SEQ_OK);
    ticks(21);
    CHECK_EQ(s.state, SEQ_ON);
}

static void test_power_up_order_and_timing(void)
{
    fresh();
    CHECK_EQ(s.state, SEQ_OFF);
    CHECK_EQ(s.en_mask, 0);
    CHECK_EQ(seq_cmd_on(&s), SEQ_OK);
    CHECK_EQ(s.en_mask, 0x1);
    ticks(21);
    CHECK_EQ(s.state, SEQ_ON);
    CHECK_EQ(s.en_mask, 0x7);
    CHECK_EQ(s.cycles, 1);
    /* power-good needs 2 good samples; next rail follows on_delay later */
    CHECK_EQ(s.t_en[0], 0);
    CHECK_EQ(s.t_pg[0], 1);
    CHECK_EQ(s.t_en[1], 11); /* 1 + on_delay 10 */
    CHECK_EQ(s.t_pg[1], 13);
    CHECK_EQ(s.t_en[2], 18); /* 13 + on_delay 5 */
    CHECK_EQ(s.t_pg[2], 20);
    CHECK_EQ(s.fault.code, FAULT_NONE);

    /* a second ON while running is refused and changes nothing */
    CHECK_EQ(seq_cmd_on(&s), SEQ_ERR_STATE);
    CHECK_EQ(s.state, SEQ_ON);
}

static void test_commanded_shutdown_is_reverse_order(void)
{
    power_up();
    uint32_t t0 = s.t;
    seq_cmd_off(&s);
    CHECK_EQ(s.state, SEQ_SHUTDOWN);
    tick();
    CHECK_EQ(s.en_mask, 0x3); /* core rail goes first */
    ticks(5);
    CHECK_EQ(s.en_mask, 0x1);
    ticks(4);
    CHECK_EQ(s.en_mask, 0x1);
    tick();
    CHECK_EQ(s.en_mask, 0x0);
    CHECK_EQ(s.state, SEQ_OFF);
    CHECK_EQ(s.t_dis[2], t0);
    CHECK_EQ(s.t_dis[1], t0 + 5);
    CHECK_EQ(s.t_dis[0], t0 + 10);
    CHECK_EQ(s.fault.code, FAULT_NONE);
}

static void test_undervoltage_debounce(void)
{
    power_up();
    ovr_rail = 1;
    ovr_mv = 1500; /* below the 1565 mV trip */
    ticks(2);
    CHECK_EQ(s.state, SEQ_ON); /* two bad samples: still riding through */
    ovr_rail = -1;
    ticks(5);
    CHECK_EQ(s.state, SEQ_ON); /* recovered, counter cleared */

    ovr_rail = 1;
    ticks(2);
    CHECK_EQ(s.state, SEQ_ON);
    uint32_t t_trip = s.t;
    tick(); /* third consecutive bad sample */
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.en_mask, 0); /* every rail dropped in the same tick */
    CHECK_EQ(s.fault.code, FAULT_UV);
    CHECK_EQ(s.fault.rail, 1);
    CHECK_EQ(s.fault.value, 1500);
    CHECK_EQ(s.fault.t_ms, t_trip);
    CHECK_EQ(s.t_dis[0], t_trip);
    CHECK_EQ(s.t_dis[2], t_trip);
}

static void test_overvoltage(void)
{
    power_up();
    ovr_rail = 2;
    ovr_mv = 900; /* above the 880 mV trip */
    ticks(3);
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.fault.code, FAULT_OV);
    CHECK_EQ(s.fault.rail, 2);
    CHECK_EQ(s.fault.value, 900);

    /* overvoltage is watched from the moment a rail is enabled, not from power-good */
    fresh();
    ovr_rail = 0;
    ovr_mv = 3700;
    seq_cmd_on(&s);
    ticks(3);
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.fault.code, FAULT_OV);
    CHECK_EQ(s.fault.t_ms, 2);
}

static void test_ramp_timeout(void)
{
    fresh();
    ovr_rail = 0;
    ovr_mv = 0; /* regulator never starts */
    seq_cmd_on(&s);
    ticks(50);
    CHECK_EQ(s.state, SEQ_RAMP);
    tick();
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.fault.code, FAULT_RAMP_TIMEOUT);
    CHECK_EQ(s.fault.rail, 0);
    CHECK_EQ(s.fault.t_ms, 50); /* exactly ramp_timeout after the enable at tick 0 */
    CHECK_EQ(s.en_mask, 0);

    /* a rail that stalls just under power-good also times out, later rails never start */
    fresh();
    seq_cmd_on(&s);
    ticks(12);
    ovr_rail = 1;
    ovr_mv = 1600;
    ticks(60);
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.fault.code, FAULT_RAMP_TIMEOUT);
    CHECK_EQ(s.fault.rail, 1);
    CHECK_EQ(s.fault.t_ms, (uint32_t)s.t_en[1] + 50u); /* same allowance as the first rail */
    CHECK_EQ(s.t_en[2], SEQ_T_NONE);
}

static void test_estop_overtemp_heartbeat(void)
{
    power_up();
    in.estop = true;
    tick();
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.fault.code, FAULT_ESTOP);
    CHECK_EQ(s.fault.rail, SEQ_NO_RAIL);

    power_up();
    in.temp_dc = 850;
    ticks(2);
    CHECK_EQ(s.state, SEQ_ON);
    in.temp_dc = 849;
    tick();
    in.temp_dc = 851;
    ticks(2);
    CHECK_EQ(s.state, SEQ_ON); /* the dip reset the counter */
    tick();
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.fault.code, FAULT_OVERTEMP);
    CHECK_EQ(s.fault.value, 851);

    /* heartbeat: kicks keep it alive, silence trips it */
    fresh();
    s.cfg.hb_timeout_ms = 20;
    seq_cmd_on(&s);
    for (int i = 0; i < 100; i++) {
        in.hb_kick = (i % 10) == 0;
        tick();
    }
    CHECK_EQ(s.state, SEQ_ON);
    in.hb_kick = false;
    ticks(10);
    CHECK_EQ(s.state, SEQ_ON);
    ticks(10);
    CHECK_EQ(s.state, SEQ_FAULT);
    CHECK_EQ(s.fault.code, FAULT_HEARTBEAT);
    CHECK_EQ(s.fault.value, 20);

    /* e-stop wins when several faults land on the same tick */
    power_up();
    in.estop = true;
    in.temp_dc = 2000;
    ovr_rail = 0;
    ovr_mv = 0;
    tick();
    CHECK_EQ(s.fault.code, FAULT_ESTOP);
}

static void test_fault_latch_clear_and_log(void)
{
    power_up();
    in.estop = true;
    tick();
    in.estop = false;
    CHECK_EQ(s.state, SEQ_FAULT);
    ticks(100);
    CHECK_EQ(s.state, SEQ_FAULT);           /* stays latched */
    CHECK_EQ(seq_cmd_on(&s), SEQ_ERR_STATE); /* cannot restart over a fault */
    CHECK_EQ(s.en_mask, 0);
    seq_cmd_clear(&s);
    CHECK_EQ(s.state, SEQ_OFF);
    CHECK_EQ(s.fault.code, FAULT_NONE);
    CHECK_EQ(s.log_count, 1);               /* history survives the clear */
    CHECK_EQ(s.log[0].code, FAULT_ESTOP);
    CHECK_EQ(seq_cmd_on(&s), SEQ_OK);

    /* the log keeps the newest RG_FAULT_LOG_LEN entries */
    fresh();
    for (int i = 0; i < 11; i++) {
        seq_cmd_on(&s);
        in.estop = true;
        tick();
        in.estop = false;
        seq_cmd_clear(&s);
    }
    CHECK_EQ(s.log_count, 11);
    CHECK_EQ(s.log[10 % RG_FAULT_LOG_LEN].t_ms, 10);
    CHECK_EQ(s.log[3].t_ms, 3); /* oldest surviving entry */
}

static void test_off_during_ramp_and_disabled_checks(void)
{
    /* OFF while still sequencing up only touches rails that were enabled */
    fresh();
    seq_cmd_on(&s);
    ticks(13); /* rail 1 is ramping, rail 2 not started */
    CHECK_EQ(s.en_mask, 0x3);
    seq_cmd_off(&s);
    ticks(6);
    CHECK_EQ(s.state, SEQ_OFF);
    CHECK_EQ(s.t_dis[2], SEQ_T_NONE);

    /* a limit of 0 disables that check */
    power_up();
    seq_cmd_off(&s);
    ticks(20);
    s.cfg.uv_mv[1] = 0;
    s.cfg.ov_mv[2] = 0;
    seq_cmd_on(&s);
    ticks(21);
    ovr_rail = 1;
    ovr_mv = 1000;
    ticks(10);
    CHECK_EQ(s.state, SEQ_ON);
    ovr_rail = 2;
    ovr_mv = 3000;
    ticks(10);
    CHECK_EQ(s.state, SEQ_ON);

    /* OFF and CLEAR are harmless when there is nothing to do */
    fresh();
    CHECK_EQ(seq_cmd_off(&s), SEQ_OK);
    CHECK_EQ(seq_cmd_clear(&s), SEQ_OK);
    CHECK_EQ(s.state, SEQ_OFF);
}

void test_seq(void)
{
    test_power_up_order_and_timing();
    test_commanded_shutdown_is_reverse_order();
    test_undervoltage_debounce();
    test_overvoltage();
    test_ramp_timeout();
    test_estop_overtemp_heartbeat();
    test_fault_latch_clear_and_log();
    test_off_during_ramp_and_disabled_checks();
}
