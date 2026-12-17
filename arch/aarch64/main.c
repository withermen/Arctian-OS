#include "arch.h"

extern uint8_t __kernel_start[];
extern uint8_t __bss_start[];
extern uint8_t __bss_end[];
extern uint8_t __kernel_end[];
extern uint8_t __heap_start[];
extern uint8_t __heap_end[];

static uint64_t g_dtb_ptr = 0;

void arm64_exception_handler(uint64_t esr, uint64_t elr, uint64_t far, uint64_t vec_id) {
    uart_printf("\n[EXC] vec=%lu ESR_EL1=0x%016lx ELR_EL1=0x%016lx FAR_EL1=0x%016lx\n",
                vec_id, esr, elr, far);
    while (1) {
        wfe();
    }
}

static void rpi4_reboot(void) {
    rpi4_printf("[rpi4] Triggering BCM2711 PM watchdog reset...\n");
    msleep(50);
    /* PM_PASSWORD (0x5A000000) | timeout ticks */
    mmio_write32(BCM2711_PM_WDOG, 0x5A00000AU);
    uint32_t rstc = mmio_read32(BCM2711_PM_RSTC);
    rstc = (rstc & ~0x00000030U) | 0x5A000020U; /* FULL RESET */
    mmio_write32(BCM2711_PM_RSTC, rstc);
    while (1) {
        wfe();
    }
}

static void print_mac(uint32_t mac0, uint32_t mac1) {
    rpi4_printf("%02x:%02x:%02x:%02x:%02x:%02x",
                (mac0 >> 24) & 0xFFU, (mac0 >> 16) & 0xFFU,
                (mac0 >> 8)  & 0xFFU,  mac0        & 0xFFU,
                (mac1 >> 8)  & 0xFFU,  mac1        & 0xFFU);
}

static void cmd_info(void) {
    uint64_t midr = 0, mpidr = 0, cur_el = 0;
    __asm__ volatile("mrs %0, midr_el1" : "=r"(midr));
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(cur_el));

    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    const fdt_info_t *fi = fdt_get_info();
    rpi4_printf("Arctian OS 1.5.0 (%s AArch64)\n", fdt_board_display_name(fi->board));
    rpi4_printf("  CurrentEL : EL%lu  MIDR=0x%08lx  MPIDR=0x%08lx\n",
                (cur_el >> 2) & 3ULL, midr & 0xFFFFFFFFULL, mpidr & 0xFFFFFFFFULL);
    rpi4_printf("  Board     : %s  Rev=0x%08x  DTB=0x%016lx (%s)\n",
                fi->board_name, hi->board_rev, g_dtb_ptr,
                fi->valid ? "FDT v17" : "fallback");
    rpi4_printf("  Model     : %s\n", fi->model[0] ? fi->model : "n/a");
    if (fi->has_mem && fi->mem_size > 0ULL) {
        rpi4_printf("  FDT Mem   : base=0x%lx  size=0x%lx (%lu MB)\n",
                    fi->mem_base, fi->mem_size, fi->mem_size / (1024ULL * 1024ULL));
    }
    if (fi->bootargs[0] != '\0') {
        rpi4_printf("  Bootargs  : %s\n", fi->bootargs);
    }
    rpi4_printf("  Timer     : %lu Hz  Uptime=%lu ms\n",
                timer_freq(), timer_uptime_ms());
    rpi4_printf("  GIC-400   : IIDR=0x%08x  TYPER=0x%08x (%u IRQs)\n",
                gic_get_iidr(), gic_get_typer(), gic_get_num_irqs());
}

static void cmd_hdmi(void) {
    const mobile_fb_info_t *mf = mobile_fb_info();
    if (mf && mf->ready) {
        rpi4_printf("[simplefb] ready=%d  %ux%u  bpp=%u  stride=%u  fmt=%s\n",
                    mf->ready, mf->width, mf->height, mf->bpp, mf->stride, mf->format);
        rpi4_printf("[simplefb] fb_phys=0x%08lx  fb_size=%lu bytes\n",
                    mf->fb_phys, mf->fb_size);
        return;
    }
    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    rpi4_printf("[hdmi] ready=%d  %ux%u  bpp=%u  pitch=%u\n",
                hi->ready, hi->width, hi->height, hi->depth, hi->pitch);
    rpi4_printf("[hdmi] fb_phys=0x%08lx  fb_size=%u bytes\n",
                hi->fb_phys, hi->fb_size);
    rpi4_printf("[hdmi] EDID ok=%u hdr=%u mfr=%s\n",
                hi->edid_ok, hi->edid_valid_hdr, hi->edid_mfr);
}

