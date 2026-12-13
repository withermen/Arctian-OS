#include "arch.h"

/* =========================================================================
 * BCM2711 SDIO Host Controller (0xFE300000) & BCM43455 2.4/5 GHz Wi-Fi Driver
 * Raspberry Pi 4 Model B (CYW43455 / BCM43455 SDIO)
 * ========================================================================= */

/* SDHCI Standard Registers (BCM2711 Arasan SDIO @ 0xFE300000) */
#define SDHCI_DMA_ADDRESS           0x00UL
#define SDHCI_BLOCK_SIZE            0x04UL
#define SDHCI_BLOCK_COUNT           0x06UL
#define SDHCI_ARGUMENT              0x08UL
#define SDHCI_TRANSFER_MODE         0x0CUL
#define SDHCI_COMMAND               0x0EUL
#define SDHCI_RESPONSE0             0x10UL
#define SDHCI_RESPONSE1             0x14UL
#define SDHCI_RESPONSE2             0x18UL
#define SDHCI_RESPONSE3             0x1CUL
#define SDHCI_BUFFER_DATA_PORT      0x20UL
#define SDHCI_PRESENT_STATE         0x24UL
#define SDHCI_HOST_CONTROL1         0x28UL
#define SDHCI_POWER_CONTROL         0x29UL
#define SDHCI_BLOCK_GAP_CONTROL     0x2AUL
#define SDHCI_WAKE_UP_CONTROL       0x2BUL
#define SDHCI_CLOCK_CONTROL         0x2CUL
#define SDHCI_TIMEOUT_CONTROL       0x2EUL
#define SDHCI_SOFTWARE_RESET        0x2FUL
#define SDHCI_INT_STATUS            0x30UL
#define SDHCI_INT_ENABLE            0x34UL
#define SDHCI_SIGNAL_ENABLE         0x38UL
#define SDHCI_CAPABILITIES          0x40UL
#define SDHCI_CAPABILITIES_1        0x44UL
#define SDHCI_SLOT_INT_VER          0xFCUL

/* SDHCI Present State Bits */
#define SDHCI_CMD_INHIBIT           (1U << 0)
#define SDHCI_DATA_INHIBIT          (1U << 1)
#define SDHCI_WRITE_READY           (1U << 10)
#define SDHCI_READ_READY            (1U << 11)

/* SDHCI Control / Clock / Reset Bits */
#define SDHCI_CTRL_4BITBUS          (1U << 1)
#define SDHCI_CTRL_HISPD            (1U << 2)
#define SDHCI_POWER_ON              0x01U
#define SDHCI_POWER_330             0x0EU
#define SDHCI_CLOCK_INT_EN          (1U << 0)
#define SDHCI_CLOCK_INT_STABLE      (1U << 1)
#define SDHCI_CLOCK_CARD_EN         (1U << 2)
#define SDHCI_RESET_ALL             0x01U
#define SDHCI_RESET_CMD             0x02U
#define SDHCI_RESET_DATA            0x04U

/* SDHCI Interrupt Status Bits */
#define SDHCI_INT_RESPONSE          (1U << 0)
#define SDHCI_INT_DATA_END          (1U << 1)
#define SDHCI_INT_SPACE_AVAIL       (1U << 4)
#define SDHCI_INT_DATA_AVAIL        (1U << 5)
#define SDHCI_INT_CARD_INT          (1U << 8)
#define SDHCI_INT_ERROR             (1U << 15)
#define SDHCI_INT_TIMEOUT           (1U << 16)
#define SDHCI_INT_ALL_MASK          0xFFFF7FFFU

/* SDHCI Command Flags */
#define SDHCI_CMD_RESP_NONE         0x00U
#define SDHCI_CMD_RESP_LONG         0x01U
#define SDHCI_CMD_RESP_SHORT        0x02U
#define SDHCI_CMD_RESP_SHORT_BUSY   0x03U
#define SDHCI_CMD_CRC               (1U << 3)
#define SDHCI_CMD_INDEX             (1U << 4)
#define SDHCI_CMD_DATA              (1U << 5)

/* SDHCI Transfer Mode Bits */
#define SDHCI_TRNS_BLK_CNT_EN       (1U << 1)
#define SDHCI_TRNS_READ             (1U << 4)
#define SDHCI_TRNS_MULTI            (1U << 5)

/* SDIO Commands */
#define SDIO_CMD0_GO_IDLE           0U
#define SDIO_CMD3_SEND_REL_ADDR     3U
#define SDIO_CMD5_IO_SEND_OP_COND   5U
#define SDIO_CMD7_SELECT_CARD       7U
#define SDIO_CMD52_IO_RW_DIRECT     52U
#define SDIO_CMD53_IO_RW_EXTENDED   53U

/* SDIO CCCR (Function 0) Registers */
#define CCCR_SDIO_REV               0x00U
#define CCCR_IO_EN                  0x02U
#define CCCR_IO_RDY                 0x03U
#define CCCR_INT_EN                 0x04U
#define CCCR_BUS_IF_CTRL            0x07U
#define CCCR_CARD_CAPS              0x08U
#define CCCR_HIGH_SPEED             0x13U
#define FBR_BLK_SIZE_LO(fn)         ((uint32_t)(fn) * 0x100U + 0x10U)
#define FBR_BLK_SIZE_HI(fn)         ((uint32_t)(fn) * 0x100U + 0x11U)

/* BCM43455 Backplane Window & Clock CSR (Function 1) */
#define SBSDIO_FUNC1_SBADDRLOW      0x1000AU
#define SBSDIO_FUNC1_SBADDRMID      0x1000BU
#define SBSDIO_FUNC1_SBADDRHIGH     0x1000CU
#define SBSDIO_FUNC1_FRAMECTRL      0x1000DU
#define SBSDIO_FUNC1_CHIPCLKCSR     0x1000EU
#define SBSDIO_SB_ACCESS_2_4B_FLAG  0x08000U
#define SBSDIO_SBWINDOW_MASK        0xFFFF8000U

#define SBSDIO_FORCE_ALP            0x01U
#define SBSDIO_FORCE_HT             0x02U
#define SBSDIO_ALP_AVAIL            0x40U
#define SBSDIO_HT_AVAIL             0x80U

