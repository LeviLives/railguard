#include "fmt.h"

void out_init(out_t *o, char *buf, size_t cap)
{
    o->buf = buf;
    o->cap = cap;
    out_reset(o);
}

void out_reset(out_t *o)
{
    o->len = 0;
    o->truncated = false;
}

void out_ch(out_t *o, char c)
{
    if (o->len < o->cap) {
        o->buf[o->len++] = c;
    } else {
        o->truncated = true;
    }
}

void out_str(out_t *o, const char *s)
{
    while (*s != '\0') {
        out_ch(o, *s++);
    }
}

void out_u32(out_t *o, uint32_t v)
{
    char digits[10];
    int n = 0;
    do {
        digits[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0);
    while (n > 0) {
        out_ch(o, digits[--n]);
    }
}

void out_i32(out_t *o, int32_t v)
{
    if (v < 0) {
        out_ch(o, '-');
        out_u32(o, (uint32_t)0 - (uint32_t)v);
    } else {
        out_u32(o, (uint32_t)v);
    }
}
