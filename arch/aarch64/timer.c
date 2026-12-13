#include "arch.h"

static uint64_t g_timer_freq = 0;
static uint64_t g_boot_ticks = 0;

uint64_t timer_freq(void) {
    uint64_t freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

uint64_t timer_ticks(void) {
    uint64_t cnt;
    isb();
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(cnt));
    return cnt;
}

void timer_init(void) {
    g_timer_freq = timer_freq();
    if (g_timer_freq == 0) {
        g_timer_freq = 54000000ULL; /* BCM2711 default 54 MHz fallback */
    }
    g_boot_ticks = timer_ticks();
}

void udelay(uint64_t us) {
    uint64_t freq = g_timer_freq ? g_timer_freq : timer_freq();
    if (freq == 0) {
        freq = 54000000ULL;
    }
    uint64_t wait_ticks = (us * freq) / 1000000ULL;
    if (wait_ticks == 0 && us > 0) {
        wait_ticks = 1;
    }
    uint64_t start = timer_ticks();
    while ((timer_ticks() - start) < wait_ticks) {
        nop();
    }
}

void msleep(uint32_t ms) {
    udelay((uint64_t)ms * 1000ULL);
}

uint64_t timer_uptime_us(void) {
    uint64_t freq = g_timer_freq ? g_timer_freq : timer_freq();
    if (freq == 0) {
        return 0;
    }
    uint64_t elapsed = timer_ticks() - g_boot_ticks;
    return (elapsed * 1000000ULL) / freq;
}

uint64_t timer_uptime_ms(void) {
    uint64_t freq = g_timer_freq ? g_timer_freq : timer_freq();
    if (freq == 0) {
        return 0;
    }
    uint64_t elapsed = timer_ticks() - g_boot_ticks;
    return (elapsed / freq) * 1000ULL + ((elapsed % freq) * 1000ULL) / freq;
}
