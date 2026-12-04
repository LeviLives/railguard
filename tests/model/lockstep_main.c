/* Drives the C sequencer one tick at a time from a script on stdin and prints
 * its full state after every tick. tests/model/test_lockstep.py generates the
 * script, runs the same stimulus through an independent Python model, and
 * compares the two line by line.
 *
 * Input:
 *   cfg <rails> <fault_debounce> <pg_debounce> <ot_trip> <hb_timeout>
 *   rail <pg> <uv> <ov> <ramp_timeout> <on_delay> <off_delay>     (one per rail)
 *   <cmd> <estop> <kick> <temp> <mv0> ... <mvN-1>                 (one per tick)
 * cmd: 0 none, 1 on, 2 off, 3 clear (applied before the tick). */
#include <stdio.h>
#include <string.h>

#include "seq.h"

int main(void)
{
    rg_board_t board;
    seq_t      s;
    int        n, deb, pgdeb, ot, hb;

    memset(&board, 0, sizeof board);
    if (scanf(" cfg %d %d %d %d %d", &n, &deb, &pgdeb, &ot, &hb) != 5 || n < 1 || n > RG_MAX_RAILS) {
        fprintf(stderr, "bad cfg line\n");
        return 2;
    }
    board.name = "lockstep";
    board.num_rails = (uint8_t)n;
    board.ot_trip_dc = (int16_t)ot;
    for (int i = 0; i < n; i++) {
        int pg, uv, ov, tout, ond, offd;
        if (scanf(" rail %d %d %d %d %d %d", &pg, &uv, &ov, &tout, &ond, &offd) != 6) {
            fprintf(stderr, "bad rail line\n");
            return 2;
        }
        board.rail[i].pg_mv = (uint16_t)pg;
        board.rail[i].uv_mv = (uint16_t)uv;
        board.rail[i].ov_mv = (uint16_t)ov;
        board.rail[i].ramp_timeout_ms = (uint16_t)tout;
        board.rail[i].on_delay_ms = (uint16_t)ond;
        board.rail[i].off_delay_ms = (uint16_t)offd;
    }
    seq_init(&s, &board);
    s.cfg.fault_debounce = (uint8_t)deb;
    s.cfg.pg_debounce = (uint8_t)pgdeb;
    s.cfg.hb_timeout_ms = (uint32_t)hb;

    for (;;) {
        int cmd, estop, kick, temp;
        seq_in_t in;
        memset(&in, 0, sizeof in);
        if (scanf("%d %d %d %d", &cmd, &estop, &kick, &temp) != 4) {
            break;
        }
        for (int i = 0; i < n; i++) {
            int mv;
            if (scanf("%d", &mv) != 1) {
                return 2;
            }
            in.mv[i] = (uint16_t)mv;
        }
        in.estop = estop != 0;
        in.hb_kick = kick != 0;
        in.temp_dc = (int16_t)temp;

        int result = 0;
        switch (cmd) {
        case 1: result = seq_cmd_on(&s); break;
        case 2: result = seq_cmd_off(&s); break;
        case 3: result = seq_cmd_clear(&s); break;
        default: break;
        }
        seq_tick(&s, &in);

        int idx = (s.state == SEQ_RAMP || s.state == SEQ_DELAY) ? s.idx : -1;
        printf("%d %d %d %u %u %u %d %ld %lu %lu %lu", result, (int)s.state, idx, s.en_mask, s.pg_mask,
               s.fault.code, s.fault.rail == SEQ_NO_RAIL ? -1 : (int)s.fault.rail, (long)s.fault.value,
               (unsigned long)s.fault.t_ms, (unsigned long)s.log_count, (unsigned long)s.cycles);
        for (int i = 0; i < n; i++) {
            printf(" %ld %ld %ld", (long)s.t_en[i], (long)s.t_pg[i], (long)s.t_dis[i]);
        }
        putchar('\n');
    }
    return 0;
}
