#include "arch.h"

#define MBOX_READ(base)    ((base) + 0x00UL)
#define MBOX_STATUS(base)  ((base) + 0x18UL)
#define MBOX_WRITE(base)   ((base) + 0x20UL)

#define MBOX_FULL    0x80000000U
#define MBOX_EMPTY   0x40000000U
#define MBOX_RESP_OK 0x80000000U

volatile uint32_t mbox_buf[64] __attribute__((aligned(16)));

int mbox_call(uint8_t ch) {
    uintptr_t mbox_base = (uintptr_t)fdt_get_mbox_base();
    if (mbox_base == 0UL) {
        return 0;
    }

    uint32_t buf_bytes = mbox_buf[0];
    if (buf_bytes == 0 || buf_bytes > sizeof(mbox_buf)) {
        buf_bytes = sizeof(mbox_buf);
    }

    uint32_t addr_val = (uint32_t)((uintptr_t)mbox_buf & ~0xFULL) | (uint32_t)(ch & 0xFU);

    /* Flush ARM D-cache before VideoCore reads the mailbox buffer */
    dcache_clean_inv(mbox_buf, buf_bytes);

    /* Wait until mailbox is not full */
    for (uint32_t timeout = 0; timeout < 2000000U; timeout++) {
        if ((mmio_read32(MBOX_STATUS(mbox_base)) & MBOX_FULL) == 0U) {
            break;
        }
        nop();
    }
    if (mmio_read32(MBOX_STATUS(mbox_base)) & MBOX_FULL) {
        return 0;
    }

    mmio_write32(MBOX_WRITE(mbox_base), addr_val);

    /* Wait for matching channel response */
    for (uint32_t timeout = 0; timeout < 5000000U; timeout++) {
        while (mmio_read32(MBOX_STATUS(mbox_base)) & MBOX_EMPTY) {
            if (++timeout >= 5000000U) {
                return 0;
            }
            nop();
        }
        uint32_t resp = mmio_read32(MBOX_READ(mbox_base));
        if (resp == addr_val) {
            /* Invalidate ARM D-cache before reading VideoCore response */
            dcache_clean_inv(mbox_buf, buf_bytes);
            return (mbox_buf[1] == MBOX_RESP_OK);
        }
    }

    return 0;
}