/* BCM43455 Cores & Backplane Addresses */
#define BCM43455_CHIP_ID            0x4345U
#define BCM43455_CC_BASE            0x18000000U
#define BCM43455_D11_BASE           0x18001000U
#define BCM43455_ARMCR4_BASE        0x18002000U
#define BCM43455_SDIOD_BASE         0x18004000U
#define BCM43455_ARMCR4_WRAP        0x18102000U
#define BCM43455_SDIOD_WRAP         0x18104000U
#define BCM43455_RAM_BASE           0x00198000U
#define BCM43455_RAM_SIZE           0x000C8000U /* 800 KB CR4 TCM/RAM */

/* AI Wrapper Registers */
#define AI_IOCTRL_OFFSET            0x0408U
#define AI_RESETCTRL_OFFSET         0x0800U
#define AI_RESETSTATUS_OFFSET       0x0804U
#define SICF_CPUHALT                0x0020U
#define SICF_FGC                    0x0002U
#define SICF_CLOCK_EN               0x0001U
#define AIRC_RESET                  0x0001U

/* SDIO Device Core Registers */
#define SDIOD_CORE_INTSTATUS        0x0020U
#define SDIOD_CORE_HOSTINTMASK      0x0024U
#define SDIOD_CORE_TOHOSTMAILBOX    0x0040U
#define SDIOD_CORE_TOSBMAILBOX      0x0048U
#define SDIOD_FUNC2_BLKSIZE         512U
#define SDIOD_FUNC1_BLKSIZE         64U

/* SDPCM / BCDC Framing Constants */
#define SDPCM_CHAN_CTRL             0U
#define SDPCM_CHAN_EVENT            1U
#define SDPCM_CHAN_DATA             2U
#define BCDC_FLAG_VER               (2U << 4)
#define BCDC_CMD_GET                0U
#define BCDC_CMD_SET                2U

#define WLC_UP                      2U
#define WLC_SET_INFRA               20U
#define WLC_SET_AUTH                22U
#define WLC_SET_SSID                26U
#define WLC_DISASSOC                52U
#define WLC_SET_WSEC                134U
#define WLC_SET_WPA_AUTH            165U
#define WLC_GET_VAR                 262U
#define WLC_SET_VAR                 263U

#define BRCM_MAX_SCAN_RESULTS       32

typedef struct {
    int                     probed;
    int                     sdio_ready;
    int                     fw_loaded;
    uint16_t                rca;
    uint16_t                chip_id;
    uint16_t                chip_rev;
    uint32_t                bp_window;
    uint32_t                cc_base;
    uint32_t                arm_base;
    uint32_t                arm_wrap;
    uint32_t                sdiod_base;
    uint32_t                d11_base;

    /* Registered firmware blobs (from FAT32 ::/brcm/) */
    const uint8_t          *fw_bin;
    uint32_t                fw_len;
    const uint8_t          *nvram_txt;
    uint32_t                nvram_len;
    const uint8_t          *clm_blob;
    uint32_t                clm_len;

    /* Wi-Fi state (2.4 GHz & 5 GHz) */
    int                     wifi_state;
    uint8_t                 mac[6];
    uint8_t                 bssid[6];
    char                    ssid[33];
    uint8_t                 band;
    uint8_t                 channel;
    uint16_t                freq_mhz;
    int16_t                 rssi;

    uint8_t                 tx_seq;
    uint16_t                ioctl_id;
    int                     scan_count;
    brcm_wifi_scan_result_t scans[BRCM_MAX_SCAN_RESULTS];
} brcm_sdio_state_t;

static brcm_sdio_state_t s_brcm;
static uint8_t s_brcm_pkt_buf[2048] __attribute__((aligned(64)));

/* =========================================================================
 * Low-level SDHCI MMIO & Clock / Reset Helpers
 * ========================================================================= */

static inline uint32_t s_r32(uintptr_t off) {
    return mmio_read32(BCM2711_SDIO_BASE + off);
}

static inline void s_w32(uintptr_t off, uint32_t val) {
    mmio_write32(BCM2711_SDIO_BASE + off, val);
}

static inline uint16_t s_r16(uintptr_t off) {
    uintptr_t aligned = off & ~3UL;
    uint32_t v = s_r32(aligned);
    return (uint16_t)((v >> ((off & 2UL) * 8U)) & 0xFFFFU);
}

static inline void s_w16(uintptr_t off, uint16_t val) {
    uintptr_t aligned = off & ~3UL;
    uint32_t shift = (uint32_t)((off & 2UL) * 8U);
    uint32_t v = s_r32(aligned);
    v = (v & ~(0xFFFFU << shift)) | ((uint32_t)val << shift);
    s_w32(aligned, v);
}

static inline uint8_t s_r8(uintptr_t off) {
    uintptr_t aligned = off & ~3UL;
    uint32_t v = s_r32(aligned);
    return (uint8_t)((v >> ((off & 3UL) * 8U)) & 0xFFU);
}

static inline void s_w8(uintptr_t off, uint8_t val) {
    uintptr_t aligned = off & ~3UL;
    uint32_t shift = (uint32_t)((off & 3UL) * 8U);
    uint32_t v = s_r32(aligned);
    v = (v & ~(0xFFU << shift)) | ((uint32_t)val << shift);
    s_w32(aligned, v);
}

static int sdio_reset(uint8_t mask) {
    s_w8(SDHCI_SOFTWARE_RESET, mask);
    for (uint32_t t = 0; t < 10000U; t++) {
        if ((s_r8(SDHCI_SOFTWARE_RESET) & mask) == 0U) {
            return 0;
        }
        udelay(10);
    }
    return -1;
}

static int sdio_set_clock(uint32_t target_hz) {
    s_w16(SDHCI_CLOCK_CONTROL, 0U);
    udelay(10);

    uint32_t caps = s_r32(SDHCI_CAPABILITIES);
    uint32_t base_mhz = (caps >> 8) & 0xFFU;
    if (base_mhz == 0U) {
        base_mhz = 100U; /* BCM2711 EMMC/SDIO default base clock 100 MHz */
    }
    uint32_t base_hz = base_mhz * 1000000U;
    uint32_t div = 1U;
    if (target_hz < base_hz) {
        div = base_hz / (2U * target_hz);
        if (div == 0U) div = 1U;
        if (div > 0x3FFU) div = 0x3FFU;
    }

    uint16_t clk = (uint16_t)(((div & 0xFFU) << 8) | (((div >> 8) & 0x3U) << 6) | SDHCI_CLOCK_INT_EN);
    s_w16(SDHCI_CLOCK_CONTROL, clk);

    int stable = 0;
    for (uint32_t t = 0; t < 10000U; t++) {
        if (s_r16(SDHCI_CLOCK_CONTROL) & SDHCI_CLOCK_INT_STABLE) {
            stable = 1;
            break;
        }
        udelay(10);
    }
    if (!stable) {
        return -1;
    }

    s_w16(SDHCI_CLOCK_CONTROL, clk | SDHCI_CLOCK_CARD_EN);
    udelay(50);
    return 0;
}

