#ifndef CIRCULAR_BUFFER_H
#define CIRCULAR_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "esp_attr.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define CBUF_CAPACITY    256U
#define CBUF_MAX_USABLE  (CBUF_CAPACITY - 1U) /* 255 bytes usable (1 sentinel slot) */

/**
 * @brief Fixed-size, ISR-safe ring buffer using Drop-New on overflow.
 */
typedef struct {
    uint8_t data[CBUF_CAPACITY];
    volatile uint16_t head;
    volatile uint16_t tail;
    volatile uint32_t overflow_count;
#ifdef ESP_PLATFORM
    portMUX_TYPE lock;
#endif
} cbuf_t;

void cbuf_init(cbuf_t *cb);
void cbuf_reset(cbuf_t *cb);

bool cbuf_push(cbuf_t *cb, uint8_t byte);
bool cbuf_push_isr(cbuf_t *cb, uint8_t byte);
size_t cbuf_push_buf_isr(cbuf_t *cb, const uint8_t *src, size_t len);

bool cbuf_pop(cbuf_t *cb, uint8_t *out_byte);
size_t cbuf_pop_buf(cbuf_t *cb, uint8_t *dst, size_t max_len);

uint16_t cbuf_available(const cbuf_t *cb);
uint16_t cbuf_free_space(const cbuf_t *cb);
uint32_t cbuf_get_overflow_count(const cbuf_t *cb);

#ifdef __cplusplus
}
#endif

#endif /* CIRCULAR_BUFFER_H */
