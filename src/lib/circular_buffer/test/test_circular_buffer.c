#include <assert.h>
#include <stdio.h>
#include "circular_buffer.h"

int main(void)
{
    printf("=== Host Unit Test: circular_buffer (AC-02) ===\n");

    cbuf_t cb;
    cbuf_init(&cb);

    /* 1. Empty state */
    uint8_t val = 0xAAU;
    assert(cbuf_available(&cb) == 0U);
    assert(cbuf_free_space(&cb) == CBUF_MAX_USABLE);
    assert(cbuf_pop(&cb, &val) == false);
    assert(val == 0xAAU);

    /* 2. Wrap-around across index 255 -> 0 */
    for (uint16_t i = 0; i < 200U; i++) {
        assert(cbuf_push(&cb, (uint8_t)(i & 0xFFU)) == true);
    }
    assert(cbuf_available(&cb) == 200U);
    for (uint16_t i = 0; i < 150U; i++) {
        assert(cbuf_pop(&cb, &val) == true);
        assert(val == (uint8_t)(i & 0xFFU));
    }
    assert(cbuf_available(&cb) == 50U);

    for (uint16_t i = 200U; i < 400U; i++) {
        assert(cbuf_push(&cb, (uint8_t)(i & 0xFFU)) == true);
    }
    assert(cbuf_available(&cb) == 250U);
    for (uint16_t i = 150U; i < 400U; i++) {
        assert(cbuf_pop(&cb, &val) == true);
        assert(val == (uint8_t)(i & 0xFFU));
    }
    assert(cbuf_available(&cb) == 0U);

    /* 3. AC-02: Drop-new on overflow & overflow_count */
    cbuf_init(&cb);
    for (uint16_t i = 0; i < CBUF_MAX_USABLE; i++) {
        assert(cbuf_push(&cb, (uint8_t)(i & 0xFFU)) == true);
    }
    assert(cbuf_available(&cb) == CBUF_MAX_USABLE);
    assert(cbuf_free_space(&cb) == 0U);

    for (int i = 0; i < 5; i++) {
        assert(cbuf_push(&cb, 0xEEU) == false);
        assert(cbuf_push_isr(&cb, 0xDDU) == false);
    }
    assert(cbuf_get_overflow_count(&cb) == 10U);
    for (uint16_t i = 0; i < CBUF_MAX_USABLE; i++) {
        assert(cbuf_pop(&cb, &val) == true);
        assert(val == (uint8_t)(i & 0xFFU));
    }
    assert(cbuf_available(&cb) == 0U);

    /* 4. Batch push_buf_isr partial overflow & pop_buf */
    cbuf_init(&cb);
    uint8_t fill[250];
    for (size_t i = 0; i < sizeof(fill); i++) {
        fill[i] = (uint8_t)i;
    }
    assert(cbuf_push_buf_isr(&cb, fill, sizeof(fill)) == 250U);

    uint8_t extra[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    assert(cbuf_push_buf_isr(&cb, extra, sizeof(extra)) == 5U);
    assert(cbuf_get_overflow_count(&cb) == 5U);
    assert(cbuf_available(&cb) == CBUF_MAX_USABLE);

    uint8_t out[260];
    assert(cbuf_pop_buf(&cb, out, sizeof(out)) == CBUF_MAX_USABLE);
    assert(out[0] == 0U && out[249] == 249U && out[250] == 1U && out[254] == 5U);

    /* 5. Reset preserves overflow_count */
    assert(cbuf_push(&cb, 0x42U) == true);
    cbuf_reset(&cb);
    assert(cbuf_available(&cb) == 0U);
    assert(cbuf_get_overflow_count(&cb) == 5U);

    printf("[PASS] All circular_buffer tests passed (AC-02 drop-new & wrap-around verified)\n");
    return 0;
}
