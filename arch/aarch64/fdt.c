#include "arch.h"

#define FDT_BEGIN_NODE  0x00000001U
#define FDT_END_NODE    0x00000002U
#define FDT_PROP        0x00000003U
#define FDT_NOP         0x00000004U
#define FDT_END         0x00000009U

#define FDT_HEADER_SIZE 40U
#define FDT_MAX_DEPTH   16

typedef struct {
    char     name[48];
    uint32_t addr_cells;
    uint32_t size_cells;
    uint32_t compat_off;
    uint32_t compat_len;
    uint32_t reg_off;
    uint32_t reg_len;
    uint32_t ranges_off;
    uint32_t ranges_len;
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t fb_stride;
    uint32_t fb_format_off;
    uint32_t fb_format_len;
    int      has_ranges;
    int      disabled;
    int      is_memory_type;
    int      finalized;
} fdt_node_state_t;

static const arm64_board_defaults_t g_board_table[] = {
    {
        .board        = BOARD_RPI4,
        .board_name   = "rpi4",
        .display_name = "Raspberry Pi 4 (BCM2711)",
        .periph_base  = 0xFE000000ULL,
        .uart0_base   = 0xFE201000ULL,
        .gicd_base    = 0xFF841000ULL,
        .gicc_base    = 0xFF842000ULL,
        .mbox_base    = 0xFE00B880ULL
    },
    {
        .board        = BOARD_RPI3,
        .board_name   = "rpi3",
        .display_name = "Raspberry Pi 3 (BCM2837)",
        .periph_base  = 0x3F000000ULL,
        .uart0_base   = 0x3F201000ULL,
        .gicd_base    = 0x00000000ULL,
        .gicc_base    = 0x00000000ULL,
        .mbox_base    = 0x3F00B880ULL
    },
    {
        .board        = BOARD_RPI5,
        .board_name   = "rpi5",
        .display_name = "Raspberry Pi 5 (BCM2712)",
        .periph_base  = 0x107C000000ULL,
        .uart0_base   = 0x107D001000ULL,
        .gicd_base    = 0x107FFF9000ULL,
        .gicc_base    = 0x107FFFA000ULL,
        .mbox_base    = 0x107C013880ULL
    },
    {
        .board        = BOARD_QEMU_VIRT,
        .board_name   = "qemu-virt",
        .display_name = "QEMU virt",
        .periph_base  = 0x08000000ULL,
        .uart0_base   = 0x09000000ULL,
        .gicd_base    = 0x08000000ULL,
        .gicc_base    = 0x08010000ULL,
        .mbox_base    = 0x00000000ULL
    },
    {
        .board        = BOARD_MOBILE_ARM64,
        .board_name   = "mobile-arm64",
        .display_name = "Arctian Mobile (ARM64)",
        .periph_base  = 0x00000000ULL,
        .uart0_base   = 0x00000000ULL,
        .gicd_base    = 0x00000000ULL,
        .gicc_base    = 0x00000000ULL,
        .mbox_base    = 0x00000000ULL
    },
    {
        .board        = BOARD_GENERIC_ARM64,
        .board_name   = "generic-arm64",
        .display_name = "Generic ARM64",
        .periph_base  = 0xFE000000ULL,
        .uart0_base   = 0xFE201000ULL,
        .gicd_base    = 0xFF841000ULL,
        .gicc_base    = 0xFF842000ULL,
        .mbox_base    = 0xFE00B880ULL
    }
};

static fdt_info_t g_fdt;
static int        g_fdt_initialized = 0;

static inline uint32_t fdt_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           (uint32_t)p[3];
}

static uint64_t fdt_read_cells(const uint8_t *p, uint32_t cells) {
    uint64_t val = 0ULL;
    for (uint32_t i = 0U; i < cells; i++) {
        val = (val << 32) | (uint64_t)fdt_be32(p + i * 4U);
    }
    return val;
}

static void fdt_copy_str(char *dst, size_t cap, const uint8_t *src, uint32_t max_len) {
    if (!dst || cap == 0U) {
        return;
    }
    size_t i = 0U;
    while (i + 1U < cap && i < (size_t)max_len && src[i] != '\0') {
        dst[i] = (char)src[i];
        i++;
    }
    dst[i] = '\0';
}

