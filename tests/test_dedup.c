/* Unit tests for the sequence-number memory.
 *
 * Build and run with: make test-dedup   (or: cc -Isrc -o t tests/test_dedup.c src/dedup.c) */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "dedup.h"

/* A fresh window, with a time that keeps everything inside the age bound. */
#define T0 1000000ULL

static void test_sequential(void)
{
    struct dedup d;

    dedup_reset(&d);
    for (uint32_t i = 0; i < UFW_DEDUP_RING; i++)
        assert(dedup_admit(&d, i, T0) == 1);
    assert(d.seen == UFW_DEDUP_RING && d.dup == 0);
    /* replaying anything still remembered never gets through again */
    for (uint32_t i = 0; i < UFW_DEDUP_RING; i++)
        assert(dedup_admit(&d, i, T0) == 0);
    assert(d.seen == UFW_DEDUP_RING);
    assert(d.dup == UFW_DEDUP_RING);
}

static void test_duplicate_then_new(void)
{
    struct dedup d;

    dedup_reset(&d);
    assert(dedup_admit(&d, 10, T0) == 1);
    assert(dedup_admit(&d, 10, T0 + 50) == 0); /* second copy, 50 ms later */
    assert(dedup_admit(&d, 11, T0 + 60) == 1);
    assert(dedup_admit(&d, 10, T0 + 110) == 0); /* late copy of an older datagram */
    assert(dedup_admit(&d, 12, T0 + 220) == 1);
    assert(dedup_admit(&d, 11, T0 + 270) == 0);
    assert(dedup_admit(&d, 12, T0 + 270) == 0);
    assert(d.seen == 3 && d.dup == 4);
}

static void test_out_of_order(void)
{
    struct dedup d;

    dedup_reset(&d);
    assert(dedup_admit(&d, 100, T0) == 1);
    assert(dedup_admit(&d, 97, T0 + 5) == 1); /* reordered but new */
    assert(dedup_admit(&d, 99, T0 + 10) == 1);
    assert(dedup_admit(&d, 98, T0 + 15) == 1);
    assert(dedup_admit(&d, 97, T0 + 55) == 0); /* its second copy */
    assert(dedup_admit(&d, 101, T0 + 60) == 1);
    assert(dedup_admit(&d, 99, T0 + 70) == 0);
    assert(d.seen == 5 && d.dup == 2);
}

/* Length bound: the ring keeps the newest UFW_DEDUP_RING numbers, oldest out. */
static void test_ring_eviction(void)
{
    struct dedup d;

    dedup_reset(&d);
    for (uint32_t i = 0; i < UFW_DEDUP_RING; i++)
        assert(dedup_admit(&d, i, T0) == 1);
    assert(d.count == UFW_DEDUP_RING);
    assert(dedup_admit(&d, 0, T0) == 0);                    /* still remembered */
    assert(dedup_admit(&d, UFW_DEDUP_RING - 1, T0) == 0);   /* still remembered */
    /* one more datagram evicts the oldest number, so it can be admitted again */
    assert(dedup_admit(&d, UFW_DEDUP_RING, T0) == 1);
    assert(d.count == UFW_DEDUP_RING);
    assert(dedup_admit(&d, 0, T0) == 1);   /* forgotten, admitted (and evicts 1) */
    assert(dedup_admit(&d, 3, T0) == 0);   /* wider than the evicted edge: still remembered */
    assert(d.seen == UFW_DEDUP_RING + 2 && d.dup == 3);
}

/* Time bound: a number is forgotten UFW_DEDUP_MAX_AGE_MS after it was seen,
 * however empty the rest of the ring is. */
static void test_age_eviction(void)
{
    struct dedup d;

    dedup_reset(&d);
    assert(dedup_admit(&d, 7, T0) == 1);
    assert(dedup_admit(&d, 7, T0 + UFW_DEDUP_MAX_AGE_MS) == 0);     /* exactly at the edge */
    assert(dedup_admit(&d, 7, T0 + UFW_DEDUP_MAX_AGE_MS + 1) == 1); /* one ms too late */
    assert(d.count == 1);
    assert(d.seen == 2 && d.dup == 1);
}

