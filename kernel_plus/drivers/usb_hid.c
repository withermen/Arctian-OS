#include "kernel.h"
#include "usb_hid.h"
#include "usb.h"
#include "keyboard.h"
#include "sched.h"
#include "spinlock.h"
#include "serial.h"

extern void mouse_usb_move(int dx, int dy, uint8_t buttons, int scroll);

#ifdef ARCTIAN_KERNEL_SELFTESTS
extern uint8_t usb_hid_scancode_lookup(uint8_t hid_usage);
#endif

static bool hid_initialized = false;
static bool hid_task_started = false;

#define HID_REPORT_DESC_MAX  512
#define HID_MAX_GLOBAL_STACK 4
#define HID_MAX_LOCAL_USAGES 32
#define HID_MAX_COLL_DEPTH   8
#define HID_MAX_REPORT_IDS   16

typedef struct {
    uint16_t usage_page;
    int32_t  logical_min;
    int32_t  logical_max;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t  report_id;
} hid_global_state_t;

typedef struct {
    uint32_t usages[HID_MAX_LOCAL_USAGES];
    int      usage_count;
    uint32_t usage_min;
    uint32_t usage_max;
    bool     has_usage_min;
    bool     has_usage_max;
} hid_local_state_t;

typedef struct {
    bool     in_mouse;
    uint16_t tlc_usage;
} hid_coll_entry_t;

typedef struct {
    uint8_t  id;
    uint16_t bits;
} hid_report_pos_t;

static void hid_local_reset(hid_local_state_t *loc) {
    loc->usage_count = 0;
    loc->usage_min = 0;
    loc->usage_max = 0;
    loc->has_usage_min = false;
    loc->has_usage_max = false;
}

static int hid_rpos_find_or_add(hid_report_pos_t *tbl, int *cnt, uint8_t id) {
    for (int i = 0; i < *cnt; i++) {
        if (tbl[i].id == id) return i;
    }
    if (*cnt >= HID_MAX_REPORT_IDS) return -1;
    int idx = (*cnt)++;
    tbl[idx].id = id;
    tbl[idx].bits = 0;
    return idx;
}

static uint16_t hid_rpos_lookup(const hid_report_pos_t *tbl, int cnt, uint8_t id) {
    for (int i = 0; i < cnt; i++) {
        if (tbl[i].id == id) return tbl[i].bits;
    }
    return 0;
}

