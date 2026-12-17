#include "arch.h"
#include <stdarg.h>

#define GPFSEL1               (BCM2711_GPIO_BASE + 0x04UL)
#define GPIO_PUP_PDN_CNTRL0   (BCM2711_GPIO_BASE + 0xE4UL)

static uintptr_t s_uart_base = BCM2711_UART0_BASE;

#define UART0_DR              (s_uart_base + 0x00UL)
#define UART0_FR              (s_uart_base + 0x18UL)
#define UART0_IBRD            (s_uart_base + 0x24UL)
#define UART0_FBRD            (s_uart_base + 0x28UL)
#define UART0_LCRH            (s_uart_base + 0x2CUL)
#define UART0_CR              (s_uart_base + 0x30UL)
#define UART0_ICR             (s_uart_base + 0x44UL)

#define FR_RXFE               (1U << 4)
#define FR_TXFF               (1U << 5)

void uart_init(void) {
    s_uart_base = (uintptr_t)fdt_get_uart0_base();
    if (s_uart_base == 0UL) {
        return;
    }
    const fdt_info_t *fi = fdt_get_info();

    /* Disable PL011 before reconfiguring */
    mmio_write32(UART0_CR, 0U);

    if (fi->board == BOARD_RPI4 || fi->board == BOARD_GENERIC_ARM64) {
        /* Configure GPIO14 (TXD0) & GPIO15 (RXD0) as ALT0 (0b100) */
        uint32_t sel = mmio_read32(GPFSEL1);
        sel &= ~((7U << 12) | (7U << 15));
        sel |= ((4U << 12) | (4U << 15));
        mmio_write32(GPFSEL1, sel);

        /* BCM2711 pull-up/down: GPIO14 none (0), GPIO15 pull-up (1) */
        uint32_t pup = mmio_read32(GPIO_PUP_PDN_CNTRL0);
        pup &= ~((3U << 28) | (3U << 30));
        pup |= (1U << 30);
        mmio_write32(GPIO_PUP_PDN_CNTRL0, pup);
    }

    /* Clear pending interrupts */
    mmio_write32(UART0_ICR, 0x7FFU);

    /* 115200 baud assuming 48 MHz UARTCLK: 48000000 / (16 * 115200) = 26.0416 */
    mmio_write32(UART0_IBRD, 26U);
    mmio_write32(UART0_FBRD, 3U);

    /* 8N1 + FIFO enabled */
    mmio_write32(UART0_LCRH, (3U << 5) | (1U << 4));

    /* Enable UART0, TX, RX */
    mmio_write32(UART0_CR, (1U << 0) | (1U << 8) | (1U << 9));
}

void uart_putc(char c) {
    if (s_uart_base == 0UL) {
        return;
    }
    if (c == '\n') {
        uart_putc('\r');
    }
    while (mmio_read32(UART0_FR) & FR_TXFF) {
        nop();
    }
    mmio_write32(UART0_DR, (uint32_t)(unsigned char)c);
}

void uart_puts(const char *s) {
    if (!s) {
        return;
    }
    while (*s) {
        uart_putc(*s++);
    }
}

int uart_try_getc(char *out) {
    if (s_uart_base == 0UL) {
        return 0;
    }
    if (mmio_read32(UART0_FR) & FR_RXFE) {
        return 0;
    }
    uint32_t ch = mmio_read32(UART0_DR) & 0xFFU;
    if (out) {
        *out = (char)ch;
    }
    return 1;
}

char uart_getc(void) {
    char c;
    while (!uart_try_getc(&c)) {
        nop();
    }
    return c;
}

typedef void (*emit_fn_t)(char c, void *ctx);

static void emit_str(emit_fn_t emit, void *ctx, const char *s, int width, char pad) {
    if (!s) {
        s = "(null)";
    }
    int len = (int)kstrlen(s);
    for (int i = len; i < width; i++) {
        emit(pad, ctx);
    }
    while (*s) {
        emit(*s++, ctx);
    }
}

static void emit_uint(emit_fn_t emit, void *ctx, uint64_t val, unsigned base,
                      int upper, int width, char pad) {
    char buf[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int idx = 0;

    if (val == 0) {
        buf[idx++] = '0';
    } else {
        while (val > 0) {
            buf[idx++] = digits[val % base];
            val /= base;
        }
    }

    for (int i = idx; i < width; i++) {
        emit(pad, ctx);
    }
    while (idx > 0) {
        emit(buf[--idx], ctx);
    }
}

static void kvformat(emit_fn_t emit, void *ctx, const char *fmt, va_list ap) {
    while (fmt && *fmt) {
        if (*fmt != '%') {
            emit(*fmt++, ctx);
            continue;
        }
        fmt++;

        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }

        int is_long = 0;
        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
            if (*fmt == 'l') {
                fmt++;
            }
        } else if (*fmt == 'z') {
            is_long = 1;
            fmt++;
        }

        switch (*fmt) {
            case '\0':
                return;
            case '%':
                emit('%', ctx);
                break;
            case 'c': {
                char c = (char)va_arg(ap, int);
                emit(c, ctx);
                break;
            }
            case 's': {
                const char *s = va_arg(ap, const char *);
                emit_str(emit, ctx, s, width, ' ');
                break;
            }
            case 'd':
            case 'i': {
                int64_t v = is_long ? va_arg(ap, int64_t) : (int64_t)va_arg(ap, int);
                if (v < 0) {
                    emit('-', ctx);
                    uint64_t uv = (uint64_t)(-(v + 1)) + 1ULL;
                    emit_uint(emit, ctx, uv, 10, 0, width > 0 ? width - 1 : 0, pad);
                } else {
                    emit_uint(emit, ctx, (uint64_t)v, 10, 0, width, pad);
                }
                break;
            }
            case 'u': {
                uint64_t v = is_long ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned int);
                emit_uint(emit, ctx, v, 10, 0, width, pad);
                break;
            }
            case 'x':
            case 'X': {
                uint64_t v = is_long ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned int);
                emit_uint(emit, ctx, v, 16, (*fmt == 'X'), width, pad);
                break;
            }
            case 'p': {
                uintptr_t v = (uintptr_t)va_arg(ap, void *);
                emit('0', ctx);
                emit('x', ctx);
                emit_uint(emit, ctx, (uint64_t)v, 16, 0, 16, '0');
                break;
            }
            default:
                emit('%', ctx);
                emit(*fmt, ctx);
                break;
        }
        fmt++;
    }
}

static void uart_emit(char c, void *ctx) {
    (void)ctx;
    uart_putc(c);
}

static void hdmi_emit(char c, void *ctx) {
    (void)ctx;
    hdmi_putc(c);
}

static void mobile_fb_emit(char c, void *ctx) {
    (void)ctx;
    mobile_fb_putc(c);
}

static void both_emit(char c, void *ctx) {
    (void)ctx;
    uart_putc(c);
    hdmi_putc(c);
    mobile_fb_putc(c);
}

void uart_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvformat(uart_emit, NULL, fmt, ap);
    va_end(ap);
}

void hdmi_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvformat(hdmi_emit, NULL, fmt, ap);
    va_end(ap);
}

void mobile_fb_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvformat(mobile_fb_emit, NULL, fmt, ap);
    va_end(ap);
}

void rpi4_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvformat(both_emit, NULL, fmt, ap);
    va_end(ap);
}