/* The failure this window has to survive: the sending process restarts and
 * starts counting from 0 again. */
static void test_sender_restart(void)
{
    struct dedup d;

    dedup_reset(&d);
    /* The previous run gets far ahead: a number the new run will use again is
     * nowhere near the newest one, so the old sliding window would have thrown
     * every datagram of the new run away as stale. */
    for (uint32_t i = 0; i < 3; i++)
        assert(dedup_admit(&d, 1000000u + i, T0) == 1);
    for (uint32_t i = 0; i < 10; i++)
        assert(dedup_admit(&d, i, T0 + 1000) == 1);
    for (uint32_t i = 0; i < 10; i++)
        assert(dedup_admit(&d, i, T0 + 1050) == 0); /* its own second copies */
    assert(d.seen == 13 && d.dup == 10);
}

/* A restart that reuses numbers the window still remembers heals by itself as
 * soon as those numbers age out; nothing needs to be reset from the outside. */
static void test_sender_restart_within_window(void)
{
    struct dedup d;

    dedup_reset(&d);
    for (uint32_t i = 0; i < 100; i++)
        assert(dedup_admit(&d, i, T0) == 1);
    /* the peer restarts and sends 0 again before the old numbers aged out */
    assert(dedup_admit(&d, 0, T0 + 100) == 0);
    /* ... but wait long enough and the window is empty again */
    assert(dedup_admit(&d, 0, T0 + UFW_DEDUP_MAX_AGE_MS + 1) == 1);
    assert(dedup_admit(&d, 1, T0 + UFW_DEDUP_MAX_AGE_MS + 1) == 1);
    assert(d.count == 2);
}

/* An idle link must not keep numbers alive: this is the slow-link case, where
 * the ring takes minutes to fill and would otherwise remember the previous run. */
static void test_idle_link(void)
{
    struct dedup d;

    dedup_reset(&d);
    assert(dedup_admit(&d, 42, T0) == 1);
    /* one datagram per minute for ten minutes */
    for (uint64_t m = 1; m <= 10; m++)
        assert(dedup_admit(&d, (uint32_t)(42 + m), T0 + m * 60000) == 1);
    assert(d.count == 1); /* only the newest one is still remembered */
    assert(d.seen == 11 && d.dup == 0);
}

static void test_wraparound(void)
{
    struct dedup d;

    dedup_reset(&d);
    assert(dedup_admit(&d, 0xfffffff0u, T0) == 1);
    assert(dedup_admit(&d, 0xfffffff2u, T0) == 1);
    assert(dedup_admit(&d, 0xffffffffu, T0) == 1);
    assert(dedup_admit(&d, 0x00000000u, T0 + 10) == 1); /* wrapped */
    assert(dedup_admit(&d, 0xffffffffu, T0 + 20) == 0);
    assert(dedup_admit(&d, 0x00000001u, T0 + 30) == 1);
    assert(dedup_admit(&d, 0x00000000u, T0 + 40) == 0);
    assert(dedup_admit(&d, 0xfffffff0u, T0 + 50) == 0);
    assert(d.seen == 5 && d.dup == 3);
}

/* A clock that goes backwards (it must not, but) ages entries out instead of
 * pinning them in the ring forever. */
static void test_clock_jump_backwards(void)
{
    struct dedup d;

    dedup_reset(&d);
    assert(dedup_admit(&d, 5, T0) == 1);
    assert(dedup_admit(&d, 5, T0 - 10) == 1);
    assert(d.count == 1);
}

int main(void)
{
    test_sequential();
    test_duplicate_then_new();
    test_out_of_order();
    test_ring_eviction();
    test_age_eviction();
    test_sender_restart();
    test_sender_restart_within_window();
    test_idle_link();
    test_wraparound();
    test_clock_jump_backwards();
    printf("test_dedup: all tests passed\n");
    return 0;
}