static void fdt_copy_strlist(char *dst, size_t cap, const uint8_t *src, uint32_t len) {
    if (!dst || cap == 0U) {
        return;
    }
    size_t out = 0U;
    uint32_t i = 0U;
    while (i < len && out + 1U < cap) {
        if (src[i] == '\0') {
            if (i + 1U < len && src[i + 1U] != '\0' && out + 3U < cap) {
                dst[out++] = ',';
                dst[out++] = ' ';
            }
            i++;
            continue;
        }
        dst[out++] = (char)src[i++];
    }
    dst[out] = '\0';
}

static int fdt_prop_streq(const uint8_t *val, uint32_t len, const char *s) {
    size_t slen = kstrlen(s);
    if (len < (uint32_t)(slen + 1U)) {
        return 0;
    }
    for (size_t i = 0U; i < slen; i++) {
        if ((char)val[i] != s[i]) {
            return 0;
        }
    }
    return val[slen] == '\0';
}

static int fdt_strlist_match(const char *list, size_t len, const char *target, int prefix_ok) {
    size_t tlen = kstrlen(target);
    size_t pos = 0U;
    while (pos < len) {
        size_t end = pos;
        while (end < len && list[end] != '\0') {
            end++;
        }
        size_t item_len = end - pos;
        if (item_len > 0U) {
            if (!prefix_ok) {
                if (item_len == tlen && kstrncmp(list + pos, target, tlen) == 0) {
                    return 1;
                }
            } else {
                if (item_len >= tlen && kstrncmp(list + pos, target, tlen) == 0) {
                    return 1;
                }
            }
        }
        pos = end + 1U;
    }
    return 0;
}

const arm64_board_defaults_t *fdt_board_defaults(arm64_board_id_t board) {
    size_t count = sizeof(g_board_table) / sizeof(g_board_table[0]);
    for (size_t i = 0U; i < count; i++) {
        if (g_board_table[i].board == board) {
            return &g_board_table[i];
        }
    }
    return &g_board_table[count - 1U];
}

const char *fdt_board_name(arm64_board_id_t board) {
    return fdt_board_defaults(board)->board_name;
}

const char *fdt_board_display_name(arm64_board_id_t board) {
    return fdt_board_defaults(board)->display_name;
}

arm64_board_id_t fdt_classify_board(const char *compat, size_t len) {
    if (!compat) {
        return BOARD_GENERIC_ARM64;
    }
    if (len == 0U) {
        len = kstrlen(compat) + 1U;
    }
    if (fdt_strlist_match(compat, len, "raspberrypi,5-model-b", 0) ||
        fdt_strlist_match(compat, len, "brcm,bcm2712", 0) ||
        fdt_strlist_match(compat, len, "raspberrypi,5", 1)) {
        return BOARD_RPI5;
    }
    if (fdt_strlist_match(compat, len, "raspberrypi,4-model-b", 0) ||
        fdt_strlist_match(compat, len, "brcm,bcm2711", 0) ||
        fdt_strlist_match(compat, len, "raspberrypi,4", 1)) {
        return BOARD_RPI4;
    }
    if (fdt_strlist_match(compat, len, "raspberrypi,3-model-b", 0) ||
        fdt_strlist_match(compat, len, "raspberrypi,3-model-b-plus", 0) ||
        fdt_strlist_match(compat, len, "brcm,bcm2837", 0) ||
        fdt_strlist_match(compat, len, "raspberrypi,3", 1)) {
        return BOARD_RPI3;
    }
    if (fdt_strlist_match(compat, len, "linux,dummy-virt", 0)) {
        return BOARD_QEMU_VIRT;
    }
    if (fdt_strlist_match(compat, len, "qcom,", 1) ||
        fdt_strlist_match(compat, len, "mediatek,", 1) ||
        fdt_strlist_match(compat, len, "samsung,", 1) ||
        fdt_strlist_match(compat, len, "exynos", 1) ||
        fdt_strlist_match(compat, len, "sprd,", 1) ||
        fdt_strlist_match(compat, len, "google,", 1)) {
        return BOARD_MOBILE_ARM64;
    }
    return BOARD_GENERIC_ARM64;
}

