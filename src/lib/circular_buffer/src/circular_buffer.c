#include <string.h>
#include "circular_buffer.h"

#ifdef ESP_PLATFORM
#define CBUF_IRAM             IRAM_ATTR
#define CBUF_LOCK(cb)         portENTER_CRITICAL(&(cb)->lock)
#define CBUF_UNLOCK(cb)       portEXIT_CRITICAL(&(cb)->lock)
#define CBUF_LOCK_ISR(cb)     portENTER_CRITICAL_ISR(&(cb)->lock)
#define CBUF_UNLOCK_ISR(cb)   portEXIT_CRITICAL_ISR(&(cb)->lock)
#else
#define CBUF_IRAM
#define CBUF_LOCK(cb)         ((void)(cb))
#define CBUF_UNLOCK(cb)       ((void)(cb))
#define CBUF_LOCK_ISR(cb)     ((void)(cb))
#define CBUF_UNLOCK_ISR(cb)   ((void)(cb))
#endif

static inline uint16_t cbuf_next_idx(uint16_t idx)
{
    return (uint16_t)((idx + 1U) % CBUF_CAPACITY);
}

void cbuf_init(cbuf_t *cb)
{
    if (cb == NULL) {
        return;
    }
    memset(cb, 0, sizeof(*cb));
#ifdef ESP_PLATFORM
    portMUX_INITIALIZE(&cb->lock);
#endif
}

void cbuf_reset(cbuf_t *cb)
{
    if (cb == NULL) {
        return;
    }
    CBUF_LOCK(cb);
    cb->head = 0U;
    cb->tail = 0U;
    CBUF_UNLOCK(cb);
}

CBUF_IRAM bool cbuf_push_isr(cbuf_t *cb, uint8_t byte)
{
    if (cb == NULL) {
        return false;
    }
    bool pushed = false;
    CBUF_LOCK_ISR(cb);
    uint16_t next_head = cbuf_next_idx(cb->head);
    if (next_head == cb->tail) {
        cb->overflow_count++;
    } else {
        cb->data[cb->head] = byte;
        cb->head = next_head;
        pushed = true;
    }
    CBUF_UNLOCK_ISR(cb);
    return pushed;
}

bool cbuf_push(cbuf_t *cb, uint8_t byte)
{
    if (cb == NULL) {
        return false;
    }
    bool pushed = false;
    CBUF_LOCK(cb);
    uint16_t next_head = cbuf_next_idx(cb->head);
    if (next_head == cb->tail) {
        cb->overflow_count++;
    } else {
        cb->data[cb->head] = byte;
        cb->head = next_head;
        pushed = true;
    }
    CBUF_UNLOCK(cb);
    return pushed;
}

CBUF_IRAM size_t cbuf_push_buf_isr(cbuf_t *cb, const uint8_t *src, size_t len)
{
    if (cb == NULL || src == NULL || len == 0U) {
        return 0U;
    }
    size_t written = 0U;
    CBUF_LOCK_ISR(cb);
    for (size_t i = 0; i < len; i++) {
        uint16_t next_head = cbuf_next_idx(cb->head);
        if (next_head == cb->tail) {
            cb->overflow_count += (uint32_t)(len - i);
            break;
        }
        cb->data[cb->head] = src[i];
        cb->head = next_head;
        written++;
    }
    CBUF_UNLOCK_ISR(cb);
    return written;
}

bool cbuf_pop(cbuf_t *cb, uint8_t *out_byte)
{
    if (cb == NULL || out_byte == NULL) {
        return false;
    }
    bool popped = false;
    CBUF_LOCK(cb);
    if (cb->head != cb->tail) {
        *out_byte = cb->data[cb->tail];
        cb->tail = cbuf_next_idx(cb->tail);
        popped = true;
    }
    CBUF_UNLOCK(cb);
    return popped;
}

size_t cbuf_pop_buf(cbuf_t *cb, uint8_t *dst, size_t max_len)
{
    if (cb == NULL || dst == NULL || max_len == 0U) {
        return 0U;
    }
    size_t read_n = 0U;
    CBUF_LOCK(cb);
    while (read_n < max_len && cb->head != cb->tail) {
        dst[read_n++] = cb->data[cb->tail];
        cb->tail = cbuf_next_idx(cb->tail);
    }
    CBUF_UNLOCK(cb);
    return read_n;
}

uint16_t cbuf_available(const cbuf_t *cb)
{
    if (cb == NULL) {
        return 0U;
    }
    return (uint16_t)((cb->head - cb->tail + CBUF_CAPACITY) % CBUF_CAPACITY);
}

uint16_t cbuf_free_space(const cbuf_t *cb)
{
    if (cb == NULL) {
        return 0U;
    }
    return (uint16_t)(CBUF_MAX_USABLE - cbuf_available(cb));
}

uint32_t cbuf_get_overflow_count(const cbuf_t *cb)
{
    if (cb == NULL) {
        return 0U;
    }
    return cb->overflow_count;
}
