#include "arch.h"

/* =========================================================================
 * BCM2711 GENET v5 Gigabit Ethernet Driver (0xFD580000)
 * Raspberry Pi 4 Model B (BCM54213PE RGMII GPHY)
 * ========================================================================= */

/* GENET Block Offsets */
#define GENET_SYS_OFF             0x0000UL
#define GENET_EXT_OFF             0x0080UL
#define GENET_INTRL2_0_OFF        0x0200UL
#define GENET_INTRL2_1_OFF        0x0240UL
#define GENET_RBUF_OFF            0x0300UL
#define GENET_TBUF_OFF            0x0600UL
#define GENET_UMAC_OFF            0x0800UL
#define GENET_RDMA_OFF            0x2000UL
#define GENET_TDMA_OFF            0x4000UL

/* SYS Registers */
#define SYS_REV_CTRL              (GENET_SYS_OFF + 0x0000UL)
#define SYS_PORT_CTRL             (GENET_SYS_OFF + 0x0004UL)
#define SYS_RBUF_FLUSH_CTRL       (GENET_SYS_OFF + 0x0008UL)
#define SYS_TBUF_FLUSH_CTRL       (GENET_SYS_OFF + 0x000CUL)

#define PORT_MODE_EXT_GPHY        3U
#define SYS_RBUF_FLUSH_RESET      (1U << 1)
#define SYS_TBUF_FLUSH_RESET      (1U << 0)

/* EXT Registers */
#define EXT_RGMII_OOB_CTRL        (GENET_EXT_OFF + 0x000CUL)
#define EXT_GPHY_CTRL             (GENET_EXT_OFF + 0x001CUL)

#define RGMII_LINK                (1U << 4)
#define RGMII_OOB_DISABLE         (1U << 5)
#define RGMII_MODE_EN             (1U << 6)
#define RGMII_ID_MODE_DIS         (1U << 16)

/* INTRL2 Registers */
#define INTRL2_CPU_CLEAR          0x0008UL
#define INTRL2_CPU_MASK_SET       0x0010UL

/* RBUF / TBUF Registers */
#define RBUF_CTRL                 (GENET_RBUF_OFF + 0x0000UL)
#define RBUF_CHK_CTRL             (GENET_RBUF_OFF + 0x0014UL)
#define RBUF_TBUF_SIZE_CTRL       (GENET_RBUF_OFF + 0x00B4UL)
#define TBUF_CTRL                 (GENET_TBUF_OFF + 0x0000UL)

/* UMAC Registers */
#define UMAC_CMD                  (GENET_UMAC_OFF + 0x0008UL)
#define UMAC_MAC0                 (GENET_UMAC_OFF + 0x000CUL)
#define UMAC_MAC1                 (GENET_UMAC_OFF + 0x0010UL)
#define UMAC_MAX_FRAME_LEN        (GENET_UMAC_OFF + 0x0014UL)
#define UMAC_TX_FLUSH             (GENET_UMAC_OFF + 0x0334UL)
#define UMAC_MIB_CTRL             (GENET_UMAC_OFF + 0x0580UL)
#define UMAC_MDIO_CMD             (GENET_UMAC_OFF + 0x0614UL)

#define CMD_TX_EN                 (1U << 0)
#define CMD_RX_EN                 (1U << 1)
#define CMD_SPEED_SHIFT           2U
#define CMD_SPEED_MASK            (3U << CMD_SPEED_SHIFT)
#define CMD_SPEED_10              0U
#define CMD_SPEED_100             1U
#define CMD_SPEED_1000            2U
#define CMD_PROMISC               (1U << 4)
#define CMD_PAD_EN                (1U << 5)
#define CMD_CRC_FWD               (1U << 6)
#define CMD_RX_PAUSE_IGNORE       (1U << 8)
#define CMD_HD_EN                 (1U << 10)
#define CMD_SW_RESET              (1U << 13)
#define CMD_TX_PAUSE_IGNORE       (1U << 28)

