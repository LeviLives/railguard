#include "ring.h"

void ring_init(ring_t *r, uint8_t *storage, uint16_t size_pow2)
{
    r->buf = storage;
    r->mask = (uint16_t)(size_pow2 - 1u);
    r->head = 0;
    r->tail = 0;
}

bool ring_put(ring_t *r, uint8_t byte)
{
    uint16_t head = r->head;
    uint16_t next = (uint16_t)((head + 1u) & r->mask);
    if (next == r->tail) {
        return false;
    }
    r->buf[head] = byte;
    r->head = next;
    return true;
}

bool ring_get(ring_t *r, uint8_t *byte)
{
    uint16_t tail = r->tail;
    if (tail == r->head) {
        return false;
    }
    *byte = r->buf[tail];
    r->tail = (uint16_t)((tail + 1u) & r->mask);
    return true;
}

uint16_t ring_count(const ring_t *r)
{
    return (uint16_t)((r->head - r->tail) & r->mask);
}