int usb_hid_parse_report_desc(const uint8_t *desc, int len, usb_hid_mouse_layout_t *out) {
    if (!desc || len <= 0 || !out) return -1;
    if (len > HID_REPORT_DESC_MAX) len = HID_REPORT_DESC_MAX;

    memset(out, 0, sizeof(*out));

    hid_global_state_t g;
    memset(&g, 0, sizeof(g));
    hid_global_state_t g_stack[HID_MAX_GLOBAL_STACK];
    int g_sp = 0;

    hid_local_state_t loc;
    hid_local_reset(&loc);

    hid_coll_entry_t coll[HID_MAX_COLL_DEPTH];
    int coll_depth = 0;

    hid_report_pos_t rpos[HID_MAX_REPORT_IDS];
    int rpos_cnt = 0;

    bool any_report_id = false;
    uint16_t mouse_tlc_usage = 0;

    int pos = 0;
    while (pos < len) {
        uint8_t hdr = desc[pos];
        if (hdr == 0x00u) break; /* Invalid reserved Main tag / trailing zero padding */

        if (hdr == 0xFEu) {
            if (pos + 2 >= len) break;
            uint8_t lsz = desc[pos + 1];
            if (pos + 3 + (int)lsz > len) break;
            pos += 3 + (int)lsz;
            continue;
        }

        uint8_t sz_code = hdr & 0x03u;
        int dlen = (sz_code == 3u) ? 4 : (int)sz_code;
        if (pos + 1 + dlen > len) break;

        uint8_t itype = (hdr >> 2) & 0x03u;
        uint8_t itag  = (hdr >> 4) & 0x0Fu;

        uint32_t uval = 0;
        int32_t sval = 0;
        for (int i = 0; i < dlen; i++) {
            uval |= ((uint32_t)desc[pos + 1 + i]) << (i * 8);
        }
        if (dlen == 1) {
            sval = (int32_t)(int8_t)(uval & 0xFFu);
        } else if (dlen == 2) {
            sval = (int32_t)(int16_t)(uval & 0xFFFFu);
        } else if (dlen == 4) {
            sval = (int32_t)uval;
        }

        pos += 1 + dlen;

        if (itype == 1u) {
            /* Global items */
            switch (itag) {
                case 0x0u: g.usage_page = (uint16_t)(uval & 0xFFFFu); break;
                case 0x1u: g.logical_min = sval; break;
                case 0x2u: g.logical_max = sval; break;
                case 0x7u: g.report_size = uval; break;
                case 0x8u:
                    if (uval > 0u && uval <= 255u) {
                        g.report_id = (uint8_t)uval;
                        any_report_id = true;
                    }
                    break;
                case 0x9u: g.report_count = uval; break;
                case 0xAu:
                    if (g_sp < HID_MAX_GLOBAL_STACK) g_stack[g_sp++] = g;
                    break;
                case 0xBu:
                    if (g_sp > 0) g = g_stack[--g_sp];
                    break;
                default: break;
            }
        } else if (itype == 2u) {
            /* Local items */
            switch (itag) {
                case 0x0u: {
                    uint32_t full_u = (dlen == 4)
                        ? uval
                        : (((uint32_t)g.usage_page << 16) | (uval & 0xFFFFu));
                    if (loc.usage_count < HID_MAX_LOCAL_USAGES)
                        loc.usages[loc.usage_count++] = full_u;
                    break;
                }
                case 0x1u:
                    loc.usage_min = uval & 0xFFFFu;
                    loc.has_usage_min = true;
                    break;
                case 0x2u:
                    loc.usage_max = uval & 0xFFFFu;
                    loc.has_usage_max = true;
                    break;
                default: break;
            }
        } else if (itype == 0u) {
            /* Main items */
            if (itag == 0xAu) {
                /* Collection */
                uint16_t up = g.usage_page;
                uint16_t uid = 0;
                if (loc.usage_count > 0) {
                    up = (uint16_t)(loc.usages[0] >> 16);
                    uid = (uint16_t)(loc.usages[0] & 0xFFFFu);
                } else if (loc.has_usage_min) {
                    uid = (uint16_t)(loc.usage_min & 0xFFFFu);
                }
                bool parent_mouse = (coll_depth > 0) ? coll[coll_depth - 1].in_mouse : false;
                bool is_mouse_coll = parent_mouse || (up == 0x01u && (uid == 0x02u || uid == 0x01u));
                if (coll_depth < HID_MAX_COLL_DEPTH) {
                    coll[coll_depth].in_mouse = is_mouse_coll;
                    coll[coll_depth].tlc_usage = parent_mouse ? coll[coll_depth - 1].tlc_usage : uid;
                    coll_depth++;
                }
                hid_local_reset(&loc);
            } else if (itag == 0xCu) {
                /* End Collection */
                if (coll_depth > 0) coll_depth--;
                hid_local_reset(&loc);
            } else if (itag == 0x8u) {
                /* Input */
                uint32_t rsize = g.report_size;
                uint32_t rcnt  = g.report_count;
                if (rsize > 256u) rsize = 256u;
                if (rcnt > 256u) rcnt = 256u;
                uint32_t total_bits = rsize * rcnt;

                int ridx = hid_rpos_find_or_add(rpos, &rpos_cnt, g.report_id);
                uint16_t cur_bit = (ridx >= 0) ? rpos[ridx].bits : 0u;

                bool in_mouse = (coll_depth > 0) && coll[coll_depth - 1].in_mouse;
                bool is_data = ((uval & 0x01u) == 0u);
                bool is_var  = ((uval & 0x02u) != 0u);
                bool locked_other_id = (out->has_x && out->has_y && g.report_id != out->mouse_report_id);

                if (in_mouse && is_data && is_var && !locked_other_id && rsize > 0u && rcnt > 0u) {
                    for (uint32_t i = 0; i < rcnt; i++) {
                        uint32_t field_bit = (uint32_t)cur_bit + i * rsize;
                        if (field_bit + rsize > (uint32_t)HID_REPORT_DESC_MAX * 8u) break;

                        uint32_t u32 = 0;
                        if (loc.usage_count > 0) {
                            u32 = (i < (uint32_t)loc.usage_count)
                                ? loc.usages[i]
                                : loc.usages[loc.usage_count - 1];
                        } else if (loc.has_usage_min && loc.has_usage_max) {
                            uint32_t u = loc.usage_min + i;
                            if (u > loc.usage_max) u = loc.usage_max;
                            u32 = ((uint32_t)g.usage_page << 16) | (u & 0xFFFFu);
                        } else {
                            continue;
                        }

                        uint16_t up  = (uint16_t)(u32 >> 16);
                        uint16_t uid = (uint16_t)(u32 & 0xFFFFu);

                        if (up == 0x09u) {
                            if (!out->has_buttons) {
                                out->has_buttons = true;
                                out->btn_bit_off = (uint16_t)field_bit;
                                out->btn_bit_width = (uint8_t)rsize;
                                out->mouse_report_id = g.report_id;
                            } else if (g.report_id == out->mouse_report_id &&
                                       field_bit == (uint32_t)out->btn_bit_off + out->btn_bit_width &&
                                       (uint32_t)out->btn_bit_width + rsize <= 16u) {
                                out->btn_bit_width = (uint8_t)(out->btn_bit_width + rsize);
                            }
                        } else if (up == 0x01u) {
                            bool is_rel = ((uval & 0x04u) != 0u);
                            bool is_signed = (g.logical_min < 0);
                            if (uid == 0x30u && !out->has_x) {
                                out->has_x = true;
                                out->x_is_rel = is_rel;
                                out->x_is_signed = is_signed;
                                out->x_bit_off = (uint16_t)field_bit;
                                out->x_bit_width = (uint8_t)rsize;
                                out->mouse_report_id = g.report_id;
                                mouse_tlc_usage = coll[coll_depth - 1].tlc_usage;
                            } else if (uid == 0x31u && !out->has_y) {
                                out->has_y = true;
                                out->y_is_rel = is_rel;
                                out->y_is_signed = is_signed;
                                out->y_bit_off = (uint16_t)field_bit;
                                out->y_bit_width = (uint8_t)rsize;
                                out->mouse_report_id = g.report_id;
                                mouse_tlc_usage = coll[coll_depth - 1].tlc_usage;
                            } else if (uid == 0x38u && !out->has_wheel) {
                                out->has_wheel = true;
                                out->wheel_is_signed = is_signed;
                                out->wheel_bit_off = (uint16_t)field_bit;
                                out->wheel_bit_width = (uint8_t)rsize;
                                out->mouse_report_id = g.report_id;
                            }
                        }
                    }
                }

                if (ridx >= 0) {
                    uint32_t next_bits = (uint32_t)cur_bit + total_bits;
                    rpos[ridx].bits = (next_bits > 0xFFFFu) ? 0xFFFFu : (uint16_t)next_bits;
                }
                hid_local_reset(&loc);
            } else if (itag == 0x9u || itag == 0xBu) {
                /* Output / Feature */
                hid_local_reset(&loc);
            }
        }
    }

    out->has_report_id = any_report_id;
    out->valid = (out->has_x && out->has_y &&
                  (mouse_tlc_usage == 0x02u || (out->x_is_rel && out->y_is_rel)));
    if (out->valid) {
        uint16_t bits = hid_rpos_lookup(rpos, rpos_cnt, out->mouse_report_id);
        uint16_t payload_bytes = (uint16_t)((bits + 7u) / 8u);
        out->report_byte_len = (uint16_t)(payload_bytes + (out->has_report_id ? 1u : 0u));
    }

    return out->valid ? 0 : -1;
}

