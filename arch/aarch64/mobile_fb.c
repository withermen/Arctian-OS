#include "arch.h"
#include "font8x16.h"

#define HDR_HEIGHT      44U
#define CON_PAD_X       16U
#define CON_TOP_Y       54U
#define CON_PAD_BOT     16U
#define GLYPH_W         8U
#define GLYPH_H         16U

#define COL_BG          0x000A0F1AU
#define COL_FG          0x00E6EEF8U
#define COL_HDR_BG      0x0012243EU
#define COL_HDR_ACCENT  0x00388BFDU
#define COL_HDR_TEXT    0x00F0F6FCU

static mobile_fb_info_t g_mfb;
static uint32_t g_col = 0U;
static uint32_t g_row = 0U;
static uint32_t g_max_cols = 0U;
static uint32_t g_max_rows = 0U;

static inline volatile uint32_t *mfb_ptr(void) {
    return (volatile uint32_t *)(uintptr_t)g_mfb.fb_phys;
}

static inline uint32_t mfb_stride_u32(void) {
    return g_mfb.stride >> 2;
}

static inline uint32_t mfb_pack_color(uint32_t xrgb) {
    if (!g_mfb.is_bgrx) {
        return xrgb;
    }
    uint32_t r = (xrgb >> 16) & 0xFFU;
    uint32_t g = (xrgb >> 8)  & 0xFFU;
    uint32_t b = xrgb & 0xFFU;
    return (xrgb & 0xFF000000U) | (b << 16) | (g << 8) | r;
}

static void mfb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    if (!g_mfb.ready || !g_mfb.fb_phys) {
        return;
    }
    if (x >= g_mfb.width || y >= g_mfb.height) {
        return;
    }
    if (x + w > g_mfb.width) {
        w = g_mfb.width - x;
    }
    if (y + h > g_mfb.height) {
        h = g_mfb.height - y;
    }
    uint32_t px = mfb_pack_color(color);
    volatile uint32_t *fb = mfb_ptr();
    uint32_t stride = mfb_stride_u32();
    for (uint32_t row = 0; row < h; row++) {
        volatile uint32_t *line = fb + (size_t)(y + row) * (size_t)stride + x;
        for (uint32_t col = 0; col < w; col++) {
            line[col] = px;
        }
    }
}

static void mfb_draw_glyph_at(uint32_t px, uint32_t py, char c, uint32_t fg, uint32_t bg) {
    if (!g_mfb.ready || !g_mfb.fb_phys) {
        return;
    }
    if (px + GLYPH_W > g_mfb.width || py + GLYPH_H > g_mfb.height) {
        return;
    }
    unsigned char uc = (unsigned char)c;
    if (uc < 32U || uc > 126U) {
        uc = '?';
    }
    const uint8_t *glyph = font8x16_basic[uc - 32U];
    uint32_t fg_px = mfb_pack_color(fg);
    uint32_t bg_px = mfb_pack_color(bg);
    volatile uint32_t *fb = mfb_ptr();
    uint32_t stride = mfb_stride_u32();

    for (uint32_t gy = 0; gy < GLYPH_H; gy++) {
        uint8_t bits = glyph[gy];
        volatile uint32_t *line = fb + (size_t)(py + gy) * (size_t)stride + px;
        for (uint32_t gx = 0; gx < GLYPH_W; gx++) {
            line[gx] = (bits & (0x80U >> gx)) ? fg_px : bg_px;
        }
    }
}

static void mfb_draw_text_at(uint32_t px, uint32_t py, const char *s, uint32_t fg, uint32_t bg) {
    while (s && *s) {
        if (px + GLYPH_W > g_mfb.width) {
            break;
        }
        mfb_draw_glyph_at(px, py, *s++, fg, bg);
        px += GLYPH_W;
    }
}