static int sdio_wait_inhibit(uint32_t mask) {
    for (uint32_t t = 0; t < 50000U; t++) {
        if ((s_r32(SDHCI_PRESENT_STATE) & mask) == 0U) {
            return 0;
        }
        udelay(2);
    }
    return -1;
}

/* =========================================================================
 * SDHCI / SDIO Command Transport (CMD0, CMD5, CMD3, CMD7, CMD52, CMD53)
 * ========================================================================= */

static int sdio_send_cmd(uint8_t cmd, uint32_t arg, uint32_t flags, uint32_t resp[4]) {
    uint32_t inhibit = SDHCI_CMD_INHIBIT;
    if (flags & SDHCI_CMD_DATA) {
        inhibit |= SDHCI_DATA_INHIBIT;
    }
    if (sdio_wait_inhibit(inhibit) != 0) {
        return -1;
    }

    s_w32(SDHCI_INT_STATUS, 0xFFFFFFFFU);
    s_w32(SDHCI_ARGUMENT, arg);

    uint16_t cmd_reg = (uint16_t)(((uint32_t)cmd << 8) | (flags & 0xFFU));
    s_w16(SDHCI_COMMAND, cmd_reg);

    for (uint32_t t = 0; t < 50000U; t++) {
        uint32_t st = s_r32(SDHCI_INT_STATUS);
        if (st & SDHCI_INT_ERROR) {
            s_w32(SDHCI_INT_STATUS, st);
            (void)sdio_reset(SDHCI_RESET_CMD);
            return -1;
        }
        if (st & SDHCI_INT_RESPONSE) {
            s_w32(SDHCI_INT_STATUS, SDHCI_INT_RESPONSE);
            if (resp) {
                resp[0] = s_r32(SDHCI_RESPONSE0);
                resp[1] = s_r32(SDHCI_RESPONSE1);
                resp[2] = s_r32(SDHCI_RESPONSE2);
                resp[3] = s_r32(SDHCI_RESPONSE3);
            }
            return 0;
        }
        udelay(2);
    }

    (void)sdio_reset(SDHCI_RESET_CMD);
    return -1;
}

static int sdio_cmd0(void) {
    return sdio_send_cmd(SDIO_CMD0_GO_IDLE, 0U, SDHCI_CMD_RESP_NONE, NULL);
}

static int sdio_cmd5(uint32_t ocr, uint32_t *ocr_out) {
    uint32_t resp[4] = {0};
    int rc = sdio_send_cmd(SDIO_CMD5_IO_SEND_OP_COND, ocr, SDHCI_CMD_RESP_SHORT, resp);
    if (rc == 0 && ocr_out) {
        *ocr_out = resp[0];
    }
    return rc;
}

static int sdio_cmd3(uint16_t *rca_out) {
    uint32_t resp[4] = {0};
    int rc = sdio_send_cmd(SDIO_CMD3_SEND_REL_ADDR, 0U,
                           SDHCI_CMD_RESP_SHORT | SDHCI_CMD_CRC | SDHCI_CMD_INDEX, resp);
    if (rc == 0 && rca_out) {
        *rca_out = (uint16_t)((resp[0] >> 16) & 0xFFFFU);
    }
    return rc;
}

static int sdio_cmd7(uint16_t rca) {
    uint32_t resp[4] = {0};
    return sdio_send_cmd(SDIO_CMD7_SELECT_CARD, ((uint32_t)rca << 16),
                         SDHCI_CMD_RESP_SHORT_BUSY | SDHCI_CMD_CRC | SDHCI_CMD_INDEX, resp);
}

static int sdio_cmd52(int write, uint8_t fn, uint32_t addr, uint8_t data_in, uint8_t *data_out) {
    uint32_t arg = ((write ? 1U : 0U) << 31) |
                   (((uint32_t)fn & 0x7U) << 28) |
                   ((addr & 0x1FFFFU) << 9) |
                   (write ? (uint32_t)data_in : 0U);
    uint32_t resp[4] = {0};
    int rc = sdio_send_cmd(SDIO_CMD52_IO_RW_DIRECT, arg,
                           SDHCI_CMD_RESP_SHORT | SDHCI_CMD_CRC | SDHCI_CMD_INDEX, resp);
    if (rc != 0) {
        return -1;
    }
    if (data_out) {
        *data_out = (uint8_t)(resp[0] & 0xFFU);
    }
    return 0;
}

