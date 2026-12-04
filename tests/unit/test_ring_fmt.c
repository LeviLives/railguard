#include "test.h"

#include "fmt.h"
#include "ring.h"

void test_ring_fmt(void)
{
    uint8_t store[8];
    ring_t  r;
    uint8_t b = 0;

    ring_init(&r, store, sizeof store);
    CHECK(!ring_get(&r, &b));
    for (uint8_t i = 0; i < 7; i++) {
        CHECK(ring_put(&r, (uint8_t)(i + 10)));
    }
    CHECK(!ring_put(&r, 99)); /* one slot stays empty */
    CHECK_EQ(ring_count(&r), 7);
    for (uint8_t i = 0; i < 7; i++) {
        CHECK(ring_get(&r, &b));
        CHECK_EQ(b, i + 10);
    }
    CHECK(!ring_get(&r, &b));

    /* order is preserved across many wrap-arounds */
    uint8_t next_in = 0, next_out = 0;
    for (int round = 0; round < 1000; round++) {
        int n = 1 + round % 6;
        for (int i = 0; i < n; i++) {
            CHECK(ring_put(&r, next_in++));
        }
        for (int i = 0; i < n; i++) {
            CHECK(ring_get(&r, &b));
            CHECK_EQ(b, next_out++);
        }
    }
    CHECK_EQ(ring_count(&r), 0);

    char  buf[16];
    out_t o;
    out_init(&o, buf, sizeof buf - 1);
    out_u32(&o, 0);
    out_ch(&o, ' ');
    out_u32(&o, 4294967295u);
    buf[o.len] = '\0';
    CHECK_STR(buf, "0 4294967295");
    out_reset(&o);
    out_i32(&o, INT32_MIN);
    buf[o.len] = '\0';
    CHECK_STR(buf, "-2147483648");
    CHECK(!o.truncated);
    out_str(&o, "more than fits");
    CHECK(o.truncated);
    CHECK_EQ(o.len, sizeof buf - 1); /* stopped at the limit */
}
