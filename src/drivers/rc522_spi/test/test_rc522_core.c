#include <assert.h>
#include <stdio.h>
#include "rc522_core.h"

int main(void)
{
    printf("=== Host Unit Test: rc522_core ===\n");

    /* 1. SPI address encoding (Datasheet 8.1.2) */
    assert(rc522_spi_addr_write(0x26U) == 0x4CU);
    assert(rc522_spi_addr_read(0x26U) == 0xCCU);
    assert(rc522_spi_addr_read(0x37U) == 0xEEU);
    assert(rc522_spi_addr_write(0x01U) == 0x02U);

    /* 2. RFCfgReg (0x26) Read-Modify-Write */
    assert(rc522_calc_rf_cfg(0x04U, 6U) == 0x64U);
    assert(rc522_calc_rf_cfg(0x64U, 4U) == 0x44U);
    assert(rc522_calc_rf_cfg(0x8FU, 9U) == 0xFFU); /* Clamped to 7 */

    /* 3. MIFARE Classic 1K Block Protection Guard */
    int protected_cnt = 0;
    int writable_cnt = 0;
    for (uint8_t blk = 0U; blk < RC522_MIFARE_1K_BLOCKS; blk++) {
        if (rc522_is_block_protected(blk)) {
            protected_cnt++;
        } else {
            writable_cnt++;
        }
    }
    assert(protected_cnt == 17);
    assert(writable_cnt == 47);
    assert(rc522_is_block_protected(0U) == true);
    assert(rc522_is_block_protected(3U) == true);
    assert(rc522_is_block_protected(7U) == true);
    assert(rc522_is_block_protected(4U) == false);

    /* 4. ISO14443A CL1 UID BCC Verification */
    const uint8_t uid[4] = { 0xA1U, 0xB2U, 0xC3U, 0xD4U };
    uint8_t valid_bcc = (uint8_t)(0xA1U ^ 0xB2U ^ 0xC3U ^ 0xD4U);
    assert(rc522_verify_uid_bcc(uid, valid_bcc) == true);
    assert(rc522_verify_uid_bcc(uid, (uint8_t)(valid_bcc ^ 0x01U)) == false);

    printf("[PASS] All rc522_core tests passed (protected=%d/64, writable=%d/64)\n",
           protected_cnt, writable_cnt);
    return 0;
}