static uint64_t fdt_translate_addr(const uint8_t *blob, const fdt_node_state_t *stack,
                                     int parent_idx, uint64_t addr) {
    for (int p = parent_idx; p >= 1; p--) {
        const fdt_node_state_t *bus = &stack[p];
        const fdt_node_state_t *grand = &stack[p - 1];
        if (!bus->has_ranges || bus->ranges_len == 0U) {
            continue;
        }
        uint32_t c_ac = bus->addr_cells;
        uint32_t p_ac = grand->addr_cells;
        uint32_t c_sc = bus->size_cells;
        if (c_ac == 0U || c_ac > 2U || p_ac == 0U || p_ac > 2U || c_sc > 2U) {
            break;
        }
        uint32_t entry_bytes = (c_ac + p_ac + c_sc) * 4U;
        if (entry_bytes == 0U) {
            break;
        }
        const uint8_t *rp = blob + bus->ranges_off;
        for (uint32_t off = 0U; off + entry_bytes <= bus->ranges_len; off += entry_bytes) {
            uint64_t child_base  = fdt_read_cells(rp + off, c_ac);
            uint64_t parent_base = fdt_read_cells(rp + off + c_ac * 4U, p_ac);
            uint64_t range_size  = (c_sc > 0U) ? fdt_read_cells(rp + off + (c_ac + p_ac) * 4U, c_sc) : 0ULL;
            if (range_size > 0ULL && addr >= child_base && (addr - child_base) < range_size) {
                addr = parent_base + (addr - child_base);
                break;
            }
        }
    }
    return addr;
}

static void fdt_finalize_node(const uint8_t *blob, fdt_node_state_t *stack, int idx) {
    fdt_node_state_t *n = &stack[idx];
    if (n->finalized) {
        return;
    }
    n->finalized = 1;

    if (idx == 0 || n->disabled || n->reg_len == 0U) {
        return;
    }

    const fdt_node_state_t *parent = &stack[idx - 1];
    uint32_t ac = parent->addr_cells;
    uint32_t sc = parent->size_cells;
    if (ac == 0U || ac > 2U || sc > 2U) {
        return;
    }
    uint32_t entry_bytes = (ac + sc) * 4U;
    if (entry_bytes == 0U || n->reg_len < entry_bytes) {
        return;
    }
    const uint8_t *reg = blob + n->reg_off;

    /* /memory or /memory@... or device_type="memory" */
    if (idx == 1 && (kstrcmp(n->name, "memory") == 0 ||
                     kstrncmp(n->name, "memory@", 7) == 0 ||
                     n->is_memory_type)) {
        if (sc >= 1U) {
            for (uint32_t off = 0U; off + entry_bytes <= n->reg_len; off += entry_bytes) {
                uint64_t base = fdt_read_cells(reg + off, ac);
                uint64_t sz   = fdt_read_cells(reg + off + ac * 4U, sc);
                if (sz > 0ULL) {
                    if (!g_fdt.has_mem) {
                        g_fdt.mem_base = base;
                        g_fdt.mem_size = sz;
                        g_fdt.has_mem  = 1;
                    } else {
                        g_fdt.mem_size += sz;
                    }
                }
            }
        }
        return;
    }

    if (n->compat_len == 0U) {
        return;
    }
    const char *compat = (const char *)(blob + n->compat_off);

    /* First enabled PL011 UART */
    if (!g_fdt.has_uart0 && fdt_strlist_match(compat, n->compat_len, "arm,pl011", 0)) {
        uint64_t raw = fdt_read_cells(reg, ac);
        g_fdt.uart0_base = fdt_translate_addr(blob, stack, idx - 1, raw);
        g_fdt.has_uart0  = 1;
        return;
    }

    /* GIC-400 or Cortex-A15 GIC (GICD, GICC) */
    if (!g_fdt.has_gic &&
        (fdt_strlist_match(compat, n->compat_len, "arm,gic-400", 0) ||
         fdt_strlist_match(compat, n->compat_len, "arm,cortex-a15-gic", 0))) {
        uint64_t gicd_raw = fdt_read_cells(reg, ac);
        g_fdt.gicd_base = fdt_translate_addr(blob, stack, idx - 1, gicd_raw);
        if (n->reg_len >= 2U * entry_bytes) {
            uint64_t gicc_raw = fdt_read_cells(reg + entry_bytes, ac);
            g_fdt.gicc_base = fdt_translate_addr(blob, stack, idx - 1, gicc_raw);
        }
        g_fdt.has_gic = 1;
        return;
    }

    /* simple-framebuffer node (typically /chosen/framebuffer@...) */
    if (!g_fdt.has_simplefb &&
        fdt_strlist_match(compat, n->compat_len, "simple-framebuffer", 0)) {
        uint64_t fb_raw = fdt_read_cells(reg, ac);
        uint64_t fb_sz  = (sc > 0U) ? fdt_read_cells(reg + ac * 4U, sc) : 0ULL;
        uint64_t fb_pa  = fdt_translate_addr(blob, stack, idx - 1, fb_raw);
        if (fb_pa != 0ULL && n->fb_width > 0U && n->fb_height > 0U) {
            g_fdt.fb_base   = fb_pa;
            g_fdt.fb_size   = fb_sz;
            g_fdt.fb_width  = n->fb_width;
            g_fdt.fb_height = n->fb_height;
            g_fdt.fb_stride = (n->fb_stride > 0U) ? n->fb_stride : (n->fb_width * 4U);
            if (n->fb_format_len > 0U) {
                fdt_copy_str(g_fdt.fb_format, sizeof(g_fdt.fb_format),
                             blob + n->fb_format_off, n->fb_format_len);
            }
            if (g_fdt.fb_size == 0ULL) {
                g_fdt.fb_size = (uint64_t)g_fdt.fb_stride * (uint64_t)g_fdt.fb_height;
            }
            g_fdt.has_simplefb = 1;
        }
    }
}

