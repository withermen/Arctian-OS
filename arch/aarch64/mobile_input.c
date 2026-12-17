#include "arch.h"

#define MOBILE_TOUCH_RING_CAP   64U
#define MOBILE_TOUCH_RING_MASK  (MOBILE_TOUCH_RING_CAP - 1U)

static mobile_touch_event_t s_ring[MOBILE_TOUCH_RING_CAP];
static volatile uint32_t    s_head = 0U;
static volatile uint32_t    s_tail = 0U;
static int                  s_initialized = 0;

void mobile_touch_init(void) {
    kmemset(s_ring, 0, sizeof(s_ring));
    s_head = 0U;
    s_tail = 0U;
    dmb();
    s_initialized = 1;
}

void mobile_touch_clear(void) {
    s_head = 0U;
    s_tail = 0U;
    dmb();
}

int mobile_touch_pending(void) {
    if (!s_initialized) {
        return 0;
    }
    uint32_t h = s_head;
    uint32_t t = s_tail;
    return (int)((h - t) & MOBILE_TOUCH_RING_MASK);
}

int mobile_touch_push(int32_t x, int32_t y, uint8_t pressed, uint8_t finger_id) {
    if (!s_initialized) {
        mobile_touch_init();
    }

    uint32_t head = s_head;
    uint32_t next = (head + 1U) & MOBILE_TOUCH_RING_MASK;
    if (next == s_tail) {
        return -1;
    }

    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    const mobile_fb_info_t *mf = mobile_fb_info();
    if (mf && mf->ready && mf->width > 0U && mf->height > 0U) {
        if (x >= (int32_t)mf->width) {
            x = (int32_t)mf->width - 1;
        }
        if (y >= (int32_t)mf->height) {
            y = (int32_t)mf->height - 1;
        }
    }

    mobile_touch_event_t *ev = &s_ring[head];
    ev->x            = x;
    ev->y            = y;
    ev->pressed      = pressed ? 1U : 0U;
    ev->finger_id    = finger_id;
    ev->reserved     = 0U;
    ev->timestamp_us = timer_uptime_us();

    dmb();
    s_head = next;
    return 0;
}

int mobile_touch_poll(mobile_touch_event_t *out) {
    if (!s_initialized || !out) {
        return 0;
    }
    uint32_t tail = s_tail;
    if (tail == s_head) {
        return 0;
    }

    *out = s_ring[tail];
    dmb();
    s_tail = (tail + 1U) & MOBILE_TOUCH_RING_MASK;
    return 1;
}