void mobile_fb_present_rect(int x, int y, int w, int h) {
    if (!g_mfb.ready || g_mfb.fb_phys == 0ULL || w <= 0 || h <= 0) {
        return;
    }
    int sw = (int)g_mfb.width;
    int sh = (int)g_mfb.height;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > sw) { w = sw - x; }
    if (y + h > sh) { h = sh - y; }
    if (w <= 0 || h <= 0) {
        return;
    }

    uint8_t *fb_bytes = (uint8_t *)(uintptr_t)g_mfb.fb_phys;
    size_t row_bytes = (size_t)w * 4ULL;
    if (x == 0 && w == sw && g_mfb.stride == g_mfb.width * 4U) {
        dcache_clean(fb_bytes + (size_t)y * (size_t)g_mfb.stride,
                     (size_t)h * (size_t)g_mfb.stride);
    } else {
        for (int row = 0; row < h; row++) {
            uint8_t *line = fb_bytes + (size_t)(y + row) * (size_t)g_mfb.stride + (size_t)x * 4ULL;
            dcache_clean(line, row_bytes);
        }
    }
}

void mobile_fb_present(void) {
    if (!g_mfb.ready || g_mfb.fb_phys == 0ULL) {
        return;
    }
    mobile_fb_present_rect(0, 0, (int)g_mfb.width, (int)g_mfb.height);
}

void mobile_fb_draw_header(void) {
    if (!g_mfb.ready) {
        return;
    }
    mfb_fill_rect(0U, 0U, g_mfb.width, HDR_HEIGHT - 2U, COL_HDR_BG);
    mfb_fill_rect(0U, HDR_HEIGHT - 2U, g_mfb.width, 2U, COL_HDR_ACCENT);

    const char *left_lbl = (g_mfb.width >= 600U)
        ? "ARCTIAN OS 1.5.0  |  Mobile ARM64 (SimpleFB)"
        : "ARCTIAN MOBILE ARM64";
    mfb_draw_text_at(16U, 14U, left_lbl, COL_HDR_TEXT, COL_HDR_BG);

    const char *orient = (g_mfb.height > g_mfb.width) ? "PORTRAIT" : "LANDSCAPE";
    uint32_t lbl_w = (uint32_t)kstrlen(orient) * GLYPH_W;
    uint32_t left_end = 16U + (uint32_t)kstrlen(left_lbl) * GLYPH_W + 16U;
    if (g_mfb.width > lbl_w + left_end + 16U) {
        mfb_draw_text_at(g_mfb.width - lbl_w - 16U, 14U, orient,
                         0x0079C0FFU, COL_HDR_BG);
    }
}

void mobile_fb_clear(uint32_t color) {
    if (!g_mfb.ready) {
        return;
    }
    mfb_fill_rect(0U, 0U, g_mfb.width, g_mfb.height, color);
    mobile_fb_draw_header();
    g_col = 0U;
    g_row = 0U;
    mobile_fb_present();
}

static void mfb_scroll_up(void) {
    if (!g_mfb.ready || g_max_rows <= 1U) {
        return;
    }
    volatile uint32_t *fb = mfb_ptr();
    uint32_t stride = mfb_stride_u32();
    uint32_t con_h = g_max_rows * GLYPH_H;
    uint32_t pixels = g_max_cols * GLYPH_W;

    for (uint32_t y = 0; y < con_h - GLYPH_H; y++) {
        volatile uint32_t *dst = fb + (size_t)(CON_TOP_Y + y) * (size_t)stride + CON_PAD_X;
        volatile uint32_t *src = fb + (size_t)(CON_TOP_Y + y + GLYPH_H) * (size_t)stride + CON_PAD_X;
        for (uint32_t x = 0; x < pixels; x++) {
            dst[x] = src[x];
        }
    }
    mfb_fill_rect(CON_PAD_X, CON_TOP_Y + (g_max_rows - 1U) * GLYPH_H,
                  pixels, GLYPH_H, COL_BG);
    g_row = g_max_rows - 1U;
    mobile_fb_present_rect((int)CON_PAD_X, (int)CON_TOP_Y,
                           (int)pixels, (int)con_h);
}