static int sdio_cmd53(int write, uint8_t fn, uint32_t addr, int incr_addr, void *buf, uint32_t len) {
    if (!buf || len == 0U) {
        return -1;
    }

    uint32_t fn_blk = (fn == 2U) ? SDIOD_FUNC2_BLKSIZE : SDIOD_FUNC1_BLKSIZE;
    uint32_t blk_mode = (len > 512U || (len >= fn_blk && (len % fn_blk) == 0U)) ? 1U : 0U;
    uint32_t blk_size = blk_mode ? fn_blk : len;
    uint32_t blk_cnt  = blk_mode ? ((len + fn_blk - 1U) / fn_blk) : 1U;
    uint32_t count_field = blk_mode ? blk_cnt : (len & 0x1FFU);

    if (sdio_wait_inhibit(SDHCI_CMD_INHIBIT | SDHCI_DATA_INHIBIT) != 0) {
        return -1;
    }

    s_w16(SDHCI_BLOCK_SIZE, (uint16_t)(blk_size & 0x0FFFU));
    s_w16(SDHCI_BLOCK_COUNT, (uint16_t)blk_cnt);

    uint16_t tmode = 0U;
    if (blk_mode) {
        tmode |= SDHCI_TRNS_BLK_CNT_EN;
        if (blk_cnt > 1U) {
            tmode |= SDHCI_TRNS_MULTI;
        }
    }
    if (!write) {
        tmode |= SDHCI_TRNS_READ;
    }
    s_w16(SDHCI_TRANSFER_MODE, tmode);

    uint32_t arg = ((write ? 1U : 0U) << 31) |
                   (((uint32_t)fn & 0x7U) << 28) |
                   (blk_mode << 27) |
                   ((incr_addr ? 1U : 0U) << 26) |
                   ((addr & 0x1FFFFU) << 9) |
                   (count_field & 0x1FFU);

    uint32_t resp[4] = {0};
    if (sdio_send_cmd(SDIO_CMD53_IO_RW_EXTENDED, arg,
                      SDHCI_CMD_RESP_SHORT | SDHCI_CMD_CRC | SDHCI_CMD_INDEX | SDHCI_CMD_DATA,
                      resp) != 0) {
        (void)sdio_reset(SDHCI_RESET_DATA);
        return -1;
    }

    uint8_t *p = (uint8_t *)buf;
    uint32_t remaining = len;

    for (uint32_t blk = 0; blk < blk_cnt; blk++) {
        uint32_t rdy_mask = write ? SDHCI_INT_SPACE_AVAIL : SDHCI_INT_DATA_AVAIL;
        int ready = 0;
        for (uint32_t t = 0; t < 50000U; t++) {
            uint32_t st = s_r32(SDHCI_INT_STATUS);
            if (st & SDHCI_INT_ERROR) {
                s_w32(SDHCI_INT_STATUS, st);
                (void)sdio_reset(SDHCI_RESET_DATA);
                return -1;
            }
            if (st & rdy_mask) {
                s_w32(SDHCI_INT_STATUS, rdy_mask);
                ready = 1;
                break;
            }
            udelay(2);
        }
        if (!ready) {
            (void)sdio_reset(SDHCI_RESET_DATA);
            return -1;
        }

        uint32_t words = (blk_size + 3U) / 4U;
        for (uint32_t w = 0; w < words; w++) {
            if (write) {
                uint32_t word = 0U;
                for (uint32_t b = 0; b < 4U && remaining > 0U; b++) {
                    word |= ((uint32_t)(*p++) << (b * 8U));
                    remaining--;
                }
                s_w32(SDHCI_BUFFER_DATA_PORT, word);
            } else {
                uint32_t word = s_r32(SDHCI_BUFFER_DATA_PORT);
                for (uint32_t b = 0; b < 4U && remaining > 0U; b++) {
                    *p++ = (uint8_t)((word >> (b * 8U)) & 0xFFU);
                    remaining--;
                }
            }
        }
    }

    for (uint32_t t = 0; t < 50000U; t++) {
        uint32_t st = s_r32(SDHCI_INT_STATUS);
        if (st & SDHCI_INT_ERROR) {
            s_w32(SDHCI_INT_STATUS, st);
            (void)sdio_reset(SDHCI_RESET_DATA);
            return -1;
        }
        if (st & SDHCI_INT_DATA_END) {
            s_w32(SDHCI_INT_STATUS, SDHCI_INT_DATA_END);
            return 0;
        }
        udelay(2);
    }

    (void)sdio_reset(SDHCI_RESET_DATA);
    return -1;
}

/* =========================================================================
 * BCM43455 Backplane Window & Silicon Interconnect (SI) Enumeration
 * ========================================================================= */

static int brcm_set_bp_window(uint32_t addr) {
    uint32_t win = addr & SBSDIO_SBWINDOW_MASK;
    if (win == s_brcm.bp_window) {
        return 0;
    }
    if (sdio_cmd52(1, 1U, SBSDIO_FUNC1_SBADDRLOW, (uint8_t)((win >> 8) & 0x80U), NULL) != 0) {
        return -1;
    }
    if (sdio_cmd52(1, 1U, SBSDIO_FUNC1_SBADDRMID, (uint8_t)((win >> 16) & 0xFFU), NULL) != 0) {
        return -1;
    }
    if (sdio_cmd52(1, 1U, SBSDIO_FUNC1_SBADDRHIGH, (uint8_t)((win >> 24) & 0xFFU), NULL) != 0) {
        return -1;
    }
    s_brcm.bp_window = win;
    return 0;
}

static int brcm_bp_read32(uint32_t addr, uint32_t *val_out) {
    if (brcm_set_bp_window(addr) != 0) {
        return -1;
    }
    uint32_t off = (addr & 0x7FFFU) | SBSDIO_SB_ACCESS_2_4B_FLAG;
    uint32_t val = 0U;
    if (sdio_cmd53(0, 1U, off, 1, &val, 4U) != 0) {
        return -1;
    }
    if (val_out) {
        *val_out = val;
    }
    return 0;
}

static int brcm_bp_write32(uint32_t addr, uint32_t val) {
    if (brcm_set_bp_window(addr) != 0) {
        return -1;
    }
    uint32_t off = (addr & 0x7FFFU) | SBSDIO_SB_ACCESS_2_4B_FLAG;
    return sdio_cmd53(1, 1U, off, 1, &val, 4U);
}

static int brcm_bp_write_mem(uint32_t dst_addr, const uint8_t *src, uint32_t len) {
    uint32_t off_done = 0U;
    while (off_done < len) {
        uint32_t cur = dst_addr + off_done;
        if (brcm_set_bp_window(cur) != 0) {
            return -1;
        }
        uint32_t win_off = cur & 0x7FFFU;
        uint32_t max_in_win = 0x8000U - win_off;
        uint32_t chunk = len - off_done;
        if (chunk > max_in_win) chunk = max_in_win;
        if (chunk > 2048U) chunk = 2048U;

        kmemcpy(s_brcm_pkt_buf, src + off_done, chunk);
        if (sdio_cmd53(1, 1U, win_off | SBSDIO_SB_ACCESS_2_4B_FLAG, 1, s_brcm_pkt_buf, chunk) != 0) {
            return -1;
        }
        off_done += chunk;
    }
    return 0;
}

static int brcm_si_enum(void) {
    uint32_t cc_id = 0U;
    if (brcm_bp_read32(BCM43455_CC_BASE, &cc_id) != 0) {
        return -1;
    }
    s_brcm.chip_id  = (uint16_t)(cc_id & 0xFFFFU);
    s_brcm.chip_rev = (uint16_t)((cc_id >> 16) & 0x0FU);
    s_brcm.cc_base    = BCM43455_CC_BASE;
    s_brcm.d11_base   = BCM43455_D11_BASE;
    s_brcm.arm_base   = BCM43455_ARMCR4_BASE;
    s_brcm.arm_wrap   = BCM43455_ARMCR4_WRAP;
    s_brcm.sdiod_base = BCM43455_SDIOD_BASE;
    return 0;
}

/* =========================================================================
 * 2.4 GHz & 5 GHz Channel / Frequency Helpers & SDPCM Framing
 * ========================================================================= */

