/* Redundant sending: every datagram is sent `copies` times, `delay_ms` apart.
 *
 * The first copy goes out immediately; the remaining copies sit in a small FIFO
 * queue until they come due. The caller drives the queue from its epoll loop: it
 * uses dupsend_next_due() to size the epoll timeout and dupsend_flush() to
 * release the copies that are due.
 *
 * Spacing the copies (instead of blasting them back to back) is what makes this
 * work on a policed link: a burst of identical datagrams is exactly what a rate
 * limiter drops, while copies a few milliseconds apart usually get through. */
#ifndef UFW_DUPSEND_H
#define UFW_DUPSEND_H

#include <stddef.h>
#include <stdint.h>

#include "common.h"

/* Nothing queued; also the value dupsend_next_due() returns in that case. */
#define UFW_DUPSEND_NONE UINT64_MAX

struct dupsend_ent;

/* Transmits one copy of a datagram; the callback logs its own errors. */
typedef void (*dupsend_tx_fn)(void *ctx, const uint8_t *buf, size_t len);

struct dupsend {
    dupsend_tx_fn tx;
    void *ctx;

    unsigned copies;   /* total transmissions per datagram; 1 disables duplication */
    uint64_t delay_ms; /* gap between two copies */

    struct dupsend_ent *head;
    struct dupsend_ent *tail;
    int queued;
    int max_queued;

    const char *who; /* prefix for log messages, e.g. "[client]" */
    struct ufw_ratelog rl_full;
};

/* copies < 1 is treated as 1, i.e. duplication disabled: every datagram is sent
 * once, right away, and the queue stays empty. */
void dupsend_init(struct dupsend *d, dupsend_tx_fn tx, void *ctx, unsigned copies,
                  uint64_t delay_ms, const char *who);

void dupsend_free(struct dupsend *d);

/* Sends the first copy of buf right now and queues the remaining copies. Returns
 * the time the next queued copy is due, or UFW_DUPSEND_NONE. */
uint64_t dupsend_send(struct dupsend *d, const uint8_t *buf, size_t len, uint64_t now);

/* Sends every copy that is due at `now`. Returns the time the next one is due,
 * or UFW_DUPSEND_NONE. */
uint64_t dupsend_flush(struct dupsend *d, uint64_t now);

/* Time the earliest queued copy is due, or UFW_DUPSEND_NONE. */
uint64_t dupsend_next_due(const struct dupsend *d);

#endif /* UFW_DUPSEND_H */