#define MDIO_START_BUSY           (1U << 29)
#define MDIO_READ_FAIL            (1U << 28)
#define MDIO_RD                   (2U << 26)
#define MDIO_WR                   (1U << 26)
#define MDIO_PMD_SHIFT            21U
#define MDIO_REG_SHIFT            16U

/* MII Standard PHY Registers */
#define MII_BMCR                  0x00U
#define MII_BMSR                  0x01U
#define MII_PHYSID1               0x02U
#define MII_PHYSID2               0x03U
#define MII_ADVERTISE             0x04U
#define MII_LPA                   0x05U
#define MII_CTRL1000              0x09U
#define MII_STAT1000              0x0AU

#define BMCR_RESET                (1U << 15)
#define BMCR_ANENABLE             (1U << 12)
#define BMCR_ANRESTART            (1U << 9)
#define BMSR_LSTATUS              (1U << 2)
#define BMSR_ANEGCOMPLETE         (1U << 5)

/* GENET v5 DMA Ring 16 (Default Queue) */
#define GENET_DEFAULT_RING        16U
#define GENET_DESC_SIZE           12U
#define GENET_DESC_WORDS          3U
#define GENET_NUM_DESCS           64U
#define GENET_BUF_SIZE            2048U
#define GENET_MAX_FRAME_LEN       1536U

/* Descriptor RAM offsets (256 descriptors * 12 bytes = 0xC00; rings start at +0xC00) */
#define GENET_RING_REG_OFF(r)     (0x0C00UL + ((uintptr_t)(r) * 0x40UL))
#define GENET_DMA_CTRL_OFF        (0x0C00UL + (17UL * 0x40UL))

#define RDMA_RING16_BASE          (GENET_RDMA_OFF + GENET_RING_REG_OFF(GENET_DEFAULT_RING))
#define TDMA_RING16_BASE          (GENET_TDMA_OFF + GENET_RING_REG_OFF(GENET_DEFAULT_RING))
#define RDMA_GLB_BASE             (GENET_RDMA_OFF + GENET_DMA_CTRL_OFF)
#define TDMA_GLB_BASE             (GENET_TDMA_OFF + GENET_DMA_CTRL_OFF)

/* Descriptor fields */
#define DMA_DESC_LEN_STAT         0x00UL
#define DMA_DESC_ADDR_LO          0x04UL
#define DMA_DESC_ADDR_HI          0x08UL

#define DMA_BUFLENGTH_SHIFT       16U
#define DMA_BUFLENGTH_MASK        0x0FFFU
#define DMA_EOP                   (1U << 14)
#define DMA_SOP                   (1U << 13)
#define DMA_TX_QTAG_MASK          (0x3FU << 7)
#define DMA_TX_APPEND_CRC         (1U << 6)
#define DMA_TX_OW_CRC             (1U << 5)
#define DMA_RX_FI_MASK            0x001FU

/* Per-Ring Register Offsets */
#define RDMA_WRITE_PTR            0x00UL
#define RDMA_WRITE_PTR_HI         0x04UL
#define RDMA_PROD_INDEX           0x08UL
#define RDMA_CONS_INDEX           0x0CUL
#define RDMA_RING_BUF_SIZE        0x10UL
#define RDMA_START_ADDR           0x14UL
#define RDMA_START_ADDR_HI        0x18UL
#define RDMA_END_ADDR             0x1CUL
#define RDMA_END_ADDR_HI          0x20UL
#define RDMA_MBUF_DONE_THRESH     0x24UL
#define RDMA_XON_XOFF_THRESH      0x28UL
#define RDMA_READ_PTR             0x2CUL
#define RDMA_READ_PTR_HI          0x30UL

#define TDMA_READ_PTR             0x00UL
#define TDMA_READ_PTR_HI          0x04UL
#define TDMA_CONS_INDEX           0x08UL
#define TDMA_PROD_INDEX           0x0CUL
#define TDMA_RING_BUF_SIZE        0x10UL
#define TDMA_START_ADDR           0x14UL
#define TDMA_START_ADDR_HI        0x18UL
#define TDMA_END_ADDR             0x1CUL
#define TDMA_END_ADDR_HI          0x20UL
#define TDMA_MBUF_DONE_THRESH     0x24UL
#define TDMA_FLOW_PERIOD          0x28UL
#define TDMA_WRITE_PTR            0x2CUL
#define TDMA_WRITE_PTR_HI         0x30UL