static uint32_t hid_extract_unsigned(const uint8_t *buf, int byte_len,
                                     uint16_t bit_off, uint8_t bit_width) {
    if (!buf || byte_len <= 0 || bit_width == 0 || bit_width > 32u) return 0u;
    if ((uint32_t)bit_off + bit_width > (uint32_t)byte_len * 8u) return 0u;

    uint32_t raw = 0;
    for (uint8_t b = 0; b < bit_width; b++) {
        uint32_t bit_idx = (uint32_t)bit_off + b;
        if ((buf[bit_idx >> 3] >> (bit_idx & 7u)) & 1u) {
            raw |= (1u << b);
        }
    }
    return raw;
}

static int32_t hid_extract_signed(const uint8_t *buf, int byte_len,
                                  uint16_t bit_off, uint8_t bit_width) {
    uint32_t raw = hid_extract_unsigned(buf, byte_len, bit_off, bit_width);
    if (bit_width == 0 || bit_width >= 32u) return (int32_t)raw;
    uint32_t sign_bit = 1u << (bit_width - 1u);
    if (raw & sign_bit) {
        raw |= (~0u << bit_width);
    }
    return (int32_t)raw;
}

static int hid_decode_mouse_packet(const usb_hid_mouse_layout_t *m,
                                   bool use_report_protocol,
                                   const uint8_t *buf, int len,
                                   int *dx_out, int *dy_out,
                                   uint8_t *buttons_out, int *scroll_out) {
    if (!buf || len <= 0) return -1;

    if (!use_report_protocol || !m || !m->valid) {
        if (len < 3) return -1;
        *buttons_out = buf[0] & 0x07u;
        *dx_out = (int)(int8_t)buf[1];
        *dy_out = (int)(int8_t)buf[2];
        *scroll_out = (len >= 4) ? (int)(int8_t)buf[3] : 0;
        return 0;
    }

    const uint8_t *payload = buf;
    int payload_len = len;
    if (m->has_report_id) {
        if (len < 2) return -1;
        if (buf[0] != m->mouse_report_id) return -1;
        payload = buf + 1;
        payload_len = len - 1;
    }

    uint8_t buttons = 0;
    if (m->has_buttons && m->btn_bit_width > 0) {
        uint8_t bw = (m->btn_bit_width > 8u) ? 8u : m->btn_bit_width;
        buttons = (uint8_t)(hid_extract_unsigned(payload, payload_len, m->btn_bit_off, bw) & 0x07u);
    }

    int32_t dx = 0;
    if (m->has_x && m->x_bit_width > 0) {
        dx = m->x_is_signed
            ? hid_extract_signed(payload, payload_len, m->x_bit_off, m->x_bit_width)
            : (int32_t)hid_extract_unsigned(payload, payload_len, m->x_bit_off, m->x_bit_width);
    }

    int32_t dy = 0;
    if (m->has_y && m->y_bit_width > 0) {
        dy = m->y_is_signed
            ? hid_extract_signed(payload, payload_len, m->y_bit_off, m->y_bit_width)
            : (int32_t)hid_extract_unsigned(payload, payload_len, m->y_bit_off, m->y_bit_width);
    }

    int32_t scroll = 0;
    if (m->has_wheel && m->wheel_bit_width > 0) {
        scroll = m->wheel_is_signed
            ? hid_extract_signed(payload, payload_len, m->wheel_bit_off, m->wheel_bit_width)
            : (int32_t)hid_extract_unsigned(payload, payload_len, m->wheel_bit_off, m->wheel_bit_width);
    }

    if (dx < -32767) dx = -32767;
    if (dx > 32767)  dx = 32767;
    if (dy < -32767) dy = -32767;
    if (dy > 32767)  dy = 32767;
    if (scroll < -127) scroll = -127;
    if (scroll > 127)  scroll = 127;

    *dx_out = (int)dx;
    *dy_out = (int)dy;
    *buttons_out = buttons;
    *scroll_out = (int)scroll;
    return 0;
}