static void fdt_apply_fallbacks(void) {
    const arm64_board_defaults_t *def = fdt_board_defaults(g_fdt.board);
    fdt_copy_str(g_fdt.board_name, sizeof(g_fdt.board_name),
                 (const uint8_t *)def->board_name, (uint32_t)kstrlen(def->board_name));
    g_fdt.periph_base = def->periph_base;
    g_fdt.mbox_base   = def->mbox_base;

    if (!g_fdt.has_uart0 || g_fdt.uart0_base == 0ULL) {
        g_fdt.uart0_base = def->uart0_base;
    }
    if (!g_fdt.has_gic || g_fdt.gicd_base == 0ULL) {
        g_fdt.gicd_base = def->gicd_base;
    }
    if (!g_fdt.has_gic || g_fdt.gicc_base == 0ULL) {
        g_fdt.gicc_base = def->gicc_base;
    }
    if (!g_fdt.valid && g_fdt.model[0] == '\0') {
        const char *fallback_model = "Generic ARM64 (no DTB)";
        fdt_copy_str(g_fdt.model, sizeof(g_fdt.model),
                     (const uint8_t *)fallback_model, (uint32_t)kstrlen(fallback_model));
    }
}

static int fdt_parse_blob(uint64_t dtb_ptr) {
    if (dtb_ptr == 0ULL || (dtb_ptr & 3ULL) != 0ULL) {
        return 0;
    }

    uint32_t magic_raw = 0U, total_raw = 0U;
    if (!arch_safe_read32((uintptr_t)dtb_ptr, &magic_raw) ||
        !arch_safe_read32((uintptr_t)(dtb_ptr + 4ULL), &total_raw)) {
        return 0;
    }

    const uint8_t *blob = (const uint8_t *)(uintptr_t)dtb_ptr;
    uint32_t magic     = fdt_be32(blob + 0U);
    uint32_t totalsize = fdt_be32(blob + 4U);
    if (magic != FDT_MAGIC || totalsize < FDT_HEADER_SIZE || totalsize > FDT_MAX_TOTALSIZE) {
        return 0;
    }

    /* Probe tail of FDT blob to ensure full range is mapped and readable */
    uint32_t tail_word = 0U;
    if (!arch_safe_read32((uintptr_t)(dtb_ptr + ((totalsize - 4U) & ~3U)), &tail_word)) {
        return 0;
    }

    uint32_t off_struct   = fdt_be32(blob + 8U);
    uint32_t off_strings  = fdt_be32(blob + 12U);
    uint32_t version      = fdt_be32(blob + 20U);
    uint32_t last_comp    = fdt_be32(blob + 24U);
    uint32_t size_strings = fdt_be32(blob + 32U);
    uint32_t size_struct  = fdt_be32(blob + 36U);

    if (version < FDT_VERSION_MIN || last_comp > FDT_VERSION_MIN) {
        return 0;
    }
    if (off_struct < FDT_HEADER_SIZE || off_struct >= totalsize || (off_struct & 3U) != 0U) {
        return 0;
    }
    if (off_strings < FDT_HEADER_SIZE || off_strings >= totalsize) {
        return 0;
    }
    if (size_struct < 4U || size_struct > (totalsize - off_struct)) {
        return 0;
    }
    if (size_strings > (totalsize - off_strings)) {
        return 0;
    }

    uint32_t struct_end  = off_struct + size_struct;
    uint32_t strings_end = off_strings + size_strings;

    g_fdt.totalsize = totalsize;
    g_fdt.version   = version;

    fdt_node_state_t stack[FDT_MAX_DEPTH];
    kmemset(stack, 0, sizeof(stack));
    int depth = 0;
    int overflow_depth = 0;

    uint32_t pos = off_struct;
    while (pos + 4U <= struct_end) {
        uint32_t tok = fdt_be32(blob + pos);
        pos += 4U;

        if (tok == FDT_BEGIN_NODE) {
            uint32_t name_start = pos;
            while (pos < struct_end && blob[pos] != '\0') {
                pos++;
            }
            if (pos >= struct_end) {
                return 0;
            }
            uint32_t name_len = pos - name_start;
            pos++; /* consume NUL */
            pos = (pos + 3U) & ~3U;
            if (pos > struct_end) {
                return 0;
            }

            if (depth > 0 && overflow_depth == 0) {
                fdt_finalize_node(blob, stack, depth - 1);
            }

            if (depth < FDT_MAX_DEPTH && overflow_depth == 0) {
                fdt_node_state_t *n = &stack[depth];
                kmemset(n, 0, sizeof(*n));
                fdt_copy_str(n->name, sizeof(n->name), blob + name_start, name_len);
                n->addr_cells = 2U;
                n->size_cells = 1U;
                depth++;
            } else {
                overflow_depth++;
            }
        } else if (tok == FDT_END_NODE) {
            if (overflow_depth > 0) {
                overflow_depth--;
            } else if (depth > 0) {
                fdt_finalize_node(blob, stack, depth - 1);
                depth--;
            } else {
                return 0;
            }
        } else if (tok == FDT_PROP) {
            if (struct_end - pos < 8U) {
                return 0;
            }
            uint32_t plen    = fdt_be32(blob + pos);
            uint32_t nameoff = fdt_be32(blob + pos + 4U);
            pos += 8U;

            if (plen > (struct_end - pos)) {
                return 0;
            }
            uint32_t padded = (plen + 3U) & ~3U;
            if (padded < plen || padded > (struct_end - pos)) {
                return 0;
            }
            if (nameoff >= size_strings) {
                return 0;
            }

            uint32_t str_pos = off_strings + nameoff;
            uint32_t str_end = str_pos;
            while (str_end < strings_end && blob[str_end] != '\0') {
                str_end++;
            }
            if (str_end >= strings_end) {
                return 0;
            }

            const char *pname = (const char *)(blob + str_pos);
            uint32_t pval_off = pos;
            const uint8_t *pval = blob + pval_off;
            pos += padded;

            if (depth == 0 || overflow_depth > 0) {
                continue;
            }

            int idx = depth - 1;
            fdt_node_state_t *n = &stack[idx];

            if (kstrcmp(pname, "#address-cells") == 0 && plen == 4U) {
                n->addr_cells = fdt_be32(pval);
            } else if (kstrcmp(pname, "#size-cells") == 0 && plen == 4U) {
                n->size_cells = fdt_be32(pval);
            } else if (kstrcmp(pname, "compatible") == 0) {
                n->compat_off = pval_off;
                n->compat_len = plen;
                if (idx == 0) {
                    fdt_copy_strlist(g_fdt.compatible, sizeof(g_fdt.compatible), pval, plen);
                    g_fdt.board = fdt_classify_board((const char *)pval, (size_t)plen);
                }
            } else if (kstrcmp(pname, "model") == 0 && idx == 0) {
                fdt_copy_str(g_fdt.model, sizeof(g_fdt.model), pval, plen);
            } else if (kstrcmp(pname, "bootargs") == 0 && idx == 1 &&
                       (kstrcmp(n->name, "chosen") == 0 || kstrncmp(n->name, "chosen@", 7) == 0)) {
                fdt_copy_str(g_fdt.bootargs, sizeof(g_fdt.bootargs), pval, plen);
            } else if (kstrcmp(pname, "reg") == 0) {
                n->reg_off = pval_off;
                n->reg_len = plen;
            } else if (kstrcmp(pname, "ranges") == 0) {
                n->ranges_off = pval_off;
                n->ranges_len = plen;
                n->has_ranges = 1;
            } else if (kstrcmp(pname, "status") == 0) {
                if (fdt_prop_streq(pval, plen, "disabled")) {
                    n->disabled = 1;
                }
            } else if (kstrcmp(pname, "device_type") == 0) {
                if (fdt_prop_streq(pval, plen, "memory")) {
                    n->is_memory_type = 1;
                }
            } else if (kstrcmp(pname, "width") == 0 && plen == 4U) {
                n->fb_width = fdt_be32(pval);
            } else if (kstrcmp(pname, "height") == 0 && plen == 4U) {
                n->fb_height = fdt_be32(pval);
            } else if (kstrcmp(pname, "stride") == 0 && plen == 4U) {
                n->fb_stride = fdt_be32(pval);
            } else if (kstrcmp(pname, "format") == 0) {
                n->fb_format_off = pval_off;
                n->fb_format_len = plen;
            }
        } else if (tok == FDT_NOP) {
            continue;
        } else if (tok == FDT_END) {
            break;
        } else {
            return 0;
        }
    }

    return 1;
}