/* Global DMA Registers */
#define DMA_RING_CFG              0x00UL
#define DMA_CTRL                  0x04UL
#define DMA_STATUS                0x08UL
#define DMA_SCB_BURST_SIZE        0x0CUL

#define DMA_CTRL_EN               (1U << 0)
#define DMA_RING_BUF_EN(r)        (1U << ((r) + 1U))

/* VideoCore Mailbox Tag for Board MAC Address */
#define MBOX_TAG_GET_BOARD_MAC    0x00010003U

typedef struct {
    int      probed;
    int      ready;
    uint32_t sys_rev;
    uint8_t  mac[6];
    int      phy_addr;
    int      link_up;
    int      speed_mbps;
    int      full_duplex;
    uint32_t tx_prod;
    uint32_t rx_cons;
    uint64_t last_link_ms;
} genet_state_t;

static genet_state_t s_genet;

/* Cache-line aligned DMA packet buffers for Ring 16 */
static uint8_t s_tx_bufs[GENET_NUM_DESCS][GENET_BUF_SIZE] __attribute__((aligned(64)));
static uint8_t s_rx_bufs[GENET_NUM_DESCS][GENET_BUF_SIZE] __attribute__((aligned(64)));

static inline uint32_t g_r32(uintptr_t off) {
    return mmio_read32(BCM2711_GENET_BASE + off);
}

static inline void g_w32(uintptr_t off, uint32_t val) {
    mmio_write32(BCM2711_GENET_BASE + off, val);
}

static inline uintptr_t rdma_desc_off(uint32_t idx) {
    return GENET_RDMA_OFF + ((uintptr_t)(idx % GENET_NUM_DESCS) * GENET_DESC_SIZE);
}

static inline uintptr_t tdma_desc_off(uint32_t idx) {
    return GENET_TDMA_OFF + ((uintptr_t)(idx % GENET_NUM_DESCS) * GENET_DESC_SIZE);
}

static int genet_mdio_read(int phy_addr, uint8_t reg, uint16_t *val_out) {
    uint32_t cmd = MDIO_START_BUSY | MDIO_RD |
                   (((uint32_t)phy_addr & 0x1FU) << MDIO_PMD_SHIFT) |
                   (((uint32_t)reg & 0x1FU) << MDIO_REG_SHIFT);
    g_w32(UMAC_MDIO_CMD, cmd);

    for (uint32_t t = 0; t < 5000U; t++) {
        uint32_t v = g_r32(UMAC_MDIO_CMD);
        if ((v & MDIO_START_BUSY) == 0U) {
            if (v & MDIO_READ_FAIL) {
                return -1;
            }
            if (val_out) {
                *val_out = (uint16_t)(v & 0xFFFFU);
            }
            return 0;
        }
        udelay(2);
    }
    return -1;
}

static int genet_mdio_write(int phy_addr, uint8_t reg, uint16_t val) {
    uint32_t cmd = MDIO_START_BUSY | MDIO_WR |
                   (((uint32_t)phy_addr & 0x1FU) << MDIO_PMD_SHIFT) |
                   (((uint32_t)reg & 0x1FU) << MDIO_REG_SHIFT) |
                   (uint32_t)val;
    g_w32(UMAC_MDIO_CMD, cmd);

    for (uint32_t t = 0; t < 5000U; t++) {
        if ((g_r32(UMAC_MDIO_CMD) & MDIO_START_BUSY) == 0U) {
            return 0;
        }
        udelay(2);
    }
    return -1;
}

static int mac_is_valid(const uint8_t mac[6]) {
    if ((mac[0] & 1U) != 0U) {
        return 0; /* Multicast bit set */
    }
    uint32_t sum = 0;
    for (int i = 0; i < 6; i++) {
        sum |= mac[i];
    }
    return sum != 0U;
}