void usb_hid_process_mouse_report(usb_device_t *dev, const uint8_t *buf, int len) {
    if (!dev || !dev->is_mouse || !buf || len <= 0) return;

    int dx = 0, raw_dy = 0, scroll = 0;
    uint8_t buttons = 0;
    if (hid_decode_mouse_packet(&dev->hid_mouse, dev->hid_use_report_protocol,
                                buf, len, &dx, &raw_dy, &buttons, &scroll) != 0) {
        return;
    }

    int dy = -raw_dy; /* USB HID +Y is down; mouse_usb_move subtracts dy */
    if (dx != 0 || dy != 0 || scroll != 0 || buttons != dev->hid_prev_buttons) {
        dev->hid_prev_buttons = buttons;
        mouse_usb_move(dx, dy, buttons, scroll);
    }
}

void usb_hid_poll_mouse(usb_device_t *dev) {
    if (!dev || !dev->is_mouse || dev->state != USB_DEVSTATE_CONFIGURED) return;

    uint8_t buf[64];
    memset(buf, 0, sizeof(buf));
    int actual_len = 0;
    int ret = -1;

    if (dev->xhci_slot_id > 0) {
        ret = xhci_poll_mouse_report(dev, buf, (int)sizeof(buf), &actual_len);
    } else {
        int req_len = 4;
        if (dev->hid_use_report_protocol && dev->hid_mouse.report_byte_len > 0) {
            req_len = (int)dev->hid_mouse.report_byte_len;
            if (req_len > (int)sizeof(buf)) req_len = (int)sizeof(buf);
        }
        for (int c = 0; c < usb_controller_count; c++) {
            usb_controller_t *ctrl = &usb_controllers[c];
            if (!ctrl->initialized) continue;
            if (ctrl->usb_type == 0) ret = uhci_poll_mouse_report(dev, buf, req_len);
            else if (ctrl->usb_type == 2) ret = ehci_poll_mouse_report(dev, buf, req_len);
            if (ret == 0) {
                actual_len = req_len;
                break;
            }
        }
    }

    if (ret == 0) {
        usb_hid_process_mouse_report(dev, buf, actual_len);
    }
}