static void cmd_net(void) {
    const rpi4_hw_info_t *hw = hw_probe_get_info();
    if (genet_rpi4_present()) {
        uint8_t mac[6];
        genet_rpi4_get_mac(mac);
        rpi4_printf("[net] GENET v5 @ 0x%08lx: link=%s MAC=%02x:%02x:%02x:%02x:%02x:%02x\n",
                    BCM2711_GENET_BASE,
                    genet_rpi4_link_up() ? "UP" : "DOWN",
                    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    } else if (hw->genet_ok) {
        rpi4_printf("[net] GENET v5 @ 0x%08lx: SYS_REV=0x%08x  MAC=",
                    BCM2711_GENET_BASE, hw->genet_rev);
        print_mac(hw->genet_mac_hi, hw->genet_mac_lo);
        rpi4_printf("\n");
    } else {
        rpi4_printf("[net] GENET v5 @ 0x%08lx: unmapped/offline (QEMU)\n",
                    BCM2711_GENET_BASE);
    }

    brcm_wifi_status_t wst;
    if (brcm_wifi_status(&wst) == 0 && wst.hw_present) {
        rpi4_printf("[net] SDIO BCM%04x rev%u @ 0x%08lx: fw=%s state=%d ch=%u (%u MHz)\n",
                    wst.chip_id, wst.chip_rev, BCM2711_SDIO_BASE,
                    wst.fw_loaded ? "loaded" : "pending",
                    wst.state, wst.channel, wst.freq_mhz);
    } else if (hw->sdio_ok) {
        rpi4_printf("[net] SDIO (BCM43455 Wi-Fi) @ 0x%08lx: VER=0x%08x  PRESENT=0x%08x  CAPS=0x%08x\n",
                    BCM2711_SDIO_BASE, hw->sdio_ver, hw->sdio_present, hw->sdio_caps0);
    } else {
        rpi4_printf("[net] SDIO (BCM43455 Wi-Fi) @ 0x%08lx: unmapped/offline\n",
                    BCM2711_SDIO_BASE);
    }
}

static void cmd_usb(void) {
    const rpi4_hw_info_t *hw = hw_probe_get_info();
    if (hw->pcie_ok) {
        uint32_t vid = hw->pcie_id & 0xFFFFU;
        uint32_t did = (hw->pcie_id >> 16) & 0xFFFFU;
        rpi4_printf("[usb] PCIe RC (VL805 xHCI) @ 0x%08lx: VID=0x%04x DID=0x%04x REV=0x%08x STATUS=0x%08x\n",
                    BCM2711_PCIE_RC_BASE, vid, did, hw->pcie_rev, hw->pcie_status);
    } else {
        rpi4_printf("[usb] PCIe RC (VL805 xHCI) @ 0x%08lx: unmapped/offline (QEMU)\n",
                    BCM2711_PCIE_RC_BASE);
    }
    if (hw->emmc2_ok) {
        rpi4_printf("[emmc2] SDHCI @ 0x%08lx: VER=0x%08x  PRESENT=0x%08x  CAPS=0x%08x\n",
                    BCM2711_EMMC2_BASE, hw->emmc2_ver, hw->emmc2_present, hw->emmc2_caps0);
    } else {
        rpi4_printf("[emmc2] SDHCI @ 0x%08lx: unmapped/offline\n",
                    BCM2711_EMMC2_BASE);
    }
}

static void cmd_mem(void) {
    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    const mobile_fb_info_t *mf = mobile_fb_info();
    const fdt_info_t *fi = fdt_get_info();
    if (hi->arm_mem_size > 0U) {
        rpi4_printf("[mem] ARM Memory : base=0x%08x  size=0x%08x (%u MB)\n",
                    hi->arm_mem_base, hi->arm_mem_size, hi->arm_mem_size / (1024U * 1024U));
    } else if (fi && fi->has_mem && fi->mem_size > 0ULL) {
        rpi4_printf("[mem] FDT Memory : base=0x%08lx  size=0x%08lx (%lu MB)\n",
                    fi->mem_base, fi->mem_size, fi->mem_size / (1024ULL * 1024ULL));
    }
    rpi4_printf("[mem] Kernel     : %p .. %p (BSS %p .. %p)\n",
                (void *)__kernel_start, (void *)__kernel_end,
                (void *)__bss_start, (void *)__bss_end);
    if (mf && mf->ready) {
        rpi4_printf("[mem] Framebuffer: 0x%08lx .. 0x%08lx (%lu KB)\n",
                    mf->fb_phys, mf->fb_phys + mf->fb_size, mf->fb_size / 1024ULL);
    } else if (hi->ready) {
        rpi4_printf("[mem] Framebuffer: 0x%08lx .. 0x%08lx (%u KB)\n",
                    hi->fb_phys, hi->fb_phys + hi->fb_size, hi->fb_size / 1024U);
    }
}

static void cmd_wlf(const char *arg) {
    while (*arg == ' ') arg++;
    if (!*arg) {
        rpi4_printf("Usage: wlf <path.wlf> (e.g. wlf /apps/rpi_diag.wlf)\n");
        return;
    }
    int rc = arm64_wlf_run_path(arg);
    rpi4_printf("[wlf] '%s' -> exit=%d\n", arg, rc);
}

static void cmd_help(void) {
    rpi4_printf("Commands: help, info, hdmi, net, usb, mem, wlf <path>, reboot\n");
}

static void run_shell(void) {
    char line[128];
    size_t len = 0;
#ifdef ARCTIAN_MOBILE_BUILD
    const char *prompt = "arctian-mobile> ";
#else
    const fdt_info_t *fi = fdt_get_info();
    const char *prompt = (fi->board == BOARD_MOBILE_ARM64) ? "arctian-mobile> " : "arctian-rpi4> ";
#endif

    rpi4_printf("\n%s", prompt);
    while (1) {
        char c = uart_getc();
        if (c == '\r' || c == '\n') {
            rpi4_printf("\n");
            line[len] = '\0';

            if (len > 0) {
                if (kstrcmp(line, "help") == 0) {
                    cmd_help();
                } else if (kstrcmp(line, "info") == 0) {
                    cmd_info();
                } else if (kstrcmp(line, "hdmi") == 0) {
                    cmd_hdmi();
                } else if (kstrcmp(line, "net") == 0) {
                    cmd_net();
                } else if (kstrcmp(line, "usb") == 0) {
                    cmd_usb();
                } else if (kstrcmp(line, "mem") == 0) {
                    cmd_mem();
                } else if (kstrncmp(line, "wlf", 3) == 0 && (line[3] == '\0' || line[3] == ' ')) {
                    cmd_wlf(line + 3);
                } else if (kstrcmp(line, "reboot") == 0) {
                    rpi4_reboot();
                } else {
                    rpi4_printf("Unknown command: '%s' (type 'help')\n", line);
                }
            }
            len = 0;
            rpi4_printf("%s", prompt);
        } else if (c == '\b' || c == 0x7F) {
            if (len > 0) {
                len--;
                uart_puts("\b \b");
                hdmi_putc('\b');
                mobile_fb_putc('\b');
            }
        } else if (c >= 0x20 && c <= 0x7E) {
            if (len + 1 < sizeof(line)) {
                line[len++] = c;
                uart_putc(c);
                hdmi_putc(c);
                mobile_fb_putc(c);
            }
        }
    }
}

static void log_fdt_summary(int to_display) {
    const fdt_info_t *fi = fdt_get_info();
    if (to_display) {
        const mobile_fb_info_t *mf = mobile_fb_info();
        if (mf && mf->ready) {
            mobile_fb_printf("[fdt] board=%s (%s) model=%s mem=",
                             fi->board_name, fdt_board_display_name(fi->board),
                             fi->model[0] ? fi->model : "n/a");
            if (fi->has_mem && fi->mem_size > 0ULL) {
                mobile_fb_printf("0x%lx+0x%lx(%luMB)",
                                 fi->mem_base, fi->mem_size, fi->mem_size / (1024ULL * 1024ULL));
            } else {
                mobile_fb_printf("n/a");
            }
            mobile_fb_printf(" uart0=0x%lx gicd=0x%lx\n", fi->uart0_base, fi->gicd_base);
        } else {
            hdmi_printf("[fdt] board=%s (%s) model=%s mem=",
                        fi->board_name, fdt_board_display_name(fi->board),
                        fi->model[0] ? fi->model : "n/a");
            if (fi->has_mem && fi->mem_size > 0ULL) {
                hdmi_printf("0x%lx+0x%lx(%luMB)",
                            fi->mem_base, fi->mem_size, fi->mem_size / (1024ULL * 1024ULL));
            } else {
                hdmi_printf("n/a");
            }
            hdmi_printf(" uart0=0x%lx gicd=0x%lx\n", fi->uart0_base, fi->gicd_base);
        }
    } else {
        uart_printf("[fdt] board=%s (%s) model=%s mem=",
                    fi->board_name, fdt_board_display_name(fi->board),
                    fi->model[0] ? fi->model : "n/a");
        if (fi->has_mem && fi->mem_size > 0ULL) {
            uart_printf("0x%lx+0x%lx(%luMB)",
                        fi->mem_base, fi->mem_size, fi->mem_size / (1024ULL * 1024ULL));
        } else {
            uart_printf("n/a");
        }
        uart_printf(" uart0=0x%lx gicd=0x%lx\n", fi->uart0_base, fi->gicd_base);
        if (fi->bootargs[0] != '\0') {
            uart_printf("[fdt] bootargs=%s\n", fi->bootargs);
        }
    }
}

void arm64_kmain(uint64_t dtb_ptr) {
    g_dtb_ptr = dtb_ptr;

    fdt_init(dtb_ptr);
    uart_init();
    mmu_init();

    const fdt_info_t *fi = fdt_get_info();
#ifdef ARCTIAN_MOBILE_BUILD
    const int is_mobile_build = 1;
#else
    const int is_mobile_build = 0;
#endif
    const int is_mobile_board = (fi->board == BOARD_MOBILE_ARM64);
    const int is_mobile       = is_mobile_build || is_mobile_board;
    const char *tag           = is_mobile ? "mobile" : "rpi4";

    uart_printf("\n[%s] Arctian OS 1.5.0 (%s AArch64) booting...\n",
                tag, fdt_board_display_name(fi->board));
    uart_printf("[%s] DTB pointer: 0x%016lx (%s)\n",
                tag, dtb_ptr, fi->valid ? "valid FDT" : "fallback");
    log_fdt_summary(0);
    uart_printf("[mmu] 1:1 identity MMU enabled (RAM WB + FB NC + MMIO Device)\n");

    int hdmi_ok = 0;
    int mfb_ok  = 0;
    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    const mobile_fb_info_t *mf = mobile_fb_info();

    if (is_mobile && fi->has_simplefb) {
        mfb_ok = mobile_fb_init();
        mf = mobile_fb_info();
        if (mfb_ok) {
            mobile_fb_printf("[%s] Arctian OS 1.5.0 (%s AArch64) booting...\n",
                             tag, fdt_board_display_name(fi->board));
            mobile_fb_printf("[%s] DTB pointer: 0x%016lx (%s)\n",
                             tag, dtb_ptr, fi->valid ? "valid FDT" : "fallback");
            log_fdt_summary(1);
            rpi4_printf("[simplefb] %ux%u %ubpp stride=%u fmt=%s fb_phys=0x%08lx\n",
                        mf->width, mf->height, mf->bpp, mf->stride,
                        mf->format, mf->fb_phys);
        } else {
            uart_printf("[simplefb] Framebuffer init failed (headless mode)\n");
        }
    }

    if (is_mobile && !mfb_ok) {
        int can_rpi4_hdmi = (fi->board == BOARD_RPI4) ||
                            (fi->board == BOARD_GENERIC_ARM64 && !fi->valid && fi->mbox_base != 0ULL);
        if (can_rpi4_hdmi) {
            hdmi_ok = hdmi_init_mode(720U, 1280U);
            if (!hdmi_ok) {
                hdmi_ok = hdmi_init_mode(540U, 960U);
            }
            hi = hdmi_get_info();
            if (hdmi_ok) {
                hdmi_printf("[%s] Arctian OS 1.5.0 (%s AArch64) booting...\n",
                            tag, fdt_board_display_name(fi->board));
                hdmi_printf("[%s] DTB pointer: 0x%016lx (%s)\n",
                            tag, dtb_ptr, fi->valid ? "valid FDT" : "fallback");
                log_fdt_summary(1);
                rpi4_printf("[hdmi-mobile] %ux%u %ubpp pitch=%u fb_phys=0x%08lx edid=%s\n",
                            hi->width, hi->height, hi->depth, hi->pitch,
                            hi->fb_phys, hi->edid_valid_hdr ? hi->edid_mfr : "none");
            } else {
                uart_printf("[mobile] No simple-framebuffer and HDMI fallback failed (headless mode)\n");
            }
        } else {
            uart_printf("[mobile] No simple-framebuffer node in FDT (headless mode)\n");
        }
    } else if (!is_mobile) {
        hdmi_ok = hdmi_init();
        hi = hdmi_get_info();
        if (hdmi_ok) {
            hdmi_printf("[rpi4] Arctian OS 1.5.0 (%s AArch64) booting...\n",
                        fdt_board_display_name(fi->board));
            hdmi_printf("[rpi4] DTB pointer: 0x%016lx (%s)\n",
                        dtb_ptr, fi->valid ? "valid FDT" : "fallback");
            log_fdt_summary(1);
            rpi4_printf("[hdmi] %ux%u %ubpp pitch=%u fb_phys=0x%08lx edid=%s\n",
                        hi->width, hi->height, hi->depth, hi->pitch,
                        hi->fb_phys, hi->edid_valid_hdr ? hi->edid_mfr : "none");
        } else {
            uart_printf("[hdmi] Mailbox framebuffer init failed (headless mode)\n");
        }
    }

    timer_init();
    rpi4_printf("[timer] ARM Generic Timer @ %lu Hz\n", timer_freq());

    gic_init();
    rpi4_printf("[gic] GIC-400 initialized (IIDR=0x%08x, %u IRQs)\n",
                gic_get_iidr(), gic_get_num_irqs());

    if (!is_mobile) {
        hw_probe_all();
        const rpi4_hw_info_t *hw = hw_probe_get_info();
        rpi4_printf("[probe] GENET=%s(0x%08x) PCIe=%s(0x%08x) EMMC2=%s(0x%08x) SDIO=%s(0x%08x)\n",
                    hw->genet_ok ? "ok" : "n/a", hw->genet_rev,
                    hw->pcie_ok  ? "ok" : "n/a", hw->pcie_id,
                    hw->emmc2_ok ? "ok" : "n/a", hw->emmc2_ver,
                    hw->sdio_ok  ? "ok" : "n/a", hw->sdio_ver);

        xhci_rpi4_init();
        genet_rpi4_init();
        brcm_wifi_init();
    } else {
        mobile_touch_init();
        rpi4_printf("[mobile] Touch ring buffer initialized; skipped RPi4 VL805/GENET/BCM43455 init\n");
    }

    cmd_info();
    cmd_mem();

    void *asi = asi_arm64_init();
    el0_posix_selftest();

    int has_fb = (mfb_ok && mf && mf->ready && mf->fb_phys != 0ULL) ||
                 (hdmi_ok && hi && hi->ready && hi->fb_phys != 0ULL);
    if (has_fb) {
        uart_printf("[desktop] Launching Arctian OS LVGL Liquid Glass Desktop...\n");
        desktop_main(asi);
        uart_printf("[desktop] desktop_main returned unexpectedly; falling back to shell\n");
    } else {
        uart_printf("[desktop] No framebuffer; starting serial shell\n");
    }

    cmd_help();
    run_shell();
}