static void genet_resolve_mac(void) {
    uint32_t mac0 = g_r32(UMAC_MAC0);
    uint32_t mac1 = g_r32(UMAC_MAC1);

    uint8_t mac[6];
    mac[0] = (uint8_t)((mac0 >> 24) & 0xFFU);
    mac[1] = (uint8_t)((mac0 >> 16) & 0xFFU);
    mac[2] = (uint8_t)((mac0 >> 8)  & 0xFFU);
    mac[3] = (uint8_t)(mac0 & 0xFFU);
    mac[4] = (uint8_t)((mac1 >> 8)  & 0xFFU);
    mac[5] = (uint8_t)(mac1 & 0xFFU);

    if (!mac_is_valid(mac)) {
        /* Fallback to VideoCore Mailbox GET_BOARD_MAC_ADDRESS (0x00010003) */
        kmemset((void *)mbox_buf, 0, sizeof(mbox_buf));
        mbox_buf[0] = 8U * 4U;
        mbox_buf[1] = 0U;
        mbox_buf[2] = MBOX_TAG_GET_BOARD_MAC;
        mbox_buf[3] = 6U;
        mbox_buf[4] = 0U;
        mbox_buf[5] = 0U;
        mbox_buf[6] = 0U;
        mbox_buf[7] = 0U;
        if (mbox_call(MBOX_CH_PROP)) {
            const volatile uint8_t *mb = (const volatile uint8_t *)&mbox_buf[5];
            for (int i = 0; i < 6; i++) {
                mac[i] = mb[i];
            }
        }
    }

    if (!mac_is_valid(mac)) {
        /* Deterministic locally-administered fallback if firmware left MAC blank */
        mac[0] = 0xDCU; mac[1] = 0xA6U; mac[2] = 0x32U;
        mac[3] = 0x00U; mac[4] = 0x00U; mac[5] = 0x01U;
    }

    kmemcpy(s_genet.mac, mac, 6U);

    mac0 = ((uint32_t)mac[0] << 24) | ((uint32_t)mac[1] << 16) |
           ((uint32_t)mac[2] << 8)  | (uint32_t)mac[3];
    mac1 = ((uint32_t)mac[4] << 8)  | (uint32_t)mac[5];
    g_w32(UMAC_MAC0, mac0);
    g_w32(UMAC_MAC1, mac1);
}

static int genet_find_phy(void) {
    /* On RPi4, BCM54213PE is normally at MDIO address 1 */
    uint16_t id1 = 0, id2 = 0;
    if (genet_mdio_read(1, MII_PHYSID1, &id1) == 0 &&
        genet_mdio_read(1, MII_PHYSID2, &id2) == 0 &&
        id1 != 0xFFFFU && (id1 != 0U || id2 != 0U)) {
        return 1;
    }
    for (int addr = 0; addr < 32; addr++) {
        if (genet_mdio_read(addr, MII_PHYSID1, &id1) == 0 &&
            genet_mdio_read(addr, MII_PHYSID2, &id2) == 0 &&
            id1 != 0xFFFFU && (id1 != 0U || id2 != 0U)) {
            return addr;
        }
    }
    return 1;
}

