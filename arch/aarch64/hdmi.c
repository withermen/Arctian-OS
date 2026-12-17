#include "arch.h"
#include "font8x16.h"

#define MBOX_TAG_GET_BOARD_REV   0x00010002U
#define MBOX_TAG_GET_ARM_MEM     0x00010005U
#define MBOX_TAG_GET_EDID_BLOCK  0x00030020U
#define MBOX_TAG_ALLOC_FB        0x00040001U
#define MBOX_TAG_GET_PITCH       0x00040008U
#define MBOX_TAG_SET_PHYS_WH     0x00048003U
#define MBOX_TAG_SET_VIRT_WH     0x00048004U
#define MBOX_TAG_SET_DEPTH       0x00048005U
#define MBOX_TAG_SET_PIXEL_ORD   0x00048006U
#define MBOX_TAG_SET_VIRT_OFF    0x00048009U

#define HDMI_TARGET_W            1280U
#define HDMI_TARGET_H            720U

#define HDR_HEIGHT               44U
#define CON_PAD_X                16U
#define CON_TOP_Y                54U
#define CON_PAD_BOT              16U
#define GLYPH_W                  8U
#define GLYPH_H                  16U

#define COL_BG                   0x000A0F1AU
#define COL_FG                   0x00E6EEF8U
#define COL_HDR_BG               0x0012243EU
#define COL_HDR_ACCENT           0x00388BFD
#define COL_HDR_TEXT             0x00F0F6FCU

static rpi4_hdmi_info_t g_hdmi;
static uint32_t g_col = 0;
static uint32_t g_row = 0;
static uint32_t g_max_cols = 0;
static uint32_t g_max_rows = 0;

static inline volatile uint32_t *fb_ptr(void) {
    return (volatile uint32_t *)(uintptr_t)g_hdmi.fb_phys;
}

static inline uint32_t fb_stride_u32(void) {
    return g_hdmi.pitch >> 2;
}

static void fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    if (!g_hdmi.ready || !g_hdmi.fb_phys) {
        return;
    }
    if (x >= g_hdmi.width || y >= g_hdmi.height) {
        return;
    }
    if (x + w > g_hdmi.width) {
        w = g_hdmi.width - x;
    }
    if (y + h > g_hdmi.height) {
        h = g_hdmi.height - y;
    }
    volatile uint32_t *fb = fb_ptr();
    uint32_t stride = fb_stride_u32();
    for (uint32_t row = 0; row < h; row++) {
        volatile uint32_t *line = fb + (y + row) * stride + x;
        for (uint32_t col = 0; col < w; col++) {
            line[col] = color;
        }
    }
}

static void draw_glyph_at(uint32_t px, uint32_t py, char c, uint32_t fg, uint32_t bg) {
    if (!g_hdmi.ready || !g_hdmi.fb_phys) {
        return;
    }
    if (px + GLYPH_W > g_hdmi.width || py + GLYPH_H > g_hdmi.height) {
        return;
    }
    unsigned char uc = (unsigned char)c;
    if (uc < 32 || uc > 126) {
        uc = '?';
    }
    const uint8_t *glyph = font8x16_basic[uc - 32];
    volatile uint32_t *fb = fb_ptr();
    uint32_t stride = fb_stride_u32();

    for (uint32_t gy = 0; gy < GLYPH_H; gy++) {
        uint8_t bits = glyph[gy];
        volatile uint32_t *line = fb + (py + gy) * stride + px;
        for (uint32_t gx = 0; gx < GLYPH_W; gx++) {
            line[gx] = (bits & (0x80U >> gx)) ? fg : bg;
        }
    }
}

static void draw_text_at(uint32_t px, uint32_t py, const char *s, uint32_t fg, uint32_t bg) {
    while (s && *s) {
        draw_glyph_at(px, py, *s++, fg, bg);
        px += GLYPH_W;
    }
}

static void query_board_and_memory(void) {
    kmemset((void *)mbox_buf, 0, sizeof(mbox_buf));
    mbox_buf[0]  = 13U * 4U;
    mbox_buf[1]  = 0U;
    mbox_buf[2]  = MBOX_TAG_GET_BOARD_REV;
    mbox_buf[3]  = 4U;
    mbox_buf[4]  = 0U;
    mbox_buf[5]  = 0U;
    mbox_buf[6]  = MBOX_TAG_GET_ARM_MEM;
    mbox_buf[7]  = 8U;
    mbox_buf[8]  = 0U;
    mbox_buf[9]  = 0U;
    mbox_buf[10] = 0U;
    mbox_buf[11] = 0U;
    mbox_buf[12] = 0U;

    if (mbox_call(MBOX_CH_PROP)) {
        g_hdmi.board_rev    = mbox_buf[5];
        g_hdmi.arm_mem_base = mbox_buf[9];
        g_hdmi.arm_mem_size = mbox_buf[10];
    }
}