#ifdef ARCTIAN_KERNEL_SELFTESTS
static void usb_hid_selftest(void) {
    int sc_ok = (usb_hid_scancode_lookup(0x04) == 0x1E && /* A */
                 usb_hid_scancode_lookup(0x1D) == 0x2C && /* Z */
                 usb_hid_scancode_lookup(0x1E) == 0x02 && /* 1 */
                 usb_hid_scancode_lookup(0x27) == 0x0B && /* 0 */
                 usb_hid_scancode_lookup(0x28) == 0x1C && /* Enter */
                 usb_hid_scancode_lookup(0x29) == 0x01 && /* Esc */
                 usb_hid_scancode_lookup(0x2A) == 0x0E && /* Backspace */
                 usb_hid_scancode_lookup(0x2F) == 0x1A && /* [ (TR g) */
                 usb_hid_scancode_lookup(0x33) == 0x27 && /* ; (TR s) */
                 usb_hid_scancode_lookup(0x3A) == 0x3B && /* F1 */
                 usb_hid_scancode_lookup(0x45) == 0x58 && /* F12 */
                 usb_hid_scancode_lookup(0x4F) == 0x4D && /* Right */
                 usb_hid_scancode_lookup(0x64) == 0x56);  /* OEM102 < > | */
    serial_printf("[usb-hid] scancode selftest: %s\n", sc_ok ? "OK" : "FAIL");

    /* Composite HID Mouse (Report ID 1, 5 buttons + 3 pad, 16-bit X/Y, 8-bit Wheel) + Consumer Control (ID 2) */
    static const uint8_t sample_comp_desc[] = {
        0x05, 0x01,       /* Usage Page (Generic Desktop) */
        0x09, 0x02,       /* Usage (Mouse) */
        0xA1, 0x01,       /* Collection (Application) */
        0x85, 0x01,       /*   Report ID (1) */
        0x09, 0x01,       /*   Usage (Pointer) */
        0xA1, 0x00,       /*   Collection (Physical) */
        0x05, 0x09,       /*     Usage Page (Button) */
        0x19, 0x01,       /*     Usage Minimum (1) */
        0x29, 0x05,       /*     Usage Maximum (5) */
        0x15, 0x00,       /*     Logical Minimum (0) */
        0x25, 0x01,       /*     Logical Maximum (1) */
        0x95, 0x05,       /*     Report Count (5) */
        0x75, 0x01,       /*     Report Size (1) */
        0x81, 0x02,       /*     Input (Data, Variable, Absolute) */
        0x95, 0x01,       /*     Report Count (1) */
        0x75, 0x03,       /*     Report Size (3) */
        0x81, 0x01,       /*     Input (Constant) */
        0x05, 0x01,       /*     Usage Page (Generic Desktop) */
        0x09, 0x30,       /*     Usage (X) */
        0x09, 0x31,       /*     Usage (Y) */
        0x16, 0x01, 0x80, /*     Logical Minimum (-32767) */
        0x26, 0xFF, 0x7F, /*     Logical Maximum (32767) */
        0x75, 0x10,       /*     Report Size (16) */
        0x95, 0x02,       /*     Report Count (2) */
        0x81, 0x06,       /*     Input (Data, Variable, Relative) */
        0x09, 0x38,       /*     Usage (Wheel) */
        0x15, 0x81,       /*     Logical Minimum (-127) */
        0x25, 0x7F,       /*     Logical Maximum (127) */
        0x75, 0x08,       /*     Report Size (8) */
        0x95, 0x01,       /*     Report Count (1) */
        0x81, 0x06,       /*     Input (Data, Variable, Relative) */
        0xC0,             /*   End Collection */
        0xC0,             /* End Collection */
        0x05, 0x0C,       /* Usage Page (Consumer) */
        0x09, 0x01,       /* Usage (Consumer Control) */
        0xA1, 0x01,       /* Collection (Application) */
        0x85, 0x02,       /*   Report ID (2) */
        0x19, 0x00,       /*   Usage Minimum (0) */
        0x2A, 0x3C, 0x02, /*   Usage Maximum (0x023C) */
        0x75, 0x10,       /*   Report Size (16) */
        0x95, 0x01,       /*   Report Count (1) */
        0x81, 0x00,       /*   Input (Data, Array) */
        0xC0              /* End Collection */
    };

    usb_hid_mouse_layout_t lay;
    int parse_rc = usb_hid_parse_report_desc(sample_comp_desc, (int)sizeof(sample_comp_desc), &lay);
    bool lay_ok = (parse_rc == 0 && lay.valid &&
                   lay.has_report_id && lay.mouse_report_id == 1u &&
                   lay.has_buttons && lay.btn_bit_off == 0u && lay.btn_bit_width == 5u &&
                   lay.has_x && lay.x_is_rel && lay.x_is_signed &&
                   lay.x_bit_off == 8u && lay.x_bit_width == 16u &&
                   lay.has_y && lay.y_is_rel && lay.y_is_signed &&
                   lay.y_bit_off == 24u && lay.y_bit_width == 16u &&
                   lay.has_wheel && lay.wheel_is_signed &&
                   lay.wheel_bit_off == 40u && lay.wheel_bit_width == 8u &&
                   lay.report_byte_len == 7u);

    /* Sample packet: ID=1, buttons=0x05, X=-300 (0xFED4), Y=+450 (0x01C2), Wheel=-2 (0xFE) */
    const uint8_t pkt16[7] = { 0x01u, 0x05u, 0xD4u, 0xFEu, 0xC2u, 0x01u, 0xFEu };
    int dx = 0, dy = 0, scroll = 0;
    uint8_t btns = 0;
    int dec_rc = hid_decode_mouse_packet(&lay, true, pkt16, (int)sizeof(pkt16),
                                         &dx, &dy, &btns, &scroll);
    bool pkt16_ok = (dec_rc == 0 && btns == 0x05u && dx == -300 && dy == 450 && scroll == -2);

    /* Wrong Report ID (ID=2) must be rejected */
    const uint8_t pkt_other[3] = { 0x02u, 0xE9u, 0x00u };
    bool other_rej = (hid_decode_mouse_packet(&lay, true, pkt_other, 3,
                                              &dx, &dy, &btns, &scroll) != 0);

    /* 12-bit signed X/Y descriptor test (Report ID 1, 8-bit buttons, 12-bit X, 12-bit Y) */
    static const uint8_t sample_12b_desc[] = {
        0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x01,
        0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01,
        0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
        0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
        0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
        0x16, 0x01, 0xF8, 0x26, 0xFF, 0x07,
        0x75, 0x0C, 0x95, 0x02, 0x81, 0x06,
        0xC0
    };
    usb_hid_mouse_layout_t lay12;
    int p12_rc = usb_hid_parse_report_desc(sample_12b_desc, (int)sizeof(sample_12b_desc), &lay12);
    /* X=-1 (0xFFF) at bits 8..19, Y=+200 (0x0C8) at bits 20..31 -> payload: [0x02, 0xFF, 0x8F, 0x0C] */
    const uint8_t pkt12[5] = { 0x01u, 0x02u, 0xFFu, 0x8Fu, 0x0Cu };
    int dec12_rc = hid_decode_mouse_packet(&lay12, true, pkt12, (int)sizeof(pkt12),
                                           &dx, &dy, &btns, &scroll);
    bool pkt12_ok = (p12_rc == 0 && lay12.x_bit_width == 12u && lay12.y_bit_width == 12u &&
                     dec12_rc == 0 && btns == 0x02u && dx == -1 && dy == 200);

    serial_printf("[usb-hid] report-desc selftest: %s\n",
                  (lay_ok && pkt16_ok && other_rej && pkt12_ok) ? "OK" : "FAIL");
}
#endif