static void genet_update_link_from_phy(void) {
    if (!s_genet.ready) {
        return;
    }

    uint16_t bmsr = 0;
    (void)genet_mdio_read(s_genet.phy_addr, MII_BMSR, &bmsr);
    if (genet_mdio_read(s_genet.phy_addr, MII_BMSR, &bmsr) != 0) {
        s_genet.link_up = 0;
        return;
    }

    int up = (bmsr & BMSR_LSTATUS) ? 1 : 0;
    int speed = 1000;
    int fd = 1;

    if (up) {
        uint16_t ctrl1000 = 0, stat1000 = 0, adv = 0, lpa = 0;
        (void)genet_mdio_read(s_genet.phy_addr, MII_CTRL1000, &ctrl1000);
        (void)genet_mdio_read(s_genet.phy_addr, MII_STAT1000, &stat1000);
        (void)genet_mdio_read(s_genet.phy_addr, MII_ADVERTISE, &adv);
        (void)genet_mdio_read(s_genet.phy_addr, MII_LPA, &lpa);

        uint16_t gig_common = (uint16_t)((ctrl1000 << 2) & stat1000);
        uint16_t common = adv & lpa;
        if (gig_common & (1U << 11)) {
            speed = 1000;
            fd = 1;
        } else if (gig_common & (1U << 10)) {
            speed = 1000;
            fd = 0;
        } else if (common & (1U << 8)) {
            speed = 100;
            fd = 1;
        } else if (common & (1U << 7)) {
            speed = 100;
            fd = 0;
        } else if (common & (1U << 6)) {
            speed = 10;
            fd = 1;
        } else if (common & (1U << 5)) {
            speed = 10;
            fd = 0;
        }
    }

    int changed = (up != s_genet.link_up) || (speed != s_genet.speed_mbps) || (fd != s_genet.full_duplex);
    s_genet.link_up = up;
    s_genet.speed_mbps = speed;
    s_genet.full_duplex = fd;

    if (changed) {
        uint32_t cmd = g_r32(UMAC_CMD);
        cmd &= ~(CMD_SPEED_MASK | CMD_HD_EN);
        if (speed == 1000) {
            cmd |= (CMD_SPEED_1000 << CMD_SPEED_SHIFT);
        } else if (speed == 100) {
            cmd |= (CMD_SPEED_100 << CMD_SPEED_SHIFT);
        } else {
            cmd |= (CMD_SPEED_10 << CMD_SPEED_SHIFT);
        }
        if (!fd) {
            cmd |= CMD_HD_EN;
        }
        g_w32(UMAC_CMD, cmd);

        uint32_t oob = g_r32(EXT_RGMII_OOB_CTRL);
        if (up) {
            oob |= RGMII_LINK;
        } else {
            oob &= ~RGMII_LINK;
        }
        g_w32(EXT_RGMII_OOB_CTRL, oob);
    }
}

