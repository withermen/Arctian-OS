#include "arch.h"

#define PAGE_DESC_BLOCK  0x1ULL
#define PAGE_DESC_TABLE  0x3ULL
#define PAGE_AF          (1ULL << 10)
#define PAGE_SH_OUTER    (2ULL << 8)
#define PAGE_SH_INNER    (3ULL << 8)
#define PAGE_PXN         (1ULL << 53)
#define PAGE_UXN         (1ULL << 54)

#define ATTR_NORMAL_WB   (0ULL << 2)
#define ATTR_DEVICE      (1ULL << 2)
#define MMU_ATTR_DEVICE  ATTR_DEVICE
#define ATTR_NORMAL_NC   (2ULL << 2)

#define BLOCK_2MB        (2ULL * 1024ULL * 1024ULL)
#define BLOCK_1GB        (1024ULL * 1024ULL * 1024ULL)

static uint64_t s_l1_table[512] __attribute__((aligned(4096)));
static uint64_t s_l2_low[512]   __attribute__((aligned(4096))); /* 0x00000000 .. 0x3FFFFFFF */
static uint64_t s_l2_high[512]  __attribute__((aligned(4096))); /* 0xC0000000 .. 0xFFFFFFFF */

void mmu_init(void) {
    /* 0x00000000 .. 0x3BFFFFFF (960 MB): Normal Write-Back Cacheable RAM */
    for (uint64_t i = 0; i < 480ULL; i++) {
        uint64_t pa = i * BLOCK_2MB;
        s_l2_low[i] = pa | ATTR_NORMAL_WB | PAGE_SH_INNER | PAGE_AF | PAGE_DESC_BLOCK;
    }
    /* 0x3C000000 .. 0x3FFFFFFF (64 MB): Normal Non-Cacheable (VideoCore / HDMI FB) */
    for (uint64_t i = 480ULL; i < 512ULL; i++) {
        uint64_t pa = i * BLOCK_2MB;
        s_l2_low[i] = pa | ATTR_NORMAL_NC | PAGE_SH_OUTER | PAGE_AF | PAGE_DESC_BLOCK;
    }

    /* 0xC0000000 .. 0xFBFFFFFF: Normal WB RAM; 0xFC000000 .. 0xFFFFFFFF: Device-nGnRnE */
    for (uint64_t i = 0; i < 480ULL; i++) {
        uint64_t pa = 0xC0000000ULL + i * BLOCK_2MB;
        s_l2_high[i] = pa | ATTR_NORMAL_WB | PAGE_SH_INNER | PAGE_AF | PAGE_DESC_BLOCK;
    }
    for (uint64_t i = 480ULL; i < 512ULL; i++) {
        uint64_t pa = 0xC0000000ULL + i * BLOCK_2MB;
        s_l2_high[i] = pa | ATTR_DEVICE | PAGE_AF | PAGE_PXN | PAGE_UXN | PAGE_DESC_BLOCK;
    }

    /* L1: 512 GB space (T0SZ=25 -> 39-bit VA), 1 GB per entry */
    for (uint64_t i = 0; i < 512ULL; i++) {
        s_l1_table[i] = 0ULL;
    }
    s_l1_table[0] = (uintptr_t)s_l2_low  | PAGE_DESC_TABLE;
    s_l1_table[1] = (1ULL * BLOCK_1GB)   | ATTR_NORMAL_WB | PAGE_SH_INNER | PAGE_AF | PAGE_DESC_BLOCK;
    s_l1_table[2] = (2ULL * BLOCK_1GB)   | ATTR_NORMAL_WB | PAGE_SH_INNER | PAGE_AF | PAGE_DESC_BLOCK;
    s_l1_table[3] = (uintptr_t)s_l2_high | PAGE_DESC_TABLE;
    /* 0x600000000 .. 0x63FFFFFFF (1 GB): BCM2711 PCIe outbound BAR space (VL805 xHCI) */
    s_l1_table[24] = (24ULL * BLOCK_1GB) | MMU_ATTR_DEVICE | PAGE_AF | PAGE_PXN | PAGE_UXN | PAGE_DESC_BLOCK;

    /* Board-specific Device MMIO regions detected via FDT */
    const fdt_info_t *fi = fdt_get_info();
    if (fi->board == BOARD_QEMU_VIRT) {
        /* 0x08000000 .. 0x09FFFFFF: QEMU virt GIC + PL011 UART + virtio MMIO */
        for (uint64_t i = 64ULL; i < 80ULL; i++) {
            uint64_t pa = i * BLOCK_2MB;
            s_l2_low[i] = pa | ATTR_DEVICE | PAGE_AF | PAGE_PXN | PAGE_UXN | PAGE_DESC_BLOCK;
        }
    } else if (fi->board == BOARD_RPI3) {
        /* 0x3F000000 .. 0x3FFFFFFF: BCM2837 peripherals */
        for (uint64_t i = 504ULL; i < 512ULL; i++) {
            uint64_t pa = i * BLOCK_2MB;
            s_l2_low[i] = pa | ATTR_DEVICE | PAGE_AF | PAGE_PXN | PAGE_UXN | PAGE_DESC_BLOCK;
        }
    } else if (fi->board == BOARD_RPI5) {
        /* 0x1040000000 .. 0x107FFFFFFF (1 GB): BCM2712 peripherals (RP1 / UART10 / GIC / MBOX) */
        s_l1_table[65] = (65ULL * BLOCK_1GB) | MMU_ATTR_DEVICE | PAGE_AF | PAGE_PXN | PAGE_UXN | PAGE_DESC_BLOCK;
    }

    /* Map high simple-framebuffer or FDT MMIO regions if outside initial 4 GB tables */
    if (fi->has_simplefb && fi->fb_base > 0ULL && fi->fb_size > 0ULL) {
        uint64_t start_gb = fi->fb_base / BLOCK_1GB;
        uint64_t end_gb   = (fi->fb_base + fi->fb_size - 1ULL) / BLOCK_1GB;
        for (uint64_t idx = start_gb; idx <= end_gb && idx < 512ULL; idx++) {
            if (idx >= 4ULL && s_l1_table[idx] == 0ULL) {
                s_l1_table[idx] = (idx * BLOCK_1GB) | ATTR_NORMAL_NC | PAGE_SH_OUTER | PAGE_AF | PAGE_DESC_BLOCK;
            }
        }
    }
    if (fi->has_uart0 && fi->uart0_base > 0ULL) {
        uint64_t idx = fi->uart0_base / BLOCK_1GB;
        if (idx >= 4ULL && idx < 512ULL && s_l1_table[idx] == 0ULL) {
            s_l1_table[idx] = (idx * BLOCK_1GB) | MMU_ATTR_DEVICE | PAGE_AF | PAGE_PXN | PAGE_UXN | PAGE_DESC_BLOCK;
        }
    }
    if (fi->has_gic && fi->gicd_base > 0ULL) {
        uint64_t idx = fi->gicd_base / BLOCK_1GB;
        if (idx >= 4ULL && idx < 512ULL && s_l1_table[idx] == 0ULL) {
            s_l1_table[idx] = (idx * BLOCK_1GB) | MMU_ATTR_DEVICE | PAGE_AF | PAGE_PXN | PAGE_UXN | PAGE_DESC_BLOCK;
        }
    }

    /* Attr0 = 0xFF (Normal WB), Attr1 = 0x00 (Device-nGnRnE), Attr2 = 0x44 (Normal NC) */
    uint64_t mair = 0x00000000004400FFULL;
    /* T0SZ=25 (39-bit VA), IRGN0=WBWA, ORGN0=WBWA, SH0=Inner, TG0=4KB, EPD1=1, IPS=40-bit */
    uint64_t tcr  = (25ULL << 0) | (1ULL << 8) | (1ULL << 10) | (3ULL << 12) |
                    (0ULL << 14) | (1ULL << 23) | (2ULL << 32);

    dsb();
    __asm__ volatile("msr mair_el1, %0" :: "r"(mair));
    __asm__ volatile("msr tcr_el1, %0" :: "r"(tcr));
    __asm__ volatile("msr ttbr0_el1, %0" :: "r"((uintptr_t)s_l1_table));
    isb();

    __asm__ volatile("tlbi vmalle1");
    __asm__ volatile("ic iallu");
    dsb();
    isb();

    uint64_t sctlr = 0;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    sctlr &= ~(1ULL << 1);                          /* A=0: allow unaligned Normal accesses */
    sctlr |= (1ULL << 0) | (1ULL << 2) | (1ULL << 12); /* M=1, C=1, I=1 */
    __asm__ volatile("msr sctlr_el1, %0" :: "r"(sctlr));
    isb();
}