static uint16_t brcm_channel_to_mhz(uint8_t ch) {
    if (ch >= 1U && ch <= 13U) {
        return (uint16_t)(2407U + (uint16_t)ch * 5U);
    }
    if (ch == 14U) {
        return 2484U;
    }
    if (ch >= 36U && ch <= 165U) {
        return (uint16_t)(5000U + (uint16_t)ch * 5U);
    }
    return 0U;
}

static int brcm_sdpcm_send_ctrl(uint32_t cmd, int set, const void *data, uint32_t len) {
    if (!s_brcm.fw_loaded || len > 1500U) {
        return -1;
    }
    uint32_t total = 12U + 16U + len;
    uint32_t aligned = (total + 3U) & ~3U;
    kmemset(s_brcm_pkt_buf, 0, aligned);

    /* SDPCM 12-byte header */
    s_brcm_pkt_buf[0] = (uint8_t)(total & 0xFFU);
    s_brcm_pkt_buf[1] = (uint8_t)((total >> 8) & 0xFFU);
    s_brcm_pkt_buf[2] = (uint8_t)(~s_brcm_pkt_buf[0]);
    s_brcm_pkt_buf[3] = (uint8_t)(~s_brcm_pkt_buf[1]);
    s_brcm_pkt_buf[4] = s_brcm.tx_seq++;
    s_brcm_pkt_buf[5] = SDPCM_CHAN_CTRL;
    s_brcm_pkt_buf[7] = 12U; /* data_offset */

    /* BCDC 16-byte header at offset 12 */
    uint8_t *bcdc = &s_brcm_pkt_buf[12];
    uint16_t req_id = ++s_brcm.ioctl_id;
    uint32_t flags = BCDC_FLAG_VER | (set ? BCDC_CMD_SET : BCDC_CMD_GET) | ((uint32_t)req_id << 16);
    bcdc[0]  = (uint8_t)(cmd & 0xFFU);
    bcdc[1]  = (uint8_t)((cmd >> 8) & 0xFFU);
    bcdc[2]  = (uint8_t)((cmd >> 16) & 0xFFU);
    bcdc[3]  = (uint8_t)((cmd >> 24) & 0xFFU);
    bcdc[4]  = (uint8_t)(len & 0xFFU);
    bcdc[5]  = (uint8_t)((len >> 8) & 0xFFU);
    bcdc[6]  = (uint8_t)((len >> 16) & 0xFFU);
    bcdc[7]  = (uint8_t)((len >> 24) & 0xFFU);
    bcdc[8]  = (uint8_t)(flags & 0xFFU);
    bcdc[9]  = (uint8_t)((flags >> 8) & 0xFFU);
    bcdc[10] = (uint8_t)((flags >> 16) & 0xFFU);
    bcdc[11] = (uint8_t)((flags >> 24) & 0xFFU);

    if (data && len > 0U) {
        kmemcpy(&s_brcm_pkt_buf[28], data, len);
    }
    return sdio_cmd53(1, 2U, 0U, 1, s_brcm_pkt_buf, aligned);
}

static int brcm_set_iovar(const char *name, const void *val, uint32_t val_len) {
    uint8_t tmp[512];
    size_t nlen = kstrlen(name) + 1U;
    if (nlen + val_len > sizeof(tmp)) {
        return -1;
    }
    kmemcpy(tmp, name, nlen);
    if (val && val_len > 0U) {
        kmemcpy(tmp + nlen, val, val_len);
    }
    return brcm_sdpcm_send_ctrl(WLC_SET_VAR, 1, tmp, (uint32_t)(nlen + val_len));
}

/* Pack NVRAM .txt (key=value lines, skipping # comments) into BCM43455 binary format */
static uint32_t brcm_pack_nvram(const uint8_t *txt, uint32_t txt_len, uint8_t *out, uint32_t cap) {
    uint32_t pos = 0U;
    uint32_t i = 0U;
    while (i < txt_len) {
        while (i < txt_len && (txt[i] == ' ' || txt[i] == '\t' || txt[i] == '\r' || txt[i] == '\n')) {
            i++;
        }
        if (i >= txt_len) break;
        if (txt[i] == '#') {
            while (i < txt_len && txt[i] != '\n') i++;
            continue;
        }
        uint32_t start = i;
        while (i < txt_len && txt[i] != '\n' && txt[i] != '\r') i++;
        uint32_t line_len = i - start;
        if (line_len > 0U && pos + line_len + 8U < cap) {
            kmemcpy(out + pos, txt + start, line_len);
            pos += line_len;
            out[pos++] = '\0';
        }
    }
    if (pos == 0U || pos + 8U >= cap) {
        return 0U;
    }
    out[pos++] = '\0';
    while ((pos & 3U) != 0U) {
        out[pos++] = '\0';
    }
    uint32_t words = pos / 4U;
    uint32_t token = ((~words & 0xFFFFU) << 16) | (words & 0xFFFFU);
    out[pos++] = (uint8_t)(token & 0xFFU);
    out[pos++] = (uint8_t)((token >> 8) & 0xFFU);
    out[pos++] = (uint8_t)((token >> 16) & 0xFFU);
    out[pos++] = (uint8_t)((token >> 24) & 0xFFU);
    return pos;
}

static int brcm_download_clm(void) {
    if (!s_brcm.clm_blob || s_brcm.clm_len == 0U) {
        return 0;
    }
    /* WL_DLOAD_DATA chunk structure: flag(2) + dload_type(2) + len(4) + crc(4) + data */
    uint32_t off = 0U;
    while (off < s_brcm.clm_len) {
        uint32_t chunk = s_brcm.clm_len - off;
        if (chunk > 1024U) chunk = 1024U;
        uint16_t flag = 0x000CU; /* DLOAD_HANDLER_VER (1 << 12) | DL_BEGIN / DL_END */
        if (off == 0U) flag |= 0x0002U;
        if (off + chunk >= s_brcm.clm_len) flag |= 0x0004U;

        uint8_t hdr_data[12U + 1024U];
        kmemset(hdr_data, 0, 12U);
        hdr_data[0] = (uint8_t)(flag & 0xFFU);
        hdr_data[1] = (uint8_t)((flag >> 8) & 0xFFU);
        hdr_data[2] = 2U; /* DL_TYPE_CLM */
        hdr_data[4] = (uint8_t)(chunk & 0xFFU);
        hdr_data[5] = (uint8_t)((chunk >> 8) & 0xFFU);
        kmemcpy(hdr_data + 12U, s_brcm.clm_blob + off, chunk);
        if (brcm_set_iovar("clmload", hdr_data, 12U + chunk) != 0) {
            return -1;
        }
        off += chunk;
    }
    return 0;
}

