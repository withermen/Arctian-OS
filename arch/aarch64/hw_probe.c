#include "arch.h"

/* BCM2711 GENET v5 register offsets */
#define GENET_SYS_REV_CTRL   0x0000UL
#define GENET_UMAC_MAC0      0x080CUL
#define GENET_UMAC_MAC1      0x0810UL

/* BCM2711 PCIe RC register offsets */
#define PCIE_CFG_ID          0x0000UL
#define PCIE_CFG_REV         0x0008UL
#define PCIE_MISC_STATUS     0x4068UL

/* SDHCI standard register offsets (EMMC2 & SDIO) */
#define SDHCI_PRESENT_STATE  0x0024UL
#define SDHCI_CAPABILITIES   0x0040UL
#define SDHCI_SLOT_INT_VER   0x00FCUL

volatile int g_probe_active  = 0;
volatile int g_probe_faulted = 0;

static rpi4_hw_info_t g_hw;

int arch_safe_read32(uintptr_t addr, uint32_t *out) {
    g_probe_faulted = 0;
    dsb();
    g_probe_active = 1;
    dsb();
    isb();
    uint32_t val = 0;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(val) : "r"(addr) : "memory");
    dsb();
    isb();
    g_probe_active = 0;
    dsb();
    if (g_probe_faulted) {
        if (out) *out = 0U;
        return 0;
    }
    if (out) *out = val;
    return 1;
}

void hw_probe_all(void) {
    kmemset(&g_hw, 0, sizeof(g_hw));

    if (arch_safe_read32(BCM2711_GENET_BASE + GENET_SYS_REV_CTRL, &g_hw.genet_rev)) {
        g_hw.genet_ok = 1;
        arch_safe_read32(BCM2711_GENET_BASE + GENET_UMAC_MAC0, &g_hw.genet_mac_hi);
        arch_safe_read32(BCM2711_GENET_BASE + GENET_UMAC_MAC1, &g_hw.genet_mac_lo);
    }

    if (arch_safe_read32(BCM2711_PCIE_RC_BASE + PCIE_CFG_ID, &g_hw.pcie_id)) {
        g_hw.pcie_ok = 1;
        arch_safe_read32(BCM2711_PCIE_RC_BASE + PCIE_CFG_REV, &g_hw.pcie_rev);
        arch_safe_read32(BCM2711_PCIE_RC_BASE + PCIE_MISC_STATUS, &g_hw.pcie_status);
    }

    if (arch_safe_read32(BCM2711_EMMC2_BASE + SDHCI_SLOT_INT_VER, &g_hw.emmc2_ver)) {
        g_hw.emmc2_ok = 1;
        arch_safe_read32(BCM2711_EMMC2_BASE + SDHCI_PRESENT_STATE, &g_hw.emmc2_present);
        arch_safe_read32(BCM2711_EMMC2_BASE + SDHCI_CAPABILITIES, &g_hw.emmc2_caps0);
    }

    if (arch_safe_read32(BCM2711_SDIO_BASE + SDHCI_SLOT_INT_VER, &g_hw.sdio_ver)) {
        g_hw.sdio_ok = 1;
        arch_safe_read32(BCM2711_SDIO_BASE + SDHCI_PRESENT_STATE, &g_hw.sdio_present);
        arch_safe_read32(BCM2711_SDIO_BASE + SDHCI_CAPABILITIES, &g_hw.sdio_caps0);
    }
}

const rpi4_hw_info_t *hw_probe_get_info(void) {
    return &g_hw;
}