static void usb_hid_poll_task(void *arg) {
    (void)arg;
    for (;;) {
        usb_hid_poll();
        uint64_t f = irq_save();
        keyboard_process_usb_queue();
        irq_restore(f);
        sched_sleep_ms(10);
    }
}

static int usb_hid_fetch_report_desc(usb_device_t *dev, uint8_t *buf, int max_len) {
    if (!dev || !buf || max_len <= 0) return -1;
    memset(buf, 0, (size_t)max_len);

    uint16_t req_len = dev->hid_report_desc_len;
    if (req_len == 0 || (int)req_len > max_len) req_len = (uint16_t)max_len;

    usb_setup_packet_t setup;
    setup.bmRequestType = (USB_DIR_IN << 7) | (USB_REQTYPE_STANDARD << 5) | USB_RECIP_INTERFACE;
    setup.bRequest = USB_REQ_GET_DESCRIPTOR;
    setup.wValue = (uint16_t)(USB_DESC_REPORT << 8); /* 0x2200 */
    setup.wIndex = dev->interface_num;
    setup.wLength = req_len;

    if (usb_control_transfer(dev, &setup, buf, USB_DIR_IN) != 0)
        return -1;
    return (int)req_len;
}

int usb_hid_init_device(usb_device_t *dev) {
    if (!dev || dev->class_code != USB_CLASS_HID) return -1;
    if (dev->state != USB_DEVSTATE_CONFIGURED) return -1;

    if (dev->protocol == USB_PROTOCOL_KEYBOARD) {
        dev->is_keyboard = true;
        usb_hid_set_boot_protocol(dev);

        usb_setup_packet_t setup;
        setup.bmRequestType = USB_DIR_OUT | (USB_REQTYPE_CLASS << 5) | USB_RECIP_INTERFACE;
        setup.bRequest = HID_REQ_SET_IDLE;
        setup.wValue = 0;
        setup.wIndex = dev->interface_num;
        setup.wLength = 0;
        usb_control_transfer(dev, &setup, 0, USB_DIR_OUT);
        hid_initialized = true;
        serial_printf("[usb-hid] keyboard ready slot=%d\n", dev->xhci_slot_id);
        return 0;
    }

    if (dev->protocol == USB_PROTOCOL_MOUSE || dev->protocol == 0) {
        uint8_t rdesc[HID_REPORT_DESC_MAX];
        int rlen = usb_hid_fetch_report_desc(dev, rdesc, (int)sizeof(rdesc));

        usb_hid_mouse_layout_t layout;
        memset(&layout, 0, sizeof(layout));
        bool parsed_ok = (rlen > 0 && usb_hid_parse_report_desc(rdesc, rlen, &layout) == 0);

        if (dev->protocol == 0) {
            if (!parsed_ok) {
                dev->is_mouse = false;
                return -1;
            }
            dev->is_mouse = true;
            dev->hid_mouse = layout;
            dev->hid_use_report_protocol = true;
            dev->hid_prev_buttons = 0;
            (void)usb_hid_set_protocol(dev, HID_PROTOCOL_REPORT);
        } else {
            dev->is_mouse = true;
            dev->hid_prev_buttons = 0;
            if (parsed_ok) dev->hid_mouse = layout;
            else memset(&dev->hid_mouse, 0, sizeof(dev->hid_mouse));

            if (parsed_ok && layout.has_report_id) {
                dev->hid_use_report_protocol = true;
                (void)usb_hid_set_protocol(dev, HID_PROTOCOL_REPORT);
            } else if (usb_hid_set_protocol(dev, HID_PROTOCOL_BOOT) == 0) {
                dev->hid_use_report_protocol = false;
            } else {
                (void)usb_hid_set_protocol(dev, HID_PROTOCOL_REPORT);
                dev->hid_use_report_protocol = parsed_ok;
            }
        }

        usb_setup_packet_t setup;
        setup.bmRequestType = USB_DIR_OUT | (USB_REQTYPE_CLASS << 5) | USB_RECIP_INTERFACE;
        setup.bRequest = HID_REQ_SET_IDLE;
        setup.wValue = 0;
        setup.wIndex = dev->interface_num;
        setup.wLength = 0;
        (void)usb_control_transfer(dev, &setup, 0, USB_DIR_OUT);

        hid_initialized = true;
        serial_printf("[usb-hid] mouse ready slot=%d if=%u proto=%u mode=%s rid=%d(%u) x=%u@%u y=%u@%u w=%u@%u len=%u\n",
                      dev->xhci_slot_id, (unsigned)dev->interface_num, (unsigned)dev->protocol,
                      dev->hid_use_report_protocol ? "report" : "boot",
                      dev->hid_mouse.has_report_id ? 1 : 0, (unsigned)dev->hid_mouse.mouse_report_id,
                      (unsigned)dev->hid_mouse.x_bit_width, (unsigned)dev->hid_mouse.x_bit_off,
                      (unsigned)dev->hid_mouse.y_bit_width, (unsigned)dev->hid_mouse.y_bit_off,
                      (unsigned)dev->hid_mouse.wheel_bit_width, (unsigned)dev->hid_mouse.wheel_bit_off,
                      (unsigned)dev->hid_mouse.report_byte_len);
        return 0;
    }

    return -1;
}

