#include "dupsend.h"

#include <stdlib.h>
#include <string.h>

/* Copies are queued for at most delay_ms, so even a few hundred packets per
 * second only ever has a handful of entries waiting. The cap is a safety net
 * for a stalled loop; hitting it only costs the extra copies. */
#define DUPSEND_MAX_QUEUED 1024

struct dupsend_ent {
    struct dupsend_ent *next;
    uint64_t due_ms;
    size_t len;
    uint8_t buf[];
};

void dupsend_init(struct dupsend *d, dupsend_tx_fn tx, void *ctx, unsigned copies,
                  uint64_t delay_ms, const char *who)
{
    memset(d, 0, sizeof(*d));
    d->tx = tx;
    d->ctx = ctx;
    d->copies = copies < 1 ? 1 : copies;
    d->delay_ms = delay_ms;
    d->max_queued = DUPSEND_MAX_QUEUED;
    d->who = who;
    ufw_ratelog_reset(&d->rl_full);
}

void dupsend_free(struct dupsend *d)
{
    struct dupsend_ent *e = d->head;

    while (e) {
        struct dupsend_ent *next = e->next;
        free(e);
        e = next;
    }
    d->head = d->tail = NULL;
    d->queued = 0;
}

uint64_t dupsend_next_due(const struct dupsend *d)
{
    return d->head ? d->head->due_ms : UFW_DUPSEND_NONE;
}

static int queue_copy(struct dupsend *d, const uint8_t *buf, size_t len, uint64_t due_ms)
{
    struct dupsend_ent *e;

    if (d->queued >= d->max_queued) {
        ufw_ratelog_emit(&d->rl_full, "WARN",
                         "%s duplicate queue is full (%d entries), dropping extra copies", d->who,
                         d->max_queued);
        return -1;
    }
    e = malloc(sizeof(*e) + len);
    if (!e) {
        ufw_ratelog_emit(&d->rl_full, "WARN", "%s out of memory queueing a copy", d->who);
        return -1;
    }
    e->next = NULL;
    e->due_ms = due_ms;
    e->len = len;
    memcpy(e->buf, buf, len);
    if (d->tail)
        d->tail->next = e;
    else
        d->head = e;
    d->tail = e;
    d->queued++;
    return 0;
}

uint64_t dupsend_send(struct dupsend *d, const uint8_t *buf, size_t len, uint64_t now)
{
    d->tx(d->ctx, buf, len);
    for (unsigned i = 1; i < d->copies; i++) {
        if (d->delay_ms == 0)
            d->tx(d->ctx, buf, len);
        else if (queue_copy(d, buf, len, now + d->delay_ms * i) != 0)
            break; /* queue full or out of memory: give up on the remaining copies */
    }
    return dupsend_next_due(d);
}

uint64_t dupsend_flush(struct dupsend *d, uint64_t now)
{
    while (d->head && d->head->due_ms <= now) {
        struct dupsend_ent *e = d->head;

        d->head = e->next;
        if (!d->head)
            d->tail = NULL;
        d->queued--;
        d->tx(d->ctx, e->buf, e->len);
        free(e);
    }
    return dupsend_next_due(d);
}
