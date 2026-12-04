/* Byte queue for one writer and one reader (for example an interrupt handler
 * and the main loop). Each side only writes its own index, so no lock is
 * needed. Capacity must be a power of two; one slot stays empty. */
#ifndef RG_RING_H
#define RG_RING_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t          *buf;
    uint16_t          mask;
    volatile uint16_t head; /* written by the producer */
    volatile uint16_t tail; /* written by the consumer */
} ring_t;

void     ring_init(ring_t *r, uint8_t *storage, uint16_t size_pow2);
bool     ring_put(ring_t *r, uint8_t byte); /* false when full */
bool     ring_get(ring_t *r, uint8_t *byte); /* false when empty */
uint16_t ring_count(const ring_t *r);

#endif