static void genet_init_rings(void) {
    /* Stop RDMA & TDMA engines */
    g_w32(RDMA_GLB_BASE + DMA_CTRL, 0U);
    g_w32(TDMA_GLB_BASE + DMA_CTRL, 0U);

    for (uint32_t t = 0; t < 1000U; t++) {
        if ((g_r32(RDMA_GLB_BASE + DMA_STATUS) & 1U) &&
            (g_r32(TDMA_GLB_BASE + DMA_STATUS) & 1U)) {
            break;
        }
        udelay(10);
    }

    /* Populate RDMA descriptors for Ring 16 */
    kmemset(s_rx_bufs, 0, sizeof(s_rx_bufs));
    kmemset(s_tx_bufs, 0, sizeof(s_tx_bufs));

    for (uint32_t i = 0; i < GENET_NUM_DESCS; i++) {
        uintptr_t d = rdma_desc_off(i);
        uintptr_t buf_pa = (uintptr_t)s_rx_bufs[i];
        dcache_clean_inv(s_rx_bufs[i], GENET_BUF_SIZE);
        g_w32(d + DMA_DESC_LEN_STAT, (GENET_BUF_SIZE << DMA_BUFLENGTH_SHIFT));
        g_w32(d + DMA_DESC_ADDR_LO, (uint32_t)(buf_pa & 0xFFFFFFFFULL));
        g_w32(d + DMA_DESC_ADDR_HI, (uint32_t)((uint64_t)buf_pa >> 32));

        uintptr_t td = tdma_desc_off(i);
        g_w32(td + DMA_DESC_LEN_STAT, 0U);
        g_w32(td + DMA_DESC_ADDR_LO, 0U);
        g_w32(td + DMA_DESC_ADDR_HI, 0U);
    }

    uint32_t end_word = (GENET_NUM_DESCS * GENET_DESC_WORDS) - 1U;
    uint32_t ring_buf_cfg = (GENET_NUM_DESCS << 16) | GENET_BUF_SIZE;

    /* Configure RDMA Ring 16 */
    g_w32(RDMA_RING16_BASE + RDMA_WRITE_PTR, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_WRITE_PTR_HI, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_PROD_INDEX, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_CONS_INDEX, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_RING_BUF_SIZE, ring_buf_cfg);
    g_w32(RDMA_RING16_BASE + RDMA_START_ADDR, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_START_ADDR_HI, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_END_ADDR, end_word);
    g_w32(RDMA_RING16_BASE + RDMA_END_ADDR_HI, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_MBUF_DONE_THRESH, 1U);
    g_w32(RDMA_RING16_BASE + RDMA_XON_XOFF_THRESH, (5U << 16) | 16U);
    g_w32(RDMA_RING16_BASE + RDMA_READ_PTR, 0U);
    g_w32(RDMA_RING16_BASE + RDMA_READ_PTR_HI, 0U);

    /* Configure TDMA Ring 16 */
    g_w32(TDMA_RING16_BASE + TDMA_READ_PTR, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_READ_PTR_HI, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_CONS_INDEX, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_PROD_INDEX, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_RING_BUF_SIZE, ring_buf_cfg);
    g_w32(TDMA_RING16_BASE + TDMA_START_ADDR, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_START_ADDR_HI, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_END_ADDR, end_word);
    g_w32(TDMA_RING16_BASE + TDMA_END_ADDR_HI, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_MBUF_DONE_THRESH, 1U);
    g_w32(TDMA_RING16_BASE + TDMA_FLOW_PERIOD, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_WRITE_PTR, 0U);
    g_w32(TDMA_RING16_BASE + TDMA_WRITE_PTR_HI, 0U);

    s_genet.tx_prod = 0U;
    s_genet.rx_cons = 0U;

    /* Enable Ring 16 in RDMA & TDMA */
    g_w32(RDMA_GLB_BASE + DMA_SCB_BURST_SIZE, 0x08U);
    g_w32(TDMA_GLB_BASE + DMA_SCB_BURST_SIZE, 0x08U);
    g_w32(RDMA_GLB_BASE + DMA_RING_CFG, (1U << GENET_DEFAULT_RING));
    g_w32(TDMA_GLB_BASE + DMA_RING_CFG, (1U << GENET_DEFAULT_RING));

    dsb();
    g_w32(RDMA_GLB_BASE + DMA_CTRL, DMA_CTRL_EN | DMA_RING_BUF_EN(GENET_DEFAULT_RING));
    g_w32(TDMA_GLB_BASE + DMA_CTRL, DMA_CTRL_EN | DMA_RING_BUF_EN(GENET_DEFAULT_RING));
}