int fdt_init(uint64_t dtb_ptr) {
    kmemset(&g_fdt, 0, sizeof(g_fdt));
    g_fdt.dtb_addr = dtb_ptr;
    g_fdt.board    = BOARD_GENERIC_ARM64;

    if (fdt_parse_blob(dtb_ptr)) {
        g_fdt.valid = 1;
    } else {
        /* Clear any partial parse results before applying clean fallbacks */
        kmemset(&g_fdt, 0, sizeof(g_fdt));
        g_fdt.dtb_addr = dtb_ptr;
        g_fdt.board    = BOARD_GENERIC_ARM64;
        g_fdt.valid    = 0;
    }

    fdt_apply_fallbacks();
    g_fdt_initialized = 1;
    return g_fdt.valid;
}

const fdt_info_t *fdt_get_info(void) {
    if (!g_fdt_initialized) {
        fdt_init(0ULL);
    }
    return &g_fdt;
}

uint64_t fdt_get_periph_base(void) {
    return fdt_get_info()->periph_base;
}

uint64_t fdt_get_uart0_base(void) {
    return fdt_get_info()->uart0_base;
}

uint64_t fdt_get_gicd_base(void) {
    return fdt_get_info()->gicd_base;
}

uint64_t fdt_get_gicc_base(void) {
    return fdt_get_info()->gicc_base;
}

uint64_t fdt_get_mbox_base(void) {
    return fdt_get_info()->mbox_base;
}
