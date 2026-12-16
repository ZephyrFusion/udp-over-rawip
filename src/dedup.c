#include "dedup.h"

#include <string.h>

void dedup_reset(struct dedup *d)
{
    memset(d, 0, sizeof(*d));
}

/* Forgets the entries that are too old to be the second copy of anything we
 * could still receive. Entries are kept in arrival order, so the expired ones
 * are always at the head. */
static void dedup_expire(struct dedup *d, uint64_t now_ms)
{
    while (d->count > 0) {
        const struct dedup_entry *e = &d->ring[d->head];

        /* Unsigned subtraction: a timestamp from the future (which a monotonic
         * clock never produces) ages the entry out at once instead of keeping
         * it forever. */
        if (now_ms - e->ts_ms <= UFW_DEDUP_MAX_AGE_MS)
            break;
        d->head = (d->head + 1) % UFW_DEDUP_RING;
        d->count--;
    }
}

int dedup_admit(struct dedup *d, uint32_t seq, uint64_t now_ms)
{
    struct dedup_entry *e;
    uint32_t i;

    dedup_expire(d, now_ms);

    for (i = 0; i < d->count; i++) {
        if (d->ring[(d->head + i) % UFW_DEDUP_RING].seq == seq) {
            d->dup++;
            return 0;
        }
    }

    /* The ring keeps arrival order, so a full ring evicts its oldest entry. */
    if (d->count == UFW_DEDUP_RING) {
        d->head = (d->head + 1) % UFW_DEDUP_RING;
        d->count--;
    }
    e = &d->ring[(d->head + d->count) % UFW_DEDUP_RING];
    e->seq = seq;
    e->ts_ms = now_ms;
    d->count++;
    d->seen++;
    return 1;
}