static void query_edid(void) {
    kmemset((void *)mbox_buf, 0, sizeof(mbox_buf));
    mbox_buf[0] = 40U * 4U;
    mbox_buf[1] = 0U;
    mbox_buf[2] = MBOX_TAG_GET_EDID_BLOCK;
    mbox_buf[3] = 136U;
    mbox_buf[4] = 4U;
    mbox_buf[5] = 0U;   /* EDID block 0 */
    mbox_buf[6] = 0U;   /* status */
    mbox_buf[39] = 0U;

    if (mbox_call(MBOX_CH_PROP) && (mbox_buf[4] & 0x80000000U) && mbox_buf[6] == 0U) {
        const uint8_t *edid = (const uint8_t *)&mbox_buf[7];
        static const uint8_t hdr[8] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        g_hdmi.edid_ok = 1U;
        g_hdmi.edid_valid_hdr = 1U;
        for (int i = 0; i < 8; i++) {
            if (edid[i] != hdr[i]) {
                g_hdmi.edid_valid_hdr = 0U;
                break;
            }
        }
        if (g_hdmi.edid_valid_hdr) {
            uint16_t pnp = ((uint16_t)edid[8] << 8) | edid[9];
            g_hdmi.edid_mfr[0] = (char)('A' - 1 + ((pnp >> 10) & 0x1F));
            g_hdmi.edid_mfr[1] = (char)('A' - 1 + ((pnp >> 5) & 0x1F));
            g_hdmi.edid_mfr[2] = (char)('A' - 1 + (pnp & 0x1F));
            g_hdmi.edid_mfr[3] = '\0';
        }
    }
}

void hdmi_draw_header(void) {
    if (!g_hdmi.ready) {
        return;
    }
    fill_rect(0, 0, g_hdmi.width, HDR_HEIGHT - 2U, COL_HDR_BG);
    fill_rect(0, HDR_HEIGHT - 2U, g_hdmi.width, 2U, COL_HDR_ACCENT);

    const char *left_lbl = (g_hdmi.width >= 600U)
        ? "ARCTIAN OS 1.5.0  |  AArch64"
        : "ARCTIAN AArch64";
    draw_text_at(16U, 14U, left_lbl, COL_HDR_TEXT, COL_HDR_BG);

    char right_lbl[32];
    const char *pfx = "HDMI ";
    uint32_t pos = 0U;
    while (*pfx && pos + 1U < sizeof(right_lbl)) {
        right_lbl[pos++] = *pfx++;
    }
    uint32_t vals[2] = { g_hdmi.width, g_hdmi.height };
    for (int vi = 0; vi < 2; vi++) {
        if (vi == 1 && pos + 1U < sizeof(right_lbl)) {
            right_lbl[pos++] = 'x';
        }
        char num[12];
        int ni = 0;
        uint32_t v = vals[vi];
        if (v == 0U) {
            num[ni++] = '0';
        } else {
            while (v > 0U && ni < (int)sizeof(num)) {
                num[ni++] = (char)('0' + (v % 10U));
                v /= 10U;
            }
        }
        while (ni > 0 && pos + 1U < sizeof(right_lbl)) {
            right_lbl[pos++] = num[--ni];
        }
    }
    right_lbl[pos] = '\0';

    uint32_t lbl_w = pos * GLYPH_W;
    uint32_t left_w = (uint32_t)kstrlen(left_lbl) * GLYPH_W;
    if (g_hdmi.width > left_w + lbl_w + 48U) {
        draw_text_at(g_hdmi.width - lbl_w - 16U, 14U, right_lbl,
                     0x0079C0FFU, COL_HDR_BG);
    }
}

void hdmi_clear(uint32_t color) {
    if (!g_hdmi.ready) {
        return;
    }
    fill_rect(0, 0, g_hdmi.width, g_hdmi.height, color);
    hdmi_draw_header();
    g_col = 0;
    g_row = 0;
}

static void hdmi_scroll_up(void) {
    if (!g_hdmi.ready || g_max_rows <= 1U) {
        return;
    }
    volatile uint32_t *fb = fb_ptr();
    uint32_t stride = fb_stride_u32();
    uint32_t con_h = g_max_rows * GLYPH_H;

    for (uint32_t y = 0; y < con_h - GLYPH_H; y++) {
        volatile uint32_t *dst = fb + (CON_TOP_Y + y) * stride + CON_PAD_X;
        volatile uint32_t *src = fb + (CON_TOP_Y + y + GLYPH_H) * stride + CON_PAD_X;
        uint32_t pixels = g_max_cols * GLYPH_W;
        for (uint32_t x = 0; x < pixels; x++) {
            dst[x] = src[x];
        }
    }
    fill_rect(CON_PAD_X, CON_TOP_Y + (g_max_rows - 1U) * GLYPH_H,
              g_max_cols * GLYPH_W, GLYPH_H, COL_BG);
    g_row = g_max_rows - 1U;
}

