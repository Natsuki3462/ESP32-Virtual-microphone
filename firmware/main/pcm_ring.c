#include "pcm_ring.h"

#include <string.h>

void pcm_ring_init(pcm_ring_t *r, uint8_t *buf, size_t cap)
{
    r->buf = buf;
    r->cap = cap;
    r->wr = 0;
    r->rd = 0;
}

void pcm_ring_reset(pcm_ring_t *r)
{
    r->wr = 0;
    r->rd = 0;
}

size_t pcm_ring_used(const pcm_ring_t *r)
{
    return r->wr - r->rd;
}

size_t pcm_ring_free(const pcm_ring_t *r)
{
    return r->cap - (r->wr - r->rd);
}

size_t pcm_ring_write(pcm_ring_t *r, const void *data, size_t len)
{
    size_t space = pcm_ring_free(r);
    if (len > space) {
        len = space;
    }
    if (len == 0) {
        return 0;
    }

    size_t wpos = r->wr % r->cap;
    size_t first = r->cap - wpos;
    if (first > len) {
        first = len;
    }
    memcpy(r->buf + wpos, data, first);
    if (len > first) {
        memcpy(r->buf, (const uint8_t *)data + first, len - first);
    }
    r->wr += len;
    return len;
}

size_t pcm_ring_read(pcm_ring_t *r, void *out, size_t len)
{
    size_t avail = pcm_ring_used(r);
    if (len > avail) {
        len = avail;
    }
    if (len == 0) {
        return 0;
    }

    size_t rpos = r->rd % r->cap;
    size_t first = r->cap - rpos;
    if (first > len) {
        first = len;
    }
    memcpy(out, r->buf + rpos, first);
    if (len > first) {
        memcpy((uint8_t *)out + first, r->buf, len - first);
    }
    r->rd += len;
    return len;
}

void pcm_ring_prefill_silence(pcm_ring_t *r, size_t target_bytes)
{
    if (target_bytes > pcm_ring_free(r)) {
        target_bytes = pcm_ring_free(r);
    }
    static const uint8_t zeros[256] = {0};
    size_t left = target_bytes;
    while (left > 0) {
        size_t n = left > sizeof(zeros) ? sizeof(zeros) : left;
        pcm_ring_write(r, zeros, n);
        left -= n;
    }
}