int usb_hid_init(void) {
    int found = 0;

#ifdef ARCTIAN_KERNEL_SELFTESTS
    usb_hid_selftest();
#endif
    kernel_debug("USB HID: Cihazlar taranıyor...");

    for (int i = 0; i < usb_device_count; i++) {
        if (usb_hid_init_device(&usb_devices[i]) == 0)
            found++;
    }

    hid_initialized = (found > 0);
    kernel_debug("USB HID: %d cihaz başlatıldı", found);

    if (!hid_task_started) {
        sched_tid_t tid = sched_spawn("usbhid", usb_hid_poll_task, 0);
        if (tid > 0) {
            sched_mark_freeze_exempt(tid, 1);
            sched_enqueue_cpu(0, tid);
            hid_task_started = true;
        }
    }

    return (found > 0) ? 0 : -1;
}

void usb_hid_poll(void) {
    usb_poll_all();
}

int usb_hid_keyboard_count(void) {
    int count = 0;
    for (int i = 0; i < usb_device_count; i++) {
        if (usb_devices[i].class_code == USB_CLASS_HID &&
            (usb_devices[i].is_keyboard || usb_devices[i].protocol == USB_PROTOCOL_KEYBOARD) &&
            usb_devices[i].state == USB_DEVSTATE_CONFIGURED)
            count++;
    }
    return count;
}