int genet_rpi4_init(void) {
    kmemset(&s_genet, 0, sizeof(s_genet));

    uint32_t rev = 0U;
    if (!arch_safe_read32(BCM2711_GENET_BASE + SYS_REV_CTRL, &rev) ||
        rev == 0U || rev == 0xFFFFFFFFU) {
        rpi4_printf("[genet] offline/unmapped (QEMU)\n");
        return 0;
    }

    s_genet.probed = 1;
    s_genet.sys_rev = rev;

    /* Reset RBUF and TBUF */
    g_w32(SYS_RBUF_FLUSH_CTRL, SYS_RBUF_FLUSH_RESET);
    udelay(20);
    g_w32(SYS_RBUF_FLUSH_CTRL, 0U);
    udelay(20);

    g_w32(SYS_TBUF_FLUSH_CTRL, SYS_TBUF_FLUSH_RESET);
    udelay(20);
    g_w32(SYS_TBUF_FLUSH_CTRL, 0U);
    udelay(20);

    /* Mask and clear INTRL2 interrupts (polled mode) */
    g_w32(GENET_INTRL2_0_OFF + INTRL2_CPU_MASK_SET, 0xFFFFFFFFU);
    g_w32(GENET_INTRL2_0_OFF + INTRL2_CPU_CLEAR, 0xFFFFFFFFU);
    g_w32(GENET_INTRL2_1_OFF + INTRL2_CPU_MASK_SET, 0xFFFFFFFFU);
    g_w32(GENET_INTRL2_1_OFF + INTRL2_CPU_CLEAR, 0xFFFFFFFFU);

    /* Reset UMAC */
    g_w32(UMAC_CMD, 0U);
    g_w32(UMAC_CMD, CMD_SW_RESET);
    udelay(20);
    g_w32(UMAC_CMD, 0U);

    g_w32(UMAC_TX_FLUSH, 1U);
    udelay(10);
    g_w32(UMAC_TX_FLUSH, 0U);

    g_w32(UMAC_MIB_CTRL, 0x07U);
    g_w32(UMAC_MIB_CTRL, 0U);

    g_w32(UMAC_MAX_FRAME_LEN, GENET_MAX_FRAME_LEN);
    g_w32(RBUF_TBUF_SIZE_CTRL, 1U);
    g_w32(RBUF_CTRL, 0U);
    g_w32(RBUF_CHK_CTRL, 0U);
    g_w32(TBUF_CTRL, 0U);

    /* Configure external RGMII GPHY port mode */
    g_w32(SYS_PORT_CTRL, PORT_MODE_EXT_GPHY);
    uint32_t oob = g_r32(EXT_RGMII_OOB_CTRL);
    oob &= ~RGMII_OOB_DISABLE;
    oob |= RGMII_MODE_EN | RGMII_ID_MODE_DIS;
    g_w32(EXT_RGMII_OOB_CTRL, oob);

    genet_resolve_mac();

    s_genet.phy_addr = genet_find_phy();
    uint16_t bmcr = 0;
    if (genet_mdio_read(s_genet.phy_addr, MII_BMCR, &bmcr) == 0) {
        if (!(bmcr & BMCR_ANENABLE)) {
            (void)genet_mdio_write(s_genet.phy_addr, MII_BMCR,
                                   (uint16_t)(bmcr | BMCR_ANENABLE | BMCR_ANRESTART));
        }
    }

    genet_init_rings();

    /* Default 1000M full-duplex with padding & pause ignore; updated by PHY link check */
    g_w32(UMAC_CMD, (CMD_SPEED_1000 << CMD_SPEED_SHIFT) | CMD_PAD_EN |
                    CMD_RX_PAUSE_IGNORE | CMD_TX_PAUSE_IGNORE);

    s_genet.ready = 1;
    genet_update_link_from_phy();
    s_genet.last_link_ms = timer_uptime_ms();

    /* Enable MAC TX and RX */
    g_w32(UMAC_CMD, g_r32(UMAC_CMD) | CMD_TX_EN | CMD_RX_EN);

    rpi4_printf("[genet] BCM2711 GENET v5 ready (rev=0x%08x MAC=%02x:%02x:%02x:%02x:%02x:%02x phy=%d link=%s %dMbps)\n",
                s_genet.sys_rev,
                s_genet.mac[0], s_genet.mac[1], s_genet.mac[2],
                s_genet.mac[3], s_genet.mac[4], s_genet.mac[5],
                s_genet.phy_addr,
                s_genet.link_up ? "UP" : "DOWN",
                s_genet.speed_mbps);
    return 1;
}

int genet_rpi4_present(void) {
    return s_genet.ready;
}

int genet_rpi4_link_up(void) {
    if (!s_genet.ready) {
        return 0;
    }
    uint64_t now = timer_uptime_ms();
    if (now - s_genet.last_link_ms >= 500ULL) {
        s_genet.last_link_ms = now;
        genet_update_link_from_phy();
    }
    return s_genet.link_up;
}

void genet_rpi4_get_mac(uint8_t mac_out[6]) {
    if (!mac_out) {
        return;
    }
    if (s_genet.ready) {
        kmemcpy(mac_out, s_genet.mac, 6U);
    } else {
        kmemset(mac_out, 0, 6U);
    }
}