static int brcm_upload_firmware(void) {
    if (!s_brcm.sdio_ready || !s_brcm.fw_bin || s_brcm.fw_len < 64U) {
        return -1;
    }

    /* Request ALP clock before accessing ARM CR4 & RAM */
    (void)sdio_cmd52(1, 1U, SBSDIO_FUNC1_CHIPCLKCSR, SBSDIO_FORCE_ALP, NULL);
    for (uint32_t t = 0; t < 200U; t++) {
        uint8_t csr = 0U;
        if (sdio_cmd52(0, 1U, SBSDIO_FUNC1_CHIPCLKCSR, 0U, &csr) == 0 &&
            (csr & SBSDIO_ALP_AVAIL)) {
            break;
        }
        msleep(1);
    }

    /* Put ARM CR4 into reset + halt */
    (void)brcm_bp_write32(s_brcm.arm_wrap + AI_RESETCTRL_OFFSET, AIRC_RESET);
    (void)brcm_bp_write32(s_brcm.arm_wrap + AI_IOCTRL_OFFSET, SICF_CPUHALT | SICF_FGC | SICF_CLOCK_EN);
    (void)brcm_bp_write32(s_brcm.arm_wrap + AI_RESETCTRL_OFFSET, 0U);

    /* Upload cyfmac43455-sdio.bin to RAM base */
    if (brcm_bp_write_mem(BCM43455_RAM_BASE, s_brcm.fw_bin, s_brcm.fw_len) != 0) {
        return -1;
    }

    /* Pack and upload NVRAM (.txt) to top of RAM */
    if (s_brcm.nvram_txt && s_brcm.nvram_len > 0U) {
        uint8_t *nv_bin = (uint8_t *)kmalloc(4096U);
        if (nv_bin) {
            uint32_t nv_sz = brcm_pack_nvram(s_brcm.nvram_txt, s_brcm.nvram_len, nv_bin, 4096U);
            if (nv_sz > 0U && nv_sz < BCM43455_RAM_SIZE) {
                uint32_t nv_addr = BCM43455_RAM_BASE + BCM43455_RAM_SIZE - nv_sz;
                (void)brcm_bp_write_mem(nv_addr, nv_bin, nv_sz);
            }
            kfree(nv_bin);
        }
    }

    /* Write reset vector and release ARM CR4 */
    (void)brcm_bp_write_mem(0x00000000U, s_brcm.fw_bin, 4U);
    (void)brcm_bp_write32(s_brcm.arm_wrap + AI_IOCTRL_OFFSET, SICF_CLOCK_EN);

    /* Wait for HT clock available and enable SDIO Function 2 */
    (void)sdio_cmd52(1, 1U, SBSDIO_FUNC1_CHIPCLKCSR, SBSDIO_FORCE_HT, NULL);
    for (uint32_t t = 0; t < 200U; t++) {
        uint8_t csr = 0U;
        if (sdio_cmd52(0, 1U, SBSDIO_FUNC1_CHIPCLKCSR, 0U, &csr) == 0 &&
            (csr & SBSDIO_HT_AVAIL)) {
            break;
        }
        msleep(2);
    }

    (void)sdio_cmd52(1, 0U, CCCR_IO_EN, 0x06U, NULL); /* Enable Fn1 + Fn2 */
    for (uint32_t t = 0; t < 200U; t++) {
        uint8_t rdy = 0U;
        if (sdio_cmd52(0, 0U, CCCR_IO_RDY, 0U, &rdy) == 0 && (rdy & 0x06U) == 0x06U) {
            s_brcm.fw_loaded = 1;
            break;
        }
        msleep(2);
    }

    if (s_brcm.fw_loaded) {
        (void)brcm_bp_write32(s_brcm.sdiod_base + SDIOD_CORE_HOSTINTMASK, 0x000000E0U);
        (void)brcm_download_clm();
        uint32_t one = 1U;
        (void)brcm_sdpcm_send_ctrl(WLC_UP, 1, &one, sizeof(one));
        (void)brcm_sdpcm_send_ctrl(WLC_SET_INFRA, 1, &one, sizeof(one));
    }
    return s_brcm.fw_loaded ? 0 : -1;
}

/* =========================================================================
 * Public BCM43455 Wi-Fi & SDIO API
 * ========================================================================= */

void brcm_wifi_set_fw_blobs(const void *fw_bin, uint32_t fw_len,
                            const void *nvram_txt, uint32_t nvram_len,
                            const void *clm_blob, uint32_t clm_len) {
    s_brcm.fw_bin    = (const uint8_t *)fw_bin;
    s_brcm.fw_len    = fw_len;
    s_brcm.nvram_txt = (const uint8_t *)nvram_txt;
    s_brcm.nvram_len = nvram_len;
    s_brcm.clm_blob  = (const uint8_t *)clm_blob;
    s_brcm.clm_len   = clm_len;

    if (s_brcm.sdio_ready && !s_brcm.fw_loaded && s_brcm.fw_bin && s_brcm.fw_len > 0U) {
        (void)brcm_upload_firmware();
    }
}