void hdmi_putc(char c) {
    if (!g_hdmi.ready) {
        return;
    }
    if (c == '\r') {
        g_col = 0;
        return;
    }
    if (c == '\n') {
        g_col = 0;
        g_row++;
        if (g_row >= g_max_rows) {
            hdmi_scroll_up();
        }
        return;
    }
    if (c == '\b') {
        if (g_col > 0) {
            g_col--;
            draw_glyph_at(CON_PAD_X + g_col * GLYPH_W,
                          CON_TOP_Y + g_row * GLYPH_H, ' ', COL_FG, COL_BG);
        }
        return;
    }
    if (c == '\t') {
        uint32_t spaces = 4U - (g_col & 3U);
        for (uint32_t i = 0; i < spaces; i++) {
            hdmi_putc(' ');
        }
        return;
    }

    draw_glyph_at(CON_PAD_X + g_col * GLYPH_W,
                  CON_TOP_Y + g_row * GLYPH_H, c, COL_FG, COL_BG);
    g_col++;
    if (g_col >= g_max_cols) {
        g_col = 0;
        g_row++;
        if (g_row >= g_max_rows) {
            hdmi_scroll_up();
        }
    }
}

void hdmi_puts(const char *s) {
    while (s && *s) {
        hdmi_putc(*s++);
    }
}

int hdmi_init_mode(uint32_t target_w, uint32_t target_h) {
    if (target_w == 0U) {
        target_w = HDMI_TARGET_W;
    }
    if (target_h == 0U) {
        target_h = HDMI_TARGET_H;
    }

    kmemset(&g_hdmi, 0, sizeof(g_hdmi));
    g_hdmi.edid_mfr[0] = '-';
    g_hdmi.edid_mfr[1] = '\0';

    query_board_and_memory();
    query_edid();

    kmemset((void *)mbox_buf, 0, sizeof(mbox_buf));
    mbox_buf[0]  = 35U * 4U;
    mbox_buf[1]  = 0U;
    mbox_buf[2]  = MBOX_TAG_SET_PHYS_WH;
    mbox_buf[3]  = 8U;
    mbox_buf[4]  = 8U;
    mbox_buf[5]  = target_w;
    mbox_buf[6]  = target_h;
    mbox_buf[7]  = MBOX_TAG_SET_VIRT_WH;
    mbox_buf[8]  = 8U;
    mbox_buf[9]  = 8U;
    mbox_buf[10] = target_w;
    mbox_buf[11] = target_h;
    mbox_buf[12] = MBOX_TAG_SET_VIRT_OFF;
    mbox_buf[13] = 8U;
    mbox_buf[14] = 8U;
    mbox_buf[15] = 0U;
    mbox_buf[16] = 0U;
    mbox_buf[17] = MBOX_TAG_SET_DEPTH;
    mbox_buf[18] = 4U;
    mbox_buf[19] = 4U;
    mbox_buf[20] = 32U;
    mbox_buf[21] = MBOX_TAG_SET_PIXEL_ORD;
    mbox_buf[22] = 4U;
    mbox_buf[23] = 4U;
    mbox_buf[24] = 0U;           /* BGR (little-endian 0x00RRGGBB = XRGB8888) */
    mbox_buf[25] = MBOX_TAG_ALLOC_FB;
    mbox_buf[26] = 8U;
    mbox_buf[27] = 4U;
    mbox_buf[28] = 4096U;        /* alignment */
    mbox_buf[29] = 0U;
    mbox_buf[30] = MBOX_TAG_GET_PITCH;
    mbox_buf[31] = 4U;
    mbox_buf[32] = 0U;
    mbox_buf[33] = 0U;
    mbox_buf[34] = 0U;

    if (!mbox_call(MBOX_CH_PROP)) {
        return 0;
    }

    uint32_t fb_bus = mbox_buf[28];
    uint32_t fb_sz  = mbox_buf[29];
    uint32_t pitch  = mbox_buf[33];
    if (fb_bus == 0U || mbox_buf[20] != 32U || pitch == 0U) {
        return 0;
    }

    g_hdmi.width   = mbox_buf[5];
    g_hdmi.height  = mbox_buf[6];
    g_hdmi.depth   = mbox_buf[20];
    g_hdmi.pitch   = pitch;
    g_hdmi.fb_phys = (uint64_t)(fb_bus & 0x3FFFFFFFU);
    g_hdmi.fb_size = fb_sz;
    g_hdmi.ready   = 1;

    if (g_hdmi.width > CON_PAD_X * 2U) {
        g_max_cols = (g_hdmi.width - CON_PAD_X * 2U) / GLYPH_W;
    } else {
        g_max_cols = 80U;
    }
    if (g_hdmi.height > CON_TOP_Y + CON_PAD_BOT) {
        g_max_rows = (g_hdmi.height - CON_TOP_Y - CON_PAD_BOT) / GLYPH_H;
    } else {
        g_max_rows = 24U;
    }

    hdmi_clear(COL_BG);
    return 1;
}

int hdmi_init(void) {
    return hdmi_init_mode(HDMI_TARGET_W, HDMI_TARGET_H);
}

const rpi4_hdmi_info_t *hdmi_get_info(void) {
    return &g_hdmi;
}
