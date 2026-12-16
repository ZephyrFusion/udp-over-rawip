/* Duplicate suppression for the sequence numbers carried by FWD_TYPE_DATA_SEQ.
 *
 * The sender puts the same sequence number in every copy of a datagram, so a copy
 * that shows up twice is simply dropped. The receiver remembers the numbers it
 * admitted recently and drops a datagram whose number is still remembered.
 *
 * That memory is bounded both by count and by age:
 *
 *   - at most UFW_DEDUP_RING numbers are remembered, oldest evicted first. This
 *     caps the memory and the scan cost when the packet rate is high.
 *   - a number is forgotten UFW_DEDUP_MAX_AGE_MS after it was recorded. This is
 *     what lets the window recover on its own. Sequence numbers are only
 *     meaningful within one run of the sending process: a peer that restarts
 *     starts counting from 0 again, and a peer that was idle for a while comes
 *     back with the same numbers it was using before. On a slow link the count
 *     bound alone would keep the old numbers (and therewith the new run's
 *     numbers, which may collide with them) around for many minutes.
 *
 * A duplicate copy never travels more than the sender's duplicate_delay_ms
 * (50 ms by default) behind the original, so the age bound only has to cover
 * packet reordering on the network; UFW_DEDUP_MAX_AGE_MS leaves a very wide
 * margin on that.
 */
#ifndef UFW_DEDUP_H
#define UFW_DEDUP_H

#include <stdint.h>

/* Number of sequence numbers remembered at the same time. 4096 covers a
 * little under 70 seconds of Factorio traffic (60 packets per second) and is
 * still far more than the delay between the copies of one datagram. */
#define UFW_DEDUP_RING 4096
/* A remembered number is forgotten this many milliseconds after it was seen.
 * Must comfortably exceed duplicate_delay_ms plus any network reordering;
 * five seconds is a hundred times the default 50 ms gap. */
#define UFW_DEDUP_MAX_AGE_MS 5000

struct dedup_entry {
    uint32_t seq;   /* sequence number that was admitted */
    uint64_t ts_ms; /* monotonic time it was admitted at */
};

struct dedup {
    /* Remembered numbers in arrival order: the oldest entry is at head, and
     * count entries are in use, so the next free slot is (head + count) % ring. */
    struct dedup_entry ring[UFW_DEDUP_RING];
    uint32_t head;
    uint32_t count;

    uint64_t seen; /* datagrams admitted */
    uint64_t dup;  /* copies dropped as duplicates */
};

void dedup_reset(struct dedup *d);

/* now_ms must come from a monotonic millisecond clock. Returns 1 when the
 * datagram with this sequence number has not been seen recently (forward it), 0
 * when it is a duplicate (drop it). */
int dedup_admit(struct dedup *d, uint32_t seq, uint64_t now_ms);

#endif /* UFW_DEDUP_H */