int genet_rpi4_send(const void *data, uint32_t len) {
    if (!s_genet.ready || !data || len == 0U || len > GENET_MAX_FRAME_LEN) {
        return -1;
    }

    /* Ensure TX ring has at least one free descriptor */
    uint32_t cons = g_r32(TDMA_RING16_BASE + TDMA_CONS_INDEX) & 0xFFFFU;
    uint32_t in_flight = (s_genet.tx_prod - cons) & 0xFFFFU;
    if (in_flight >= GENET_NUM_DESCS - 1U) {
        for (uint32_t t = 0; t < 2000U; t++) {
            cons = g_r32(TDMA_RING16_BASE + TDMA_CONS_INDEX) & 0xFFFFU;
            in_flight = (s_genet.tx_prod - cons) & 0xFFFFU;
            if (in_flight < GENET_NUM_DESCS - 1U) {
                break;
            }
            udelay(5);
        }
        if (in_flight >= GENET_NUM_DESCS - 1U) {
            return -1;
        }
    }

    uint32_t slot = s_genet.tx_prod % GENET_NUM_DESCS;
    uint32_t tx_len = (len < 60U) ? 60U : len;
    kmemcpy(s_tx_bufs[slot], data, len);
    if (tx_len > len) {
        kmemset(s_tx_bufs[slot] + len, 0, tx_len - len);
    }
    dcache_clean(s_tx_bufs[slot], tx_len);

    uintptr_t td = tdma_desc_off(slot);
    uintptr_t buf_pa = (uintptr_t)s_tx_bufs[slot];
    g_w32(td + DMA_DESC_ADDR_LO, (uint32_t)(buf_pa & 0xFFFFFFFFULL));
    g_w32(td + DMA_DESC_ADDR_HI, (uint32_t)((uint64_t)buf_pa >> 32));
    g_w32(td + DMA_DESC_LEN_STAT,
          ((tx_len & DMA_BUFLENGTH_MASK) << DMA_BUFLENGTH_SHIFT) |
              DMA_TX_QTAG_MASK | DMA_TX_APPEND_CRC | DMA_TX_OW_CRC |
              DMA_SOP | DMA_EOP);

    dsb();
    s_genet.tx_prod = (s_genet.tx_prod + 1U) & 0xFFFFU;
    g_w32(TDMA_RING16_BASE + TDMA_PROD_INDEX, s_genet.tx_prod);

    /* Wait briefly for DMA consumer to pick up frame */
    for (uint32_t t = 0; t < 2000U; t++) {
        uint32_t c = g_r32(TDMA_RING16_BASE + TDMA_CONS_INDEX) & 0xFFFFU;
        if (c == s_genet.tx_prod) {
            return 0;
        }
        udelay(5);
    }
    return 0;
}

int genet_rpi4_recv(void *buf, uint32_t maxlen) {
    if (!s_genet.ready || !buf || maxlen == 0U) {
        return -1;
    }

    uint32_t prod = g_r32(RDMA_RING16_BASE + RDMA_PROD_INDEX) & 0xFFFFU;
    if (prod == s_genet.rx_cons) {
        return 0;
    }

    uint32_t slot = s_genet.rx_cons % GENET_NUM_DESCS;
    uintptr_t rd = rdma_desc_off(slot);
    uint32_t len_stat = g_r32(rd + DMA_DESC_LEN_STAT);
    uint32_t pkt_len = (len_stat >> DMA_BUFLENGTH_SHIFT) & DMA_BUFLENGTH_MASK;

    int ret = 0;
    if ((len_stat & DMA_RX_FI_MASK) == 0U && pkt_len > 0U && pkt_len <= GENET_BUF_SIZE) {
        dcache_clean_inv(s_rx_bufs[slot], GENET_BUF_SIZE);
        uint32_t copy = (pkt_len < maxlen) ? pkt_len : maxlen;
        kmemcpy(buf, s_rx_bufs[slot], copy);
        ret = (int)copy;
    }

    /* Re-arm descriptor and advance consumer index */
    dcache_clean_inv(s_rx_bufs[slot], GENET_BUF_SIZE);
    g_w32(rd + DMA_DESC_LEN_STAT, (GENET_BUF_SIZE << DMA_BUFLENGTH_SHIFT));
    dsb();

    s_genet.rx_cons = (s_genet.rx_cons + 1U) & 0xFFFFU;
    g_w32(RDMA_RING16_BASE + RDMA_CONS_INDEX, s_genet.rx_cons);

    return ret;
}
