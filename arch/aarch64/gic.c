#include "arch.h"

static uintptr_t s_gicd_base = BCM2711_GICD_BASE;
static uintptr_t s_gicc_base = BCM2711_GICC_BASE;

/* GIC-400 Distributor registers */
#define GICD_CTLR        (s_gicd_base + 0x000UL)
#define GICD_TYPER       (s_gicd_base + 0x004UL)
#define GICD_IIDR        (s_gicd_base + 0x008UL)
#define GICD_IGROUPR(n)  (s_gicd_base + 0x080UL + (uintptr_t)(n) * 4UL)
#define GICD_ISENABLER(n)(s_gicd_base + 0x100UL + (uintptr_t)(n) * 4UL)
#define GICD_ICENABLER(n)(s_gicd_base + 0x180UL + (uintptr_t)(n) * 4UL)
#define GICD_ICPENDR(n)  (s_gicd_base + 0x280UL + (uintptr_t)(n) * 4UL)
#define GICD_IPRIORITYR(n)(s_gicd_base + 0x400UL + (uintptr_t)(n) * 4UL)
#define GICD_ITARGETSR(n)(s_gicd_base + 0x800UL + (uintptr_t)(n) * 4UL)
#define GICD_ICFGR(n)    (s_gicd_base + 0xC00UL + (uintptr_t)(n) * 4UL)

/* GIC-400 CPU Interface registers */
#define GICC_CTLR        (s_gicc_base + 0x000UL)
#define GICC_PMR         (s_gicc_base + 0x004UL)
#define GICC_BPR         (s_gicc_base + 0x008UL)
#define GICC_IAR         (s_gicc_base + 0x00CUL)
#define GICC_EOIR        (s_gicc_base + 0x010UL)

static uint32_t g_gic_typer = 0;
static uint32_t g_gic_iidr  = 0;
static uint32_t g_num_irqs  = 0;

void gic_init(void) {
    s_gicd_base = (uintptr_t)fdt_get_gicd_base();
    s_gicc_base = (uintptr_t)fdt_get_gicc_base();
    if (s_gicd_base == 0UL || s_gicc_base == 0UL) {
        g_gic_typer = 0U;
        g_gic_iidr  = 0U;
        g_num_irqs  = 0U;
        return;
    }

    g_gic_typer = mmio_read32(GICD_TYPER);
    g_gic_iidr  = mmio_read32(GICD_IIDR);
    g_num_irqs  = ((g_gic_typer & 0x1FU) + 1U) * 32U;
    if (g_num_irqs > 1020U) {
        g_num_irqs = 1020U;
    }

    /* Disable distributor during setup */
    mmio_write32(GICD_CTLR, 0U);

    uint32_t regs = g_num_irqs / 32U;
    for (uint32_t i = 0; i < regs; i++) {
        mmio_write32(GICD_ICENABLER(i), 0xFFFFFFFFU);
        mmio_write32(GICD_ICPENDR(i),   0xFFFFFFFFU);
        mmio_write32(GICD_IGROUPR(i),   0x00000000U);
    }

    /* Default priority 0xA0 for all interrupts, route SPIs to CPU 0 */
    uint32_t prio_regs = g_num_irqs / 4U;
    for (uint32_t i = 0; i < prio_regs; i++) {
        mmio_write32(GICD_IPRIORITYR(i), 0xA0A0A0A0U);
    }
    for (uint32_t i = 8; i < prio_regs; i++) {
        mmio_write32(GICD_ITARGETSR(i), 0x01010101U);
    }

    /* Level-triggered default for SPIs */
    uint32_t cfg_regs = g_num_irqs / 16U;
    for (uint32_t i = 2; i < cfg_regs; i++) {
        mmio_write32(GICD_ICFGR(i), 0U);
    }

    /* Enable distributor */
    mmio_write32(GICD_CTLR, 1U);

    /* Configure CPU interface: allow all priorities, enable signaling */
    mmio_write32(GICC_PMR, 0xFFU);
    mmio_write32(GICC_BPR, 0U);
    mmio_write32(GICC_CTLR, 1U);
    dsb();
    isb();
}

void gic_enable_irq(uint32_t irq) {
    if (s_gicd_base == 0UL || irq >= g_num_irqs) {
        return;
    }
    mmio_write32(GICD_ISENABLER(irq / 32U), 1U << (irq % 32U));
}

uint32_t gic_read_iar(void) {
    if (s_gicc_base == 0UL) {
        return 1023U;
    }
    return mmio_read32(GICC_IAR);
}

void gic_eoi(uint32_t iar) {
    if (s_gicc_base == 0UL) {
        return;
    }
    mmio_write32(GICC_EOIR, iar);
}

uint32_t gic_get_iidr(void) {
    return g_gic_iidr;
}

uint32_t gic_get_typer(void) {
    return g_gic_typer;
}

uint32_t gic_get_num_irqs(void) {
    return g_num_irqs;
}