int brcm_wifi_init(void) {
    kmemset(&s_brcm, 0, sizeof(s_brcm));
    s_brcm.bp_window = 0xFFFFFFFFU;
    s_brcm.wifi_state = BRCM_WIFI_STATE_OFF;

    uint32_t ver = 0U;
    if (!arch_safe_read32(BCM2711_SDIO_BASE + SDHCI_SLOT_INT_VER, &ver) ||
        ver == 0xFFFFFFFFU) {
        rpi4_printf("[sdio] offline/unmapped (QEMU)\n");
        return 0;
    }

    s_brcm.probed = 1;

    if (sdio_reset(SDHCI_RESET_ALL) != 0) {
        rpi4_printf("[sdio] host reset timeout (offline)\n");
        return 0;
    }

    /* Power on 3.3V and configure 400 kHz identification clock */
    s_w8(SDHCI_POWER_CONTROL, SDHCI_POWER_330 | SDHCI_POWER_ON);
    s_w8(SDHCI_TIMEOUT_CONTROL, 0x0EU);
    s_w32(SDHCI_INT_ENABLE, SDHCI_INT_ALL_MASK);
    s_w32(SDHCI_SIGNAL_ENABLE, 0U); /* Polled mode */

    if (sdio_set_clock(400000U) != 0) {
        rpi4_printf("[sdio] clock stabilize timeout (offline)\n");
        return 0;
    }

    /* SDIO Card Probe: CMD0 + CMD5 (IO_SEND_OP_COND) */
    (void)sdio_cmd0();
    msleep(2);

    uint32_t ocr = 0U;
    int card_ok = 0;
    for (int attempt = 0; attempt < 5; attempt++) {
        if (sdio_cmd5(0U, &ocr) == 0 && ((ocr >> 28) & 0x7U) > 0U) {
            card_ok = 1;
            break;
        }
        msleep(2);
    }

    if (!card_ok) {
        rpi4_printf("[sdio] no BCM43455 SDIO card (QEMU / offline)\n");
        return 0;
    }

    /* Negotiate 3.3V OCR window with bounded retries */
    uint32_t ocr_req = ocr & 0x00FF8000U;
    if (ocr_req == 0U) ocr_req = 0x00300000U;
    for (int t = 0; t < 50; t++) {
        if (sdio_cmd5(ocr_req, &ocr) == 0 && (ocr & (1U << 31))) {
            break;
        }
        msleep(5);
    }

    if (sdio_cmd3(&s_brcm.rca) != 0 || sdio_cmd7(s_brcm.rca) != 0) {
        rpi4_printf("[sdio] CMD3/CMD7 card select failed\n");
        return 0;
    }

    /* Configure 4-bit bus width and Function 1/2 block sizes */
    uint8_t bus_if = 0U;
    if (sdio_cmd52(0, 0U, CCCR_BUS_IF_CTRL, 0U, &bus_if) == 0) {
        bus_if = (uint8_t)((bus_if & ~0x03U) | 0x02U); /* 4-bit SDIO bus */
        if (sdio_cmd52(1, 0U, CCCR_BUS_IF_CTRL, bus_if, NULL) == 0) {
            s_w8(SDHCI_HOST_CONTROL1, s_r8(SDHCI_HOST_CONTROL1) | SDHCI_CTRL_4BITBUS);
        }
    }

    /* Enable Function 1 for backplane access */
    (void)sdio_cmd52(1, 0U, CCCR_IO_EN, 0x02U, NULL);
    int fn1_rdy = 0;
    for (int t = 0; t < 100; t++) {
        uint8_t rdy = 0U;
        if (sdio_cmd52(0, 0U, CCCR_IO_RDY, 0U, &rdy) == 0 && (rdy & 0x02U)) {
            fn1_rdy = 1;
            break;
        }
        msleep(2);
    }
    if (!fn1_rdy) {
        rpi4_printf("[sdio] BCM43455 Function 1 ready timeout\n");
        return 0;
    }

    (void)sdio_cmd52(1, 0U, FBR_BLK_SIZE_LO(1), SDIOD_FUNC1_BLKSIZE & 0xFFU, NULL);
    (void)sdio_cmd52(1, 0U, FBR_BLK_SIZE_HI(1), (SDIOD_FUNC1_BLKSIZE >> 8) & 0xFFU, NULL);
    (void)sdio_cmd52(1, 0U, FBR_BLK_SIZE_LO(2), SDIOD_FUNC2_BLKSIZE & 0xFFU, NULL);
    (void)sdio_cmd52(1, 0U, FBR_BLK_SIZE_HI(2), (SDIOD_FUNC2_BLKSIZE >> 8) & 0xFFU, NULL);

    (void)sdio_set_clock(25000000U);

    if (brcm_si_enum() != 0 || s_brcm.chip_id != BCM43455_CHIP_ID) {
        rpi4_printf("[sdio] unexpected SDIO chip id 0x%04x\n", s_brcm.chip_id);
        return 0;
    }

    s_brcm.sdio_ready = 1;
    rpi4_printf("[sdio] BCM%04x rev%u SDIO ready (RCA=0x%04x, 2.4/5 GHz, awaiting brcm/ fw)\n",
                s_brcm.chip_id, s_brcm.chip_rev, s_brcm.rca);

    if (s_brcm.fw_bin && s_brcm.fw_len > 0U) {
        (void)brcm_upload_firmware();
    }
    return 1;
}

int brcm_wifi_hw_present(void) {
    return s_brcm.sdio_ready;
}

int brcm_wifi_scan(brcm_wifi_scan_result_t *out, int max_results) {
    if (!s_brcm.sdio_ready || !s_brcm.fw_loaded) {
        return 0;
    }
    /* Trigger passive/active 2.4 GHz + 5 GHz escan via BCDC IOVAR */
    uint8_t escan_params[72];
    kmemset(escan_params, 0, sizeof(escan_params));
    escan_params[0] = 1U; /* version */
    escan_params[2] = 1U; /* WL_SCAN_ACTION_START */
    (void)brcm_set_iovar("escan", escan_params, sizeof(escan_params));

    if (!out || max_results <= 0) {
        return s_brcm.scan_count;
    }
    int n = (s_brcm.scan_count < max_results) ? s_brcm.scan_count : max_results;
    for (int i = 0; i < n; i++) {
        out[i] = s_brcm.scans[i];
    }
    return n;
}

int brcm_wifi_connect(const char *ssid, const char *pass) {
    if (!s_brcm.sdio_ready || !s_brcm.fw_loaded || !ssid || !ssid[0]) {
        return -1;
    }
    s_brcm.wifi_state = BRCM_WIFI_STATE_CONNECTING;

    size_t slen = kstrlen(ssid);
    if (slen > 32U) slen = 32U;
    kmemset(s_brcm.ssid, 0, sizeof(s_brcm.ssid));
    kmemcpy(s_brcm.ssid, ssid, slen);

    /* Configure WSEC / WPA2 auth if passphrase supplied */
    if (pass && pass[0]) {
        uint32_t wsec = 6U;      /* TKIP | AES */
        uint32_t wpa_auth = 0x80U; /* WPA2_AUTH_PSK */
        (void)brcm_sdpcm_send_ctrl(WLC_SET_WSEC, 1, &wsec, sizeof(wsec));
        (void)brcm_sdpcm_send_ctrl(WLC_SET_WPA_AUTH, 1, &wpa_auth, sizeof(wpa_auth));

        uint8_t wsec_pmk[68];
        kmemset(wsec_pmk, 0, sizeof(wsec_pmk));
        size_t plen = kstrlen(pass);
        if (plen > 64U) plen = 64U;
        wsec_pmk[0] = (uint8_t)(plen & 0xFFU);
        wsec_pmk[1] = (uint8_t)((plen >> 8) & 0xFFU);
        wsec_pmk[2] = 0x01U; /* WSEC_PASSPHRASE */
        kmemcpy(wsec_pmk + 4U, pass, plen);
        (void)brcm_sdpcm_send_ctrl(WLC_SET_VAR, 1, wsec_pmk, sizeof(wsec_pmk));
    } else {
        uint32_t wsec = 0U;
        uint32_t wpa_auth = 0U;
        (void)brcm_sdpcm_send_ctrl(WLC_SET_WSEC, 1, &wsec, sizeof(wsec));
        (void)brcm_sdpcm_send_ctrl(WLC_SET_WPA_AUTH, 1, &wpa_auth, sizeof(wpa_auth));
    }

    uint8_t ssid_param[36];
    kmemset(ssid_param, 0, sizeof(ssid_param));
    ssid_param[0] = (uint8_t)(slen & 0xFFU);
    kmemcpy(ssid_param + 4U, s_brcm.ssid, slen);
    if (brcm_sdpcm_send_ctrl(WLC_SET_SSID, 1, ssid_param, sizeof(ssid_param)) != 0) {
        s_brcm.wifi_state = BRCM_WIFI_STATE_FAILED;
        return -1;
    }

    s_brcm.freq_mhz = brcm_channel_to_mhz(s_brcm.channel);
    return 0;
}

