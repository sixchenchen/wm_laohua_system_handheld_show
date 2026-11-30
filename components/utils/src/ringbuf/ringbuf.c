#include "utils/ringbuf/ringbuf.h"

struct utils_ringbuf {
    uint8_t *buf;
    size_t capacity;
    size_t head;
    size_t tail;
};

utils_ringbuf_t *utils_ringbuf_create(size_t capacity)
{
    // TODO: 实现环形缓冲区
    (void)capacity;
    return NULL;
}

void utils_ringbuf_destroy(utils_ringbuf_t *rb)
{
    (void)rb;
}

size_t utils_ringbuf_write(utils_ringbuf_t *rb, const uint8_t *data, size_t len)
{
    (void)rb;
    (void)data;
    (void)len;
    return 0;
}

size_t utils_ringbuf_read(utils_ringbuf_t *rb, uint8_t *out, size_t len)
{
    (void)rb;
    (void)out;
    (void)len;
    return 0;
}

size_t utils_ringbuf_used(const utils_ringbuf_t *rb)
{
    (void)rb;
    return 0;
}
