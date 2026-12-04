/* Tiny bounded text builder, used instead of printf to keep the firmware
 * small and its output identical on every platform. Writes past the end are
 * dropped and flagged, never overflowed. */
#ifndef RG_FMT_H
#define RG_FMT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char  *buf;
    size_t cap;
    size_t len;
    bool   truncated;
} out_t;

void out_init(out_t *o, char *buf, size_t cap);
void out_reset(out_t *o);
void out_ch(out_t *o, char c);
void out_str(out_t *o, const char *s);
void out_u32(out_t *o, uint32_t v);
void out_i32(out_t *o, int32_t v);

#endif
