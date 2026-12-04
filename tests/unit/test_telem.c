#include "test.h"

#include "fan.h"
#include "telem.h"

void test_telem(void)
{
    /* counts -> mV, rounded to nearest */
    CHECK_EQ(telem_counts_to_mv(0, 3300, 1, 1), 0);
    CHECK_EQ(telem_counts_to_mv(4095, 3300, 1, 1), 3300);
    CHECK_EQ(telem_counts_to_mv(2048, 3300, 1, 1), 1650);
    CHECK_EQ(telem_counts_to_mv(2048, 3300, 2, 1), 3301); /* through a 2:1 divider */
    CHECK_EQ(telem_counts_to_mv(1, 3300, 1, 1), 1);
    CHECK_EQ(telem_counts_to_mv(5000, 3300, 1, 1), 3300); /* out-of-range counts clamp */
    CHECK_EQ(telem_counts_to_mv(4095, 3300, 1, 0), 0);    /* divide-by-zero guard */
    CHECK_EQ(telem_counts_to_mv(4095, 3300, 255, 1), 65535); /* saturates, no wrap */

    /* temperature from the two factory calibration points */
    CHECK_EQ(telem_temp_dc(943, 943, 1210), 300);
    CHECK_EQ(telem_temp_dc(1210, 943, 1210), 1100);
    CHECK_EQ(telem_temp_dc(1076, 943, 1210), 698);
    CHECK_EQ(telem_temp_dc(900, 943, 1210), 172);
    CHECK_EQ(telem_temp_dc(1000, 0, 0), INT16_MIN);       /* blank calibration area */
    CHECK_EQ(telem_temp_dc(1000, 1210, 943), INT16_MIN);

    /* running statistics */
    telem_stat_t st;
    telem_stat_reset(&st);
    CHECK_EQ(st.n, 0);
    telem_stat_update(&st, 1000);
    CHECK_EQ(st.min, 1000);
    CHECK_EQ(st.max, 1000);
    CHECK_EQ(telem_stat_avg(&st), 1000);
    telem_stat_update(&st, 1800);
    CHECK_EQ(st.min, 1000);
    CHECK_EQ(st.max, 1800);
    CHECK_EQ(st.last, 1800);
    CHECK_EQ(telem_stat_avg(&st), 1100); /* 1000 + (1800 - 1000) / 8 */
    telem_stat_update(&st, 200);
    CHECK_EQ(st.min, 200);
    CHECK_EQ(st.n, 3);
    for (int i = 0; i < 200; i++) {
        telem_stat_update(&st, 3300);
    }
    CHECK(telem_stat_avg(&st) >= 3299 && telem_stat_avg(&st) <= 3300); /* converges */

    /* fan curve */
    fan_cfg_t fan = { .t_low_dc = 350, .t_high_dc = 700, .min_permille = 200 };
    CHECK_EQ(fan_curve_permille(-100, &fan), 200);
    CHECK_EQ(fan_curve_permille(350, &fan), 200);
    CHECK_EQ(fan_curve_permille(525, &fan), 600);
    CHECK_EQ(fan_curve_permille(699, &fan), 997);
    CHECK_EQ(fan_curve_permille(700, &fan), 1000);
    CHECK_EQ(fan_curve_permille(2000, &fan), 1000);
    uint16_t prev = 0;
    for (int t = 0; t <= 1000; t++) { /* never decreases as it gets hotter */
        uint16_t d = fan_curve_permille((int16_t)t, &fan);
        CHECK(d >= prev && d <= 1000);
        prev = d;
    }
    fan_cfg_t bad = { .t_low_dc = 700, .t_high_dc = 350, .min_permille = 5000 };
    CHECK_EQ(fan_curve_permille(500, &bad), 1000); /* nonsense config fails toward more cooling */
}