int usb_hid_mouse_count(void) {
    int count = 0;
    for (int i = 0; i < usb_device_count; i++) {
        if (usb_devices[i].class_code == USB_CLASS_HID &&
            (usb_devices[i].is_mouse || usb_devices[i].protocol == USB_PROTOCOL_MOUSE) &&
            usb_devices[i].state == USB_DEVSTATE_CONFIGURED)
            count++;
    }
    return count;
}

bool usb_hid_has_keyboard(void) {
    return usb_hid_keyboard_count() > 0;
}

bool usb_hid_has_mouse(void) {
    return usb_hid_mouse_count() > 0;
}

int usb_hid_set_protocol(usb_device_t *dev, uint16_t protocol) {
    if (!dev || dev->class_code != USB_CLASS_HID) return -1;

    usb_setup_packet_t setup;
    setup.bmRequestType = USB_DIR_OUT | (USB_REQTYPE_CLASS << 5) | USB_RECIP_INTERFACE;
    setup.bRequest = HID_REQ_SET_PROTOCOL;
    setup.wValue = protocol;
    setup.wIndex = dev->interface_num;
    setup.wLength = 0;
    return usb_control_transfer(dev, &setup, 0, USB_DIR_OUT);
}

void usb_hid_set_boot_protocol(usb_device_t *dev) {
    (void)usb_hid_set_protocol(dev, HID_PROTOCOL_BOOT);
}