void mobile_fb_putc(char c) {
    if (!g_mfb.ready) {
        return;
    }
    if (c == '\r') {
        g_col = 0U;
        return;
    }
    if (c == '\n') {
        g_col = 0U;
        g_row++;
        if (g_row >= g_max_rows) {
            mfb_scroll_up();
        }
        return;
    }
    if (c == '\b') {
        if (g_col > 0U) {
            g_col--;
            uint32_t px = CON_PAD_X + g_col * GLYPH_W;
            uint32_t py = CON_TOP_Y + g_row * GLYPH_H;
            mfb_draw_glyph_at(px, py, ' ', COL_FG, COL_BG);
            mobile_fb_present_rect((int)px, (int)py, (int)GLYPH_W, (int)GLYPH_H);
        }
        return;
    }
    if (c == '\t') {
        uint32_t spaces = 4U - (g_col & 3U);
        for (uint32_t i = 0; i < spaces; i++) {
            mobile_fb_putc(' ');
        }
        return;
    }

    uint32_t px = CON_PAD_X + g_col * GLYPH_W;
    uint32_t py = CON_TOP_Y + g_row * GLYPH_H;
    mfb_draw_glyph_at(px, py, c, COL_FG, COL_BG);
    mobile_fb_present_rect((int)px, (int)py, (int)GLYPH_W, (int)GLYPH_H);
    g_col++;
    if (g_col >= g_max_cols) {
        g_col = 0U;
        g_row++;
        if (g_row >= g_max_rows) {
            mfb_scroll_up();
        }
    }
}

void mobile_fb_puts(const char *s) {
    while (s && *s) {
        mobile_fb_putc(*s++);
    }
}

int mobile_fb_init(void) {
    kmemset(&g_mfb, 0, sizeof(g_mfb));
    const fdt_info_t *fi = fdt_get_info();
    if (!fi || !fi->has_simplefb || fi->fb_base == 0ULL ||
        fi->fb_width == 0U || fi->fb_height == 0U) {
        return 0;
    }

    int is_bgrx = 0;
    if (fi->fb_format[0] == '\0' ||
        kstrcmp(fi->fb_format, "a8r8g8b8") == 0 ||
        kstrcmp(fi->fb_format, "x8r8g8b8") == 0) {
        is_bgrx = 0;
    } else if (kstrcmp(fi->fb_format, "a8b8g8r8") == 0 ||
               kstrcmp(fi->fb_format, "x8b8g8r8") == 0) {
        is_bgrx = 1;
    } else {
        return 0;
    }

    uint32_t min_stride = fi->fb_width * 4U;
    uint32_t stride = (fi->fb_stride >= min_stride) ? fi->fb_stride : min_stride;
    if ((stride & 3U) != 0U) {
        return 0;
    }

    uint64_t min_size = (uint64_t)stride * (uint64_t)fi->fb_height;
    uint64_t fb_size  = (fi->fb_size >= min_size) ? fi->fb_size : min_size;

    g_mfb.width   = fi->fb_width;
    g_mfb.height  = fi->fb_height;
    g_mfb.stride  = stride;
    g_mfb.bpp     = 32U;
    g_mfb.fb_phys = fi->fb_base;
    g_mfb.fb_size = fb_size;
    g_mfb.is_bgrx = is_bgrx;
    const char *fmt_src = fi->fb_format[0] ? fi->fb_format : "x8r8g8b8";
    size_t fmt_len = kstrlen(fmt_src);
    if (fmt_len >= sizeof(g_mfb.format)) {
        fmt_len = sizeof(g_mfb.format) - 1U;
    }
    kmemcpy(g_mfb.format, fmt_src, fmt_len);
    g_mfb.format[fmt_len] = '\0';
    g_mfb.ready   = 1;

    if (g_mfb.width > CON_PAD_X * 2U + GLYPH_W) {
        g_max_cols = (g_mfb.width - CON_PAD_X * 2U) / GLYPH_W;
    } else {
        g_max_cols = 40U;
    }
    if (g_mfb.height > CON_TOP_Y + CON_PAD_BOT + GLYPH_H) {
        g_max_rows = (g_mfb.height - CON_TOP_Y - CON_PAD_BOT) / GLYPH_H;
    } else {
        g_max_rows = 24U;
    }

    mobile_fb_clear(COL_BG);
    return 1;
}

const mobile_fb_info_t *mobile_fb_info(void) {
    return &g_mfb;
}