int brcm_wifi_disconnect(void) {
    if (!s_brcm.sdio_ready) {
        return 0;
    }
    if (s_brcm.fw_loaded) {
        (void)brcm_sdpcm_send_ctrl(WLC_DISASSOC, 1, NULL, 0U);
    }
    s_brcm.wifi_state = BRCM_WIFI_STATE_OFF;
    kmemset(s_brcm.ssid, 0, sizeof(s_brcm.ssid));
    kmemset(s_brcm.bssid, 0, sizeof(s_brcm.bssid));
    return 0;
}

int brcm_wifi_status(brcm_wifi_status_t *out) {
    if (!out) {
        return -1;
    }
    kmemset(out, 0, sizeof(*out));
    out->hw_present = s_brcm.sdio_ready;
    out->fw_loaded  = s_brcm.fw_loaded;
    out->state      = s_brcm.wifi_state;
    out->chip_id    = s_brcm.chip_id;
    out->chip_rev   = s_brcm.chip_rev;
    out->band       = s_brcm.band;
    out->channel    = s_brcm.channel;
    out->freq_mhz   = s_brcm.freq_mhz ? s_brcm.freq_mhz : brcm_channel_to_mhz(s_brcm.channel);
    out->rssi       = s_brcm.rssi;
    kmemcpy(out->mac, s_brcm.mac, 6U);
    kmemcpy(out->bssid, s_brcm.bssid, 6U);
    kmemcpy(out->ssid, s_brcm.ssid, sizeof(out->ssid));
    return 0;
}

void brcm_wifi_get_mac(uint8_t mac_out[6]) {
    if (!mac_out) {
        return;
    }
    if (s_brcm.sdio_ready) {
        kmemcpy(mac_out, s_brcm.mac, 6U);
    } else {
        kmemset(mac_out, 0, 6U);
    }
}

int brcm_wifi_send(const void *data, uint32_t len) {
    if (!s_brcm.sdio_ready || !s_brcm.fw_loaded ||
        s_brcm.wifi_state != BRCM_WIFI_STATE_CONNECTED ||
        !data || len == 0U || len > 1536U) {
        return -1;
    }
    uint32_t total = 12U + 4U + len; /* SDPCM (12) + BCDC data hdr (4) + payload */
    uint32_t aligned = (total + 3U) & ~3U;
    kmemset(s_brcm_pkt_buf, 0, aligned);

    s_brcm_pkt_buf[0] = (uint8_t)(total & 0xFFU);
    s_brcm_pkt_buf[1] = (uint8_t)((total >> 8) & 0xFFU);
    s_brcm_pkt_buf[2] = (uint8_t)(~s_brcm_pkt_buf[0]);
    s_brcm_pkt_buf[3] = (uint8_t)(~s_brcm_pkt_buf[1]);
    s_brcm_pkt_buf[4] = s_brcm.tx_seq++;
    s_brcm_pkt_buf[5] = SDPCM_CHAN_DATA;
    s_brcm_pkt_buf[7] = 12U;
    s_brcm_pkt_buf[12] = BCDC_FLAG_VER;

    kmemcpy(&s_brcm_pkt_buf[16], data, len);
    return sdio_cmd53(1, 2U, 0U, 1, s_brcm_pkt_buf, aligned);
}

int brcm_wifi_recv(void *buf, uint32_t maxlen) {
    if (!s_brcm.sdio_ready || !s_brcm.fw_loaded || !buf || maxlen == 0U) {
        return -1;
    }

    uint32_t int_st = 0U;
    if (brcm_bp_read32(s_brcm.sdiod_base + SDIOD_CORE_INTSTATUS, &int_st) != 0) {
        return -1;
    }
    if ((int_st & 0xFFU) == 0U) {
        return 0;
    }

    uint8_t hdr[4];
    if (sdio_cmd53(0, 2U, 0U, 1, hdr, 4U) != 0) {
        return -1;
    }
    uint16_t len  = (uint16_t)hdr[0] | ((uint16_t)hdr[1] << 8);
    uint16_t clen = (uint16_t)hdr[2] | ((uint16_t)hdr[3] << 8);
    if (len == 0U || (uint16_t)(len ^ clen) != 0xFFFFU || len <= 12U || len > sizeof(s_brcm_pkt_buf)) {
        return 0;
    }

    uint32_t rem = (uint32_t)len - 4U;
    uint32_t aligned_rem = (rem + 3U) & ~3U;
    if (sdio_cmd53(0, 2U, 0U, 1, s_brcm_pkt_buf + 4U, aligned_rem) != 0) {
        return -1;
    }

    uint8_t chan = s_brcm_pkt_buf[5] & 0x0FU;
    uint8_t data_off = s_brcm_pkt_buf[7];
    if (chan == SDPCM_CHAN_DATA && data_off + 4U < len) {
        uint32_t hdr_total = (uint32_t)data_off + 4U + ((uint32_t)s_brcm_pkt_buf[data_off + 3U] * 4U);
        if (hdr_total < len) {
            uint32_t pay_len = (uint32_t)len - hdr_total;
            uint32_t copy = (pay_len < maxlen) ? pay_len : maxlen;
            kmemcpy(buf, s_brcm_pkt_buf + hdr_total, copy);
            return (int)copy;
        }
    }
    return 0;
}
