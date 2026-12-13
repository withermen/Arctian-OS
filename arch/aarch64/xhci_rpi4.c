#include "arch.h"

/* =========================================================================
 * BCM2711 PCIe Root Complex (0xFD500000) & VL805 xHCI (01:00.0)
 * + USB Hub & Composite HID Mouse/Keyboard Driver for Raspberry Pi 4
 * ========================================================================= */

/* BCM2711 PCIe RC Register Offsets */
#define PCIE_CFG_ID                       0x0000UL
#define PCIE_CFG_CMD                      0x0004UL
#define PCIE_CFG_PRI_SEC_SUB_BUS          0x0018UL
#define PCIE_CFG_MEM_BASE_LIMIT           0x0020UL
#define PCIE_CFG_PRIV1_ID_VAL3            0x043CUL

#define PCIE_MISC_MISC_CTRL               0x4008UL
#define PCIE_MISC_CPU_2_PCIE_WIN0_LO      0x400CUL
#define PCIE_MISC_CPU_2_PCIE_WIN0_HI      0x4010UL
#define PCIE_MISC_RC_BAR1_CONFIG_LO       0x402CUL
#define PCIE_MISC_RC_BAR2_CONFIG_LO       0x4034UL
#define PCIE_MISC_RC_BAR2_CONFIG_HI       0x4038UL
#define PCIE_MISC_RC_BAR3_CONFIG_LO       0x403CUL
#define PCIE_MISC_PCIE_CTRL               0x4064UL
#define PCIE_MISC_PCIE_STATUS             0x4068UL
#define PCIE_MISC_CPU_2_PCIE_WIN0_BASE_LM 0x4070UL
#define PCIE_MISC_CPU_2_PCIE_WIN0_BASE_HI 0x4080UL
#define PCIE_MISC_CPU_2_PCIE_WIN0_LIM_HI  0x4084UL
#define PCIE_MISC_UBUS_BAR2_REMAP         0x40B4UL
#define PCIE_MISC_UBUS_BAR2_REMAP_HI      0x40B8UL
#define PCIE_MISC_HARD_DEBUG              0x4204UL

#define PCIE_EXT_CFG_DATA                 0x8000UL
#define PCIE_EXT_CFG_INDEX                0x9000UL
#define PCIE_RGR1_SW_INIT_1               0x9210UL

#define PCIE_OUTBOUND_CPU_BASE            0x600000000ULL
#define PCIE_OUTBOUND_BUS_BASE            0xC0000000U
#define PCIE_VL805_BDF                    ((1U << 20) | (0U << 15) | (0U << 12))
#define MBOX_TAG_NOTIFY_XHCI_RESET        0x00030058U

/* xHCI Capability Registers */
#define XHCI_CAPLENGTH                    0x00U
#define XHCI_HCSPARAMS1                   0x04U
#define XHCI_HCSPARAMS2                   0x08U
#define XHCI_HCCPARAMS1                   0x10U
#define XHCI_DBOFF                        0x14U
#define XHCI_RTSOFF                       0x18U

/* xHCI Operational Registers */
#define XHCI_USBCMD                       0x00U
#define XHCI_USBSTS                       0x04U
#define XHCI_CRCR                         0x18U
#define XHCI_DCBAAP                       0x30U
#define XHCI_CONFIG                       0x38U

#define XHCI_CMD_RUN_STOP                 (1U << 0)
#define XHCI_CMD_HC_RESET                 (1U << 1)

#define XHCI_STS_HCH                      (1U << 0)
#define XHCI_STS_CNR                      (1U << 11)

/* xHCI Port Registers */
#define XHCI_PORTSC                       0x00U
#define XHCI_PORTSC_CCS                   (1U << 0)
#define XHCI_PORTSC_PED                   (1U << 1)
#define XHCI_PORTSC_RESET                 (1U << 4)
#define XHCI_PORTSC_PP                    (1U << 9)
#define XHCI_PORTSC_SPD_SHIFT             10U
#define XHCI_PORTSC_SPD_MASK              (0x0FU << 10)
#define XHCI_PORTSC_CSC                   (1U << 17)
#define XHCI_PORTSC_PEC                   (1U << 18)
#define XHCI_PORTSC_WRC                   (1U << 19)
#define XHCI_PORTSC_OCC                   (1U << 20)
#define XHCI_PORTSC_PRC                   (1U << 21)
#define XHCI_PORTSC_PLC                   (1U << 22)
#define XHCI_PORTSC_CEC                   (1U << 23)
#define XHCI_PORTSC_WPR                   (1U << 31)
#define XHCI_PORTSC_RW1C_MASK             (XHCI_PORTSC_CSC | XHCI_PORTSC_PEC | XHCI_PORTSC_WRC | \
                                           XHCI_PORTSC_OCC | XHCI_PORTSC_PRC | XHCI_PORTSC_PLC | \
                                           XHCI_PORTSC_CEC)

/* xHCI Runtime Interrupter 0 Registers */
#define XHCI_IR0_IMAN                     0x20U
#define XHCI_IR0_IMOD                     0x24U
#define XHCI_IR0_ERSTSZ                   0x28U
#define XHCI_IR0_ERSTBA                   0x30U
#define XHCI_IR0_ERDP                     0x38U

/* xHCI TRB Types & Flags */
#define TRB_NORMAL                        1U
#define TRB_SETUP                         2U
#define TRB_DATA                          3U
#define TRB_STATUS                        4U
#define TRB_LINK                          6U
#define TRB_ENABLE_SLOT                   9U
#define TRB_DISABLE_SLOT                  10U
#define TRB_ADDRESS_DEV                   11U
#define TRB_CONFIGURE_EP                  12U
#define TRB_EVAL_CONTEXT                  13U
#define TRB_RESET_EP                      14U
#define TRB_SET_TR_DEQUEUE                16U
#define TRB_EVT_TRANSFER                  32U
#define TRB_EVT_CMD_COMP                  33U
#define TRB_EVT_PORT_CHG                  34U

#define TRB_CYCLE                         (1U << 0)
#define TRB_TC                            (1U << 1)
#define TRB_ISP                           (1U << 2)
#define TRB_IOC                           (1U << 5)
#define TRB_IDT                           (1U << 6)

#define CC_SUCCESS                        1U
#define CC_STALL                          6U
#define CC_SHORT_PACKET                   13U

/* USB Standard / Class Constants */
#define USB_DIR_OUT                       0
#define USB_DIR_IN                        1

#define USB_REQ_GET_STATUS                0x00U
#define USB_REQ_CLEAR_FEATURE             0x01U
#define USB_REQ_SET_FEATURE               0x03U
#define USB_REQ_GET_DESCRIPTOR            0x06U
#define USB_REQ_SET_CONFIGURATION         0x09U

#define USB_DESC_DEVICE                   0x01U
#define USB_DESC_CONFIG                   0x02U
#define USB_DESC_INTERFACE                0x04U
#define USB_DESC_ENDPOINT                 0x05U
#define USB_DESC_HID                      0x21U
#define USB_DESC_REPORT                   0x22U
#define USB_DESC_HUB                      0x29U

#define USB_CLASS_HID                     0x03U
#define USB_CLASS_HUB                     0x09U
#define USB_PROTO_KBD                     0x01U
#define USB_PROTO_MOUSE                   0x02U

#define HID_REQ_SET_PROTOCOL              0x0BU
#define HID_REQ_SET_IDLE                  0x0AU
#define HID_PROTOCOL_BOOT                 0U
#define HID_PROTOCOL_REPORT               1U

#define HUB_FEAT_PORT_RESET               4U
#define HUB_FEAT_PORT_POWER               8U
#define HUB_FEAT_C_PORT_CONN              16U
#define HUB_FEAT_C_PORT_RESET             20U

#define MAX_SLOTS                         16
#define MAX_PORTS                         16
#define MAX_DCI                           32
#define RING_TRBS                         128
#define DMA_BUF_SZ                        4096
#define MAX_HID_DEVS                      8
#define MAX_HUBS                          4
#define MAX_IFACES                        8
#define MAX_EPS                           8
#define HID_RDESC_MAX                     512

typedef struct __attribute__((packed)) {
    uint64_t ptr;
    uint32_t status;
    uint32_t control;
} xhci_trb_t;

typedef struct __attribute__((packed)) {
    uint64_t ring_seg_base;
    uint32_t ring_seg_size;
    uint32_t rsvd;
} xhci_erst_entry_t;

typedef struct __attribute__((packed)) {
    uint8_t  bmRequestType;
    uint8_t  bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
} usb_setup_t;

typedef struct __attribute__((packed)) {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint16_t bcdUSB;
    uint8_t  bDeviceClass;
    uint8_t  bDeviceSubClass;
    uint8_t  bDeviceProtocol;
    uint8_t  bMaxPacketSize0;
    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;
    uint8_t  iManufacturer;
    uint8_t  iProduct;
    uint8_t  iSerialNumber;
    uint8_t  bNumConfigurations;
} usb_dev_desc_t;

typedef struct __attribute__((packed)) {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint16_t wTotalLength;
    uint8_t  bNumInterfaces;
    uint8_t  bConfigurationValue;
    uint8_t  iConfiguration;
    uint8_t  bmAttributes;
    uint8_t  bMaxPower;
} usb_cfg_desc_t;

typedef struct __attribute__((packed)) {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bInterfaceNumber;
    uint8_t bAlternateSetting;
    uint8_t bNumEndpoints;
    uint8_t bInterfaceClass;
    uint8_t bInterfaceSubClass;
    uint8_t bInterfaceProtocol;
    uint8_t iInterface;
} usb_ifc_desc_t;

typedef struct __attribute__((packed)) {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint8_t  bEndpointAddress;
    uint8_t  bmAttributes;
    uint16_t wMaxPacketSize;
    uint8_t  bInterval;
} usb_ep_desc_t;

typedef struct {
    xhci_trb_t *ring;
    uint64_t    phys;
    int         cycle;
    int         enq;
} xhci_ring_t;

typedef struct {
    int      valid;
    int      has_report_id;
    uint8_t  mouse_report_id;
    uint16_t report_byte_len;
    int      has_buttons;
    uint16_t btn_bit_off;
    uint8_t  btn_bit_width;
    int      has_x;
    int      x_is_rel;
    int      x_is_signed;
    uint16_t x_bit_off;
    uint8_t  x_bit_width;
    int32_t  x_log_min;
    int32_t  x_log_max;
    int      has_y;
    int      y_is_rel;
    int      y_is_signed;
    uint16_t y_bit_off;
    uint8_t  y_bit_width;
    int32_t  y_log_min;
    int32_t  y_log_max;
    int      has_wheel;
    int      wheel_is_signed;
    uint16_t wheel_bit_off;
    uint8_t  wheel_bit_width;
} hid_mouse_layout_t;

#define HID_KIND_NONE  0
#define HID_KIND_MOUSE 1
#define HID_KIND_KBD   2

typedef struct {
    int                active;
    int                kind;
    int                slot_id;
    int                dci;
    int                mps;
    int                req_len;
    uint8_t            iface_num;
    uint8_t            protocol;
    int                use_report_proto;
    hid_mouse_layout_t mouse;
    uint8_t            prev_buttons;
    int                kbd_has_report_id;
    uint8_t            kbd_report_id;
    uint8_t            prev_mod;
    uint8_t            prev_keys[6];
    int                armed;
} hid_dev_t;

typedef struct {
    int      active;
    int      slot_id;
    int      root_port;      /* 0-based root port */
    int      speed;          /* xHCI speed of hub */
    uint32_t route_str;      /* Route string to this hub */
    uint8_t  num_ports;
    uint8_t  depth;          /* 1 = attached to root port */
    int      port_slot[16];  /* 1-based hub port -> child slot_id or -1 */
} usb_hub_t;

/* Aligned DMA allocations */
static uint64_t          s_dcbaap[MAX_SLOTS + 1] __attribute__((aligned(64)));
static uint8_t           s_dev_ctx[MAX_SLOTS][64 * 32] __attribute__((aligned(64)));
static uint8_t           s_input_ctx[64 * 33] __attribute__((aligned(64)));
static xhci_trb_t        s_cmd_ring_buf[RING_TRBS] __attribute__((aligned(4096)));
static xhci_trb_t        s_evt_ring_buf[RING_TRBS] __attribute__((aligned(4096)));
static xhci_erst_entry_t s_erst[1] __attribute__((aligned(64)));
static uint8_t           s_ctrl_dma[DMA_BUF_SZ] __attribute__((aligned(4096)));
static xhci_trb_t        s_ep_ring_pool[MAX_SLOTS][MAX_DCI][RING_TRBS] __attribute__((aligned(4096)));
static uint8_t           s_intr_buf[MAX_HID_DEVS][64] __attribute__((aligned(64)));

static xhci_ring_t s_cmd_ring;
static xhci_ring_t s_ep_rings[MAX_SLOTS][MAX_DCI];
static int         s_ep_ring_init[MAX_SLOTS][MAX_DCI];

static struct {
    int      ready;
    uint64_t cap_base;
    uint64_t op_base;
    uint64_t port_base;
    uint64_t db_base;
    uint64_t rt_base;
    int      n_slots;
    int      n_ports;
    int      csz;
    int      ppc;
    uint8_t  port_proto[MAX_PORTS];

    int      evt_cycle;
    int      evt_idx;

    volatile int      cmd_done;
    volatile uint8_t  cmd_cc;
    volatile uint8_t  cmd_slot;

    volatile int      xfer_done[MAX_SLOTS][MAX_DCI];
    volatile uint8_t  xfer_cc[MAX_SLOTS][MAX_DCI];
    volatile uint32_t xfer_res[MAX_SLOTS][MAX_DCI];

    int      root_slot[MAX_PORTS];
    int      slot_active[MAX_SLOTS];
} s_xhci;

static hid_dev_t s_hids[MAX_HID_DEVS];
static usb_hub_t s_hubs[MAX_HUBS];
static int       s_cur_x = 640;
static int       s_cur_y = 360;
static int       s_cur_init = 0;
static int       s_caps_lock = 0;
static uint64_t  s_last_poll_us = 0;
static uint64_t  s_last_hp_ms = 0;

/* =========================================================================
 * Low-level MMIO & PCIe RC Helpers
 * ========================================================================= */

static inline uint32_t rc_r32(uintptr_t off) {
    return mmio_read32(BCM2711_PCIE_RC_BASE + off);
}

static inline void rc_w32(uintptr_t off, uint32_t v) {
    mmio_write32(BCM2711_PCIE_RC_BASE + off, v);
}

static inline uint32_t pcie_dev_r32(uint32_t bdf, uint32_t off) {
    rc_w32(PCIE_EXT_CFG_INDEX, bdf);
    return rc_r32(PCIE_EXT_CFG_DATA + (off & 0xFFCU));
}

static inline void pcie_dev_w32(uint32_t bdf, uint32_t off, uint32_t v) {
    rc_w32(PCIE_EXT_CFG_INDEX, bdf);
    rc_w32(PCIE_EXT_CFG_DATA + (off & 0xFFCU), v);
}

static inline uint32_t x_r32(uint64_t base, uint32_t off) {
    return mmio_read32((uintptr_t)(base + off));
}

static inline void x_w32(uint64_t base, uint32_t off, uint32_t v) {
    mmio_write32((uintptr_t)(base + off), v);
}

static inline void x_w64(uint64_t base, uint32_t off, uint64_t v) {
    mmio_write32((uintptr_t)(base + off), (uint32_t)(v & 0xFFFFFFFFU));
    mmio_write32((uintptr_t)(base + off + 4U), (uint32_t)(v >> 32));
}

static inline uint32_t x_op_r32(uint32_t off) { return x_r32(s_xhci.op_base, off); }
static inline void     x_op_w32(uint32_t off, uint32_t v) { x_w32(s_xhci.op_base, off, v); }
static inline void     x_op_w64(uint32_t off, uint64_t v) { x_w64(s_xhci.op_base, off, v); }

static inline uint32_t x_port_r32(int p, uint32_t off) {
    return x_r32(s_xhci.port_base, (uint32_t)p * 0x10U + off);
}

static inline void x_port_w32(int p, uint32_t off, uint32_t v) {
    x_w32(s_xhci.port_base, (uint32_t)p * 0x10U + off, v);
}

static inline void x_doorbell(int slot, int target) {
    dsb();
    x_w32(s_xhci.db_base, (uint32_t)slot * 4U, (uint32_t)(target & 0xFF));
}

static int x_wait_op_mask(uint32_t reg, uint32_t mask, uint32_t want, int timeout_ms) {
    int steps = timeout_ms * 10;
    while (steps-- > 0) {
        if ((x_op_r32(reg) & mask) == want) {
            return 0;
        }
        udelay(100);
    }
    return -1;
}

static inline uint32_t ctx_stride(void) { return s_xhci.csz ? 64U : 32U; }
static inline uint32_t *ictx_ctrl(void) { return (uint32_t *)s_input_ctx; }
static inline uint32_t *ictx_slot(void) { return (uint32_t *)(s_input_ctx + ctx_stride()); }
static inline uint32_t *ictx_ep(int dci) {
    return (uint32_t *)(s_input_ctx + (uint32_t)(dci + 1) * ctx_stride());
}
static inline uint32_t *dctx_slot(int slot_id) {
    return (uint32_t *)s_dev_ctx[slot_id];
}
static inline uint32_t *dctx_ep(int slot_id, int dci) {
    return (uint32_t *)(s_dev_ctx[slot_id] + (uint32_t)dci * ctx_stride());
}

static int mbox_notify_vl805_reset(uint32_t dev_addr) {
    kmemset((void *)mbox_buf, 0, sizeof(mbox_buf));
    mbox_buf[0] = 8U * 4U;
    mbox_buf[1] = 0U;
    mbox_buf[2] = MBOX_TAG_NOTIFY_XHCI_RESET;
    mbox_buf[3] = 4U;
    mbox_buf[4] = 4U;
    mbox_buf[5] = dev_addr;
    mbox_buf[6] = 0U;
    mbox_buf[7] = 0U;
    if (!mbox_call(MBOX_CH_PROP)) {
        return -1;
    }
    return 0;
}

static int bcm2711_pcie_init(void) {
    uint32_t rc_id = 0;
    if (!arch_safe_read32(BCM2711_PCIE_RC_BASE + PCIE_CFG_ID, &rc_id) ||
        rc_id == 0U || rc_id == 0xFFFFFFFFU) {
        uart_printf("[xhci-rpi4] PCIe RC offline (QEMU)\n");
        return -1;
    }

    uart_printf("[xhci-rpi4] BCM2711 PCIe RC ID=0x%08x\n", rc_id);

    /* Assert bridge sw_init and PERST# */
    rc_w32(PCIE_RGR1_SW_INIT_1, rc_r32(PCIE_RGR1_SW_INIT_1) | 0x02U);
    rc_w32(PCIE_MISC_PCIE_CTRL, rc_r32(PCIE_MISC_PCIE_CTRL) & ~0x04U);

    /* Power up SerDes out of IDDQ */
    rc_w32(PCIE_MISC_HARD_DEBUG, rc_r32(PCIE_MISC_HARD_DEBUG) & ~0x08000000U);
    udelay(200);

    /* Deassert bridge sw_init */
    rc_w32(PCIE_RGR1_SW_INIT_1, rc_r32(PCIE_RGR1_SW_INIT_1) & ~0x02U);
    udelay(200);

    /* Configure SCB access, UR mode, 128B burst, 4GB inbound SCB0 size (0x11) */
    uint32_t misc = rc_r32(PCIE_MISC_MISC_CTRL);
    misc &= ~((3U << 20) | (0x1FU << 27));
    misc |= (1U << 12) | (1U << 13) | (0x11U << 27);
    rc_w32(PCIE_MISC_MISC_CTRL, misc);

    /* Inbound DMA window (RC BAR2): PCIe 0x00000000 -> CPU 0x00000000, size 4GB */
    rc_w32(PCIE_MISC_RC_BAR1_CONFIG_LO, 0U);
    rc_w32(PCIE_MISC_RC_BAR2_CONFIG_LO, 0x11U);
    rc_w32(PCIE_MISC_RC_BAR2_CONFIG_HI, 0U);
    rc_w32(PCIE_MISC_UBUS_BAR2_REMAP, 1U);
    rc_w32(PCIE_MISC_UBUS_BAR2_REMAP_HI, 0U);
    rc_w32(PCIE_MISC_RC_BAR3_CONFIG_LO, 0U);

    /* Outbound Window 0: CPU 0x600000000..0x63FFFFFFF -> PCIe 0xC0000000..0xFFFFFFFF */
    rc_w32(PCIE_MISC_CPU_2_PCIE_WIN0_LO, PCIE_OUTBOUND_BUS_BASE);
    rc_w32(PCIE_MISC_CPU_2_PCIE_WIN0_HI, 0U);
    rc_w32(PCIE_MISC_CPU_2_PCIE_WIN0_BASE_LM, 0x3FF00000U);
    rc_w32(PCIE_MISC_CPU_2_PCIE_WIN0_BASE_HI, 6U);
    rc_w32(PCIE_MISC_CPU_2_PCIE_WIN0_LIM_HI, 6U);

    /* Set Root Complex Class Code to PCI-to-PCI Bridge (0x060400) */
    rc_w32(PCIE_CFG_PRIV1_ID_VAL3, 0x00060400U);

    /* Deassert PERST# to bring up VL805 */
    rc_w32(PCIE_MISC_PCIE_CTRL, rc_r32(PCIE_MISC_PCIE_CTRL) | 0x04U);

    uint32_t st = 0;
    int link_up = 0;
    for (int t = 0; t < 1500; t++) {
        st = rc_r32(PCIE_MISC_PCIE_STATUS);
        if ((st & 0x30U) == 0x30U) {
            link_up = 1;
            break;
        }
        udelay(100);
    }
    if (!link_up) {
        uart_printf("[xhci-rpi4] PCIe link down (status=0x%08x)\n", st);
        return -1;
    }

    /* Configure RC Type 1 bridge buses (0 -> 1..1) and memory window (0xC0000000..0xCFFFFFFF) */
    rc_w32(PCIE_CFG_PRI_SEC_SUB_BUS, 0x00010100U);
    rc_w32(PCIE_CFG_MEM_BASE_LIMIT, 0xCFF0C000U);
    rc_w32(PCIE_CFG_CMD, rc_r32(PCIE_CFG_CMD) | 0x0006U);

    uint32_t vl_id = pcie_dev_r32(PCIE_VL805_BDF, 0x00U);
    if (vl_id == 0U || vl_id == 0xFFFFFFFFU) {
        uart_printf("[xhci-rpi4] VL805 not found at 01:00.0 (id=0x%08x)\n", vl_id);
        return -1;
    }

    /* Ask VideoCore firmware to load/verify VL805 MCU firmware */
    (void)mbox_notify_vl805_reset(PCIE_VL805_BDF);
    msleep(10);

    /* Program VL805 (01:00.0) BAR0 = 0xC0000000 and enable Memory + Bus Master (CMD |= 0x06) */
    uint32_t bar0_orig = pcie_dev_r32(PCIE_VL805_BDF, 0x10U);
    uint32_t cmd = pcie_dev_r32(PCIE_VL805_BDF, 0x04U);
    pcie_dev_w32(PCIE_VL805_BDF, 0x04U, cmd & ~0x06U);
    pcie_dev_w32(PCIE_VL805_BDF, 0x10U, PCIE_OUTBOUND_BUS_BASE);
    if ((bar0_orig & 0x06U) == 0x04U) {
        pcie_dev_w32(PCIE_VL805_BDF, 0x14U, 0U);
    }
    pcie_dev_w32(PCIE_VL805_BDF, 0x04U, cmd | 0x06U);
    dsb();

    uint32_t cap0 = 0;
    if (!arch_safe_read32((uintptr_t)PCIE_OUTBOUND_CPU_BASE, &cap0) ||
        cap0 == 0U || cap0 == 0xFFFFFFFFU) {
        uart_printf("[xhci-rpi4] VL805 MMIO probe failed at 0x%09lx\n", PCIE_OUTBOUND_CPU_BASE);
        return -1;
    }

    uart_printf("[xhci-rpi4] VL805 01:00.0 ID=0x%08x BAR0=0x%08x -> CPU 0x%09lx\n",
                vl_id, PCIE_OUTBOUND_BUS_BASE, PCIE_OUTBOUND_CPU_BASE);
    return 0;
}

/* =========================================================================
 * xHCI Ring, Event & Command Engine (with AArch64 DMA cache maintenance)
 * ========================================================================= */

static void xhci_ring_init(xhci_ring_t *r, xhci_trb_t *buf) {
    kmemset(buf, 0, sizeof(xhci_trb_t) * RING_TRBS);
    r->ring = buf;
    r->phys = (uint64_t)(uintptr_t)buf;
    r->cycle = 1;
    r->enq = 0;
    buf[RING_TRBS - 1].ptr = r->phys;
    buf[RING_TRBS - 1].status = 0U;
    buf[RING_TRBS - 1].control = (TRB_LINK << 10) | TRB_TC | TRB_CYCLE;
    dcache_clean(buf, sizeof(xhci_trb_t) * RING_TRBS);
}

static void xhci_ring_push(xhci_ring_t *r, uint64_t ptr, uint32_t status, uint32_t ctrl) {
    int idx = r->enq;
    xhci_trb_t *slot = &r->ring[idx];
    slot->ptr = ptr;
    slot->status = status;
    dmb();
    slot->control = (ctrl & ~TRB_CYCLE) | (r->cycle ? TRB_CYCLE : 0U);
    dcache_clean(slot, sizeof(xhci_trb_t));

    r->enq++;
    if (r->enq >= RING_TRBS - 1) {
        xhci_trb_t *lnk = &r->ring[RING_TRBS - 1];
        lnk->ptr = r->phys;
        lnk->status = 0U;
        dmb();
        lnk->control = (TRB_LINK << 10) | TRB_TC | (r->cycle ? TRB_CYCLE : 0U);
        dcache_clean(lnk, sizeof(xhci_trb_t));
        r->enq = 0;
        r->cycle = !r->cycle;
    }
}

static int xhci_ensure_ep_ring(int slot_id, int dci) {
    if (slot_id <= 0 || slot_id >= MAX_SLOTS || dci <= 0 || dci >= MAX_DCI) {
        return -1;
    }
    if (!s_ep_ring_init[slot_id][dci]) {
        xhci_ring_init(&s_ep_rings[slot_id][dci], s_ep_ring_pool[slot_id][dci]);
        s_ep_ring_init[slot_id][dci] = 1;
    }
    return 0;
}

static void xhci_poll_events(void) {
    int limit = RING_TRBS * 2;
    while (limit-- > 0) {
        xhci_trb_t *evt = &s_evt_ring_buf[s_xhci.evt_idx];
        dcache_clean_inv(evt, sizeof(xhci_trb_t));

        uint32_t ctrl = evt->control;
        if ((ctrl & TRB_CYCLE) != (uint32_t)(s_xhci.evt_cycle ? 1U : 0U)) {
            break;
        }
        dmb();

        uint32_t status = evt->status;
        uint32_t trb_type = (ctrl >> 10) & 0x3FU;
        uint8_t cc = (uint8_t)((status >> 24) & 0xFFU);
        uint32_t res = status & 0xFFFFFFU;
        uint8_t slot = (uint8_t)((ctrl >> 24) & 0xFFU);
        uint8_t ep_dci = (uint8_t)((ctrl >> 16) & 0x1FU);

        if (trb_type == TRB_EVT_CMD_COMP) {
            s_xhci.cmd_cc = cc;
            s_xhci.cmd_slot = slot;
            s_xhci.cmd_done = 1;
        } else if (trb_type == TRB_EVT_TRANSFER) {
            if (slot < MAX_SLOTS && ep_dci < MAX_DCI) {
                s_xhci.xfer_cc[slot][ep_dci] = cc;
                s_xhci.xfer_res[slot][ep_dci] = res;
                s_xhci.xfer_done[slot][ep_dci] = 1;
            }
        }

        s_xhci.evt_idx++;
        if (s_xhci.evt_idx >= RING_TRBS) {
            s_xhci.evt_idx = 0;
            s_xhci.evt_cycle = !s_xhci.evt_cycle;
        }
        uint64_t erdp = (uint64_t)(uintptr_t)&s_evt_ring_buf[s_xhci.evt_idx];
        x_w64(s_xhci.rt_base, XHCI_IR0_ERDP, erdp | (1ULL << 3));
    }
}

static int xhci_send_cmd(uint64_t ptr, uint32_t status, uint32_t ctrl, uint8_t *slot_out) {
    s_xhci.cmd_done = 0;
    s_xhci.cmd_cc = 0;
    s_xhci.cmd_slot = 0;

    xhci_ring_push(&s_cmd_ring, ptr, status, ctrl);
    x_doorbell(0, 0);

    for (int t = 0; t < 25000; t++) {
        xhci_poll_events();
        if (s_xhci.cmd_done) {
            if (slot_out) {
                *slot_out = s_xhci.cmd_slot;
            }
            return (s_xhci.cmd_cc == CC_SUCCESS) ? 0 : -1;
        }
        udelay(20);
    }
    return -1;
}

static int xhci_reset_endpoint(int slot_id, int dci) {
    uint32_t ctrl = ((uint32_t)slot_id << 24) | ((uint32_t)dci << 16) | (TRB_RESET_EP << 10);
    if (xhci_send_cmd(0, 0, ctrl, NULL) != 0) {
        return -1;
    }
    xhci_ring_t *r = &s_ep_rings[slot_id][dci];
    uint64_t dq = r->phys + (uint64_t)r->enq * sizeof(xhci_trb_t);
    if (r->cycle) {
        dq |= 1ULL;
    }
    uint32_t dq_ctrl = ((uint32_t)slot_id << 24) | ((uint32_t)dci << 16) | (TRB_SET_TR_DEQUEUE << 10);
    return xhci_send_cmd(dq, 0, dq_ctrl, NULL);
}

static int xhci_enable_slot(void) {
    uint8_t slot = 0;
    if (xhci_send_cmd(0, 0, (TRB_ENABLE_SLOT << 10), &slot) != 0) {
        return -1;
    }
    if (slot == 0 || slot >= MAX_SLOTS) {
        return -1;
    }
    s_xhci.slot_active[slot] = 1;
    return (int)slot;
}

static void xhci_disable_slot(int slot_id) {
    if (slot_id <= 0 || slot_id >= MAX_SLOTS) {
        return;
    }
    for (int i = 0; i < MAX_HID_DEVS; i++) {
        if (s_hids[i].active && s_hids[i].slot_id == slot_id) {
            s_hids[i].active = 0;
        }
    }
    for (int h = 0; h < MAX_HUBS; h++) {
        if (s_hubs[h].active && s_hubs[h].slot_id == slot_id) {
            s_hubs[h].active = 0;
        }
    }
    (void)xhci_send_cmd(0, 0, ((uint32_t)slot_id << 24) | (TRB_DISABLE_SLOT << 10), NULL);
    s_xhci.slot_active[slot_id] = 0;
    s_dcbaap[slot_id] = 0ULL;
    dcache_clean(&s_dcbaap[slot_id], sizeof(uint64_t));
    for (int dci = 0; dci < MAX_DCI; dci++) {
        s_ep_ring_init[slot_id][dci] = 0;
        s_xhci.xfer_done[slot_id][dci] = 0;
    }
}

static int xhci_address_device(int slot_id, int root_port, uint32_t route_str,
                               int xhci_spd, uint16_t ep0_mps,
                               int parent_hub_slot, int parent_hub_port) {
    if (xhci_ensure_ep_ring(slot_id, 1) != 0) {
        return -1;
    }

    kmemset(s_dev_ctx[slot_id], 0, sizeof(s_dev_ctx[slot_id]));
    dcache_clean_inv(s_dev_ctx[slot_id], sizeof(s_dev_ctx[slot_id]));
    s_dcbaap[slot_id] = (uint64_t)(uintptr_t)s_dev_ctx[slot_id];
    dcache_clean(&s_dcbaap[slot_id], sizeof(uint64_t));

    kmemset(s_input_ctx, 0, sizeof(s_input_ctx));
    uint32_t *ic = ictx_ctrl();
    ic[0] = 0U;
    ic[1] = (1U << 0) | (1U << 1);

    uint32_t *sc = ictx_slot();
    sc[0] = (route_str & 0xFFFFFU) | ((uint32_t)(xhci_spd & 0x0F) << 20) | (1U << 27);
    sc[1] = ((uint32_t)(root_port + 1) << 16);
    if (parent_hub_slot > 0 && parent_hub_port > 0) {
        sc[2] = ((uint32_t)parent_hub_slot & 0xFFU) |
                (((uint32_t)parent_hub_port & 0xFFU) << 8);
    }

    uint32_t *ep0 = ictx_ep(1);
    uint64_t ring_phys = s_ep_rings[slot_id][1].phys;
    ep0[0] = 0U;
    ep0[1] = (3U << 1) | (4U << 3) | ((uint32_t)ep0_mps << 16);
    ep0[2] = (uint32_t)(ring_phys & 0xFFFFFFFFU) | 1U;
    ep0[3] = (uint32_t)(ring_phys >> 32);
    ep0[4] = 8U;

    dcache_clean(s_input_ctx, sizeof(s_input_ctx));
    uint32_t cmd = ((uint32_t)slot_id << 24) | (TRB_ADDRESS_DEV << 10);
    return xhci_send_cmd((uint64_t)(uintptr_t)s_input_ctx, 0, cmd, NULL);
}

static int xhci_evaluate_ep0(int slot_id, uint16_t ep0_mps) {
    dcache_clean_inv(s_dev_ctx[slot_id], sizeof(s_dev_ctx[slot_id]));
    kmemset(s_input_ctx, 0, sizeof(s_input_ctx));
    uint32_t *ic = ictx_ctrl();
    ic[0] = 0U;
    ic[1] = (1U << 1);

    uint32_t *cur_ep0 = dctx_ep(slot_id, 1);
    uint32_t *ep0 = ictx_ep(1);
    for (int i = 0; i < 8; i++) {
        ep0[i] = cur_ep0[i];
    }
    ep0[1] = (ep0[1] & 0x0000FFFFU) | ((uint32_t)ep0_mps << 16);

    dcache_clean(s_input_ctx, sizeof(s_input_ctx));
    uint32_t cmd = ((uint32_t)slot_id << 24) | (TRB_EVAL_CONTEXT << 10);
    return xhci_send_cmd((uint64_t)(uintptr_t)s_input_ctx, 0, cmd, NULL);
}

static int xhci_evaluate_hub_slot(int slot_id, uint8_t num_ports, uint8_t mtt, uint8_t ttt) {
    dcache_clean_inv(s_dev_ctx[slot_id], sizeof(s_dev_ctx[slot_id]));
    kmemset(s_input_ctx, 0, sizeof(s_input_ctx));
    uint32_t *ic = ictx_ctrl();
    ic[0] = 0U;
    ic[1] = (1U << 0);

    uint32_t *cur_sc = dctx_slot(slot_id);
    uint32_t *sc = ictx_slot();
    for (int i = 0; i < 4; i++) {
        sc[i] = cur_sc[i];
    }
    sc[0] |= (1U << 26) | ((uint32_t)(mtt ? 1U : 0U) << 25);
    sc[1] = (sc[1] & 0x00FFFFFFU) | ((uint32_t)num_ports << 24);
    sc[2] = (sc[2] & ~(3U << 16)) | (((uint32_t)ttt & 3U) << 16);

    dcache_clean(s_input_ctx, sizeof(s_input_ctx));
    uint32_t cmd = ((uint32_t)slot_id << 24) | (TRB_EVAL_CONTEXT << 10);
    return xhci_send_cmd((uint64_t)(uintptr_t)s_input_ctx, 0, cmd, NULL);
}

static uint32_t xhci_calc_interval(int xhci_spd, uint8_t ep_type, uint8_t bInterval) {
    if (ep_type == 0U || ep_type == 2U) {
        return 0U;
    }
    if (xhci_spd >= 3) {
        if (bInterval == 0U) {
            return 0U;
        }
        uint32_t v = (uint32_t)(bInterval - 1U);
        return (v > 15U) ? 15U : v;
    }
    uint32_t frames = bInterval ? (uint32_t)bInterval : 10U;
    uint32_t uf = frames * 8U;
    uint32_t k = 0;
    while ((1U << (k + 1U)) <= uf && k < 10U) {
        k++;
    }
    if (k < 3U) {
        k = 3U;
    }
    return k;
}

static int xhci_configure_endpoints(int slot_id, const usb_ep_desc_t *eps, int ep_cnt, int xhci_spd) {
    if (ep_cnt <= 0) {
        return 0;
    }
    dcache_clean_inv(s_dev_ctx[slot_id], sizeof(s_dev_ctx[slot_id]));
    kmemset(s_input_ctx, 0, sizeof(s_input_ctx));
    uint32_t *ic = ictx_ctrl();
    ic[0] = 0U;
    ic[1] = (1U << 0);

    uint32_t *cur_sc = dctx_slot(slot_id);
    uint32_t *sc = ictx_slot();
    for (int i = 0; i < 4; i++) {
        sc[i] = cur_sc[i];
    }

    int max_dci = 1;
    for (int i = 0; i < ep_cnt; i++) {
        const usb_ep_desc_t *ep = &eps[i];
        uint8_t ep_num = ep->bEndpointAddress & 0x0FU;
        if (ep_num == 0U) {
            continue;
        }
        int dir_in = (ep->bEndpointAddress & 0x80U) ? 1 : 0;
        int dci = (int)ep_num * 2 + dir_in;
        if (dci >= MAX_DCI) {
            continue;
        }
        uint8_t ep_usb = ep->bmAttributes & 0x03U;
        uint32_t x_ep_type = 0U;
        if (ep_usb == 2U) {
            x_ep_type = dir_in ? 6U : 2U;
        } else if (ep_usb == 3U) {
            x_ep_type = dir_in ? 7U : 3U;
        } else if (ep_usb == 1U) {
            x_ep_type = dir_in ? 5U : 1U;
        } else {
            continue;
        }

        if (xhci_ensure_ep_ring(slot_id, dci) != 0) {
            return -1;
        }
        uint64_t ring_phys = s_ep_rings[slot_id][dci].phys;
        uint16_t mps = ep->wMaxPacketSize & 0x07FFU;
        if (mps == 0U) {
            mps = (ep_usb == 2U) ? 64U : 8U;
        }
        uint32_t interval = xhci_calc_interval(xhci_spd, ep_usb, ep->bInterval);
        uint32_t avg_trb = (ep_usb == 2U) ? 512U : (uint32_t)mps;
        uint32_t esit = (ep_usb == 3U) ? (uint32_t)mps : 0U;

        ic[1] |= (1U << dci);
        uint32_t *epc = ictx_ep(dci);
        epc[0] = (interval << 16);
        epc[1] = (3U << 1) | (x_ep_type << 3) | ((uint32_t)mps << 16);
        epc[2] = (uint32_t)(ring_phys & 0xFFFFFFFFU) | 1U;
        epc[3] = (uint32_t)(ring_phys >> 32);
        epc[4] = avg_trb | (esit << 16);

        if (dci > max_dci) {
            max_dci = dci;
        }
    }

    if (max_dci == 1) {
        return 0;
    }
    sc[0] = (sc[0] & ~(0x1FU << 27)) | ((uint32_t)max_dci << 27);
    dcache_clean(s_input_ctx, sizeof(s_input_ctx));

    uint32_t cmd = ((uint32_t)slot_id << 24) | (TRB_CONFIGURE_EP << 10);
    return xhci_send_cmd((uint64_t)(uintptr_t)s_input_ctx, 0, cmd, NULL);
}

static int xhci_ctrl_xfer(int slot_id, const usb_setup_t *setup, uint8_t *data, int dir, int *actual_out) {
    if (!s_xhci.ready || slot_id <= 0 || slot_id >= MAX_SLOTS || !setup) {
        return -1;
    }
    if (xhci_ensure_ep_ring(slot_id, 1) != 0) {
        return -1;
    }

    uint16_t data_len = setup->wLength;
    if (data_len > DMA_BUF_SZ) {
        data_len = DMA_BUF_SZ;
    }

    uint64_t setup_imm = 0ULL;
    kmemcpy(&setup_imm, setup, 8U);

    uint32_t trt = 0U;
    if (data_len > 0 && data) {
        trt = (dir == USB_DIR_IN) ? 3U : 2U;
        if (dir == USB_DIR_OUT) {
            kmemcpy(s_ctrl_dma, data, data_len);
            dcache_clean(s_ctrl_dma, data_len);
        } else {
            kmemset(s_ctrl_dma, 0, data_len);
            dcache_clean_inv(s_ctrl_dma, data_len);
        }
    }

    xhci_ring_t *r = &s_ep_rings[slot_id][1];
    s_xhci.xfer_done[slot_id][1] = 0;

    xhci_ring_push(r, setup_imm, 8U, (TRB_SETUP << 10) | TRB_IDT | (trt << 16));
    if (data_len > 0 && data) {
        uint32_t ddir = (dir == USB_DIR_IN) ? (1U << 16) : 0U;
        uint32_t disp = (dir == USB_DIR_IN) ? TRB_ISP : 0U;
        xhci_ring_push(r, (uint64_t)(uintptr_t)s_ctrl_dma, (uint32_t)data_len,
                       (TRB_DATA << 10) | ddir | disp);
    }
    uint32_t sdir = (data_len > 0 && data && dir == USB_DIR_IN) ? 0U : (1U << 16);
    xhci_ring_push(r, 0ULL, 0U, (TRB_STATUS << 10) | TRB_IOC | sdir);

    x_doorbell(slot_id, 1);

    for (int t = 0; t < 25000; t++) {
        xhci_poll_events();
        if (s_xhci.xfer_done[slot_id][1]) {
            uint8_t cc = s_xhci.xfer_cc[slot_id][1];
            if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) {
                uint32_t got = data_len;
                if (data_len > 0 && data && dir == USB_DIR_IN) {
                    if (s_xhci.xfer_res[slot_id][1] <= data_len) {
                        got = data_len - s_xhci.xfer_res[slot_id][1];
                    }
                    dcache_clean_inv(s_ctrl_dma, data_len);
                    kmemcpy(data, s_ctrl_dma, got);
                }
                if (actual_out) {
                    *actual_out = (int)got;
                }
                return 0;
            }
            if (cc == CC_STALL) {
                (void)xhci_reset_endpoint(slot_id, 1);
            }
            return -1;
        }
        udelay(20);
    }
    return -1;
}

/* =========================================================================
 * HID Report Descriptor Parser (Boot + Report Protocol, 8/12/16-bit X/Y, IDs)
 * ========================================================================= */

#define HID_MAX_GSTACK 4
#define HID_MAX_LOCALS 32
#define HID_MAX_COLL   8
#define HID_MAX_RIDS   16

typedef struct {
    uint16_t usage_page;
    int32_t  logical_min;
    int32_t  logical_max;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t  report_id;
} hid_gstate_t;

typedef struct {
    uint32_t usages[HID_MAX_LOCALS];
    int      usage_cnt;
    uint32_t usage_min;
    uint32_t usage_max;
    int      has_min;
    int      has_max;
} hid_lstate_t;

typedef struct {
    int      in_mouse;
    int      in_kbd;
    uint16_t tlc_usage;
} hid_coll_t;

typedef struct {
    uint8_t  id;
    uint16_t bits;
} hid_rpos_t;

static void hid_lreset(hid_lstate_t *loc) {
    loc->usage_cnt = 0;
    loc->usage_min = 0U;
    loc->usage_max = 0U;
    loc->has_min = 0;
    loc->has_max = 0;
}

static int hid_rpos_find_add(hid_rpos_t *tbl, int *cnt, uint8_t id) {
    for (int i = 0; i < *cnt; i++) {
        if (tbl[i].id == id) {
            return i;
        }
    }
    if (*cnt >= HID_MAX_RIDS) {
        return -1;
    }
    int idx = (*cnt)++;
    tbl[idx].id = id;
    tbl[idx].bits = 0U;
    return idx;
}

static uint16_t hid_rpos_get(const hid_rpos_t *tbl, int cnt, uint8_t id) {
    for (int i = 0; i < cnt; i++) {
        if (tbl[i].id == id) {
            return tbl[i].bits;
        }
    }
    return 0U;
}

static void hid_parse_rdesc(const uint8_t *desc, int len,
                            hid_mouse_layout_t *mouse_out,
                            int *is_kbd_out, int *kbd_has_rid, uint8_t *kbd_rid) {
    kmemset(mouse_out, 0, sizeof(*mouse_out));
    *is_kbd_out = 0;
    *kbd_has_rid = 0;
    *kbd_rid = 0U;
    if (!desc || len <= 0) {
        return;
    }
    if (len > HID_RDESC_MAX) {
        len = HID_RDESC_MAX;
    }

    hid_gstate_t g;
    kmemset(&g, 0, sizeof(g));
    hid_gstate_t g_stack[HID_MAX_GSTACK];
    int g_sp = 0;

    hid_lstate_t loc;
    hid_lreset(&loc);

    hid_coll_t coll[HID_MAX_COLL];
    int coll_depth = 0;

    hid_rpos_t rpos[HID_MAX_RIDS];
    int rpos_cnt = 0;

    int any_rid = 0;
    uint16_t mouse_tlc = 0U;

    int pos = 0;
    while (pos < len) {
        uint8_t hdr = desc[pos];
        if (hdr == 0x00U) {
            break;
        }
        if (hdr == 0xFEU) {
            if (pos + 2 >= len) {
                break;
            }
            uint8_t lsz = desc[pos + 1];
            if (pos + 3 + (int)lsz > len) {
                break;
            }
            pos += 3 + (int)lsz;
            continue;
        }

        uint8_t sz_code = hdr & 0x03U;
        int dlen = (sz_code == 3U) ? 4 : (int)sz_code;
        if (pos + 1 + dlen > len) {
            break;
        }

        uint8_t itype = (hdr >> 2) & 0x03U;
        uint8_t itag = (hdr >> 4) & 0x0FU;

        uint32_t uval = 0U;
        int32_t sval = 0;
        for (int i = 0; i < dlen; i++) {
            uval |= ((uint32_t)desc[pos + 1 + i]) << (i * 8);
        }
        if (dlen == 1) {
            sval = (int32_t)(int8_t)(uval & 0xFFU);
        } else if (dlen == 2) {
            sval = (int32_t)(int16_t)(uval & 0xFFFFU);
        } else if (dlen == 4) {
            sval = (int32_t)uval;
        }
        pos += 1 + dlen;

        if (itype == 1U) {
            switch (itag) {
                case 0x0U: g.usage_page = (uint16_t)(uval & 0xFFFFU); break;
                case 0x1U: g.logical_min = sval; break;
                case 0x2U: g.logical_max = sval; break;
                case 0x7U: g.report_size = uval; break;
                case 0x8U:
                    if (uval > 0U && uval <= 255U) {
                        g.report_id = (uint8_t)uval;
                        any_rid = 1;
                    }
                    break;
                case 0x9U: g.report_count = uval; break;
                case 0xAU:
                    if (g_sp < HID_MAX_GSTACK) {
                        g_stack[g_sp++] = g;
                    }
                    break;
                case 0xBU:
                    if (g_sp > 0) {
                        g = g_stack[--g_sp];
                    }
                    break;
                default: break;
            }
        } else if (itype == 2U) {
            switch (itag) {
                case 0x0U: {
                    uint32_t full = (dlen == 4) ? uval : (((uint32_t)g.usage_page << 16) | (uval & 0xFFFFU));
                    if (loc.usage_cnt < HID_MAX_LOCALS) {
                        loc.usages[loc.usage_cnt++] = full;
                    }
                    break;
                }
                case 0x1U:
                    loc.usage_min = uval & 0xFFFFU;
                    loc.has_min = 1;
                    break;
                case 0x2U:
                    loc.usage_max = uval & 0xFFFFU;
                    loc.has_max = 1;
                    break;
                default: break;
            }
        } else if (itype == 0U) {
            if (itag == 0xAU) {
                uint16_t up = g.usage_page;
                uint16_t uid = 0U;
                if (loc.usage_cnt > 0) {
                    up = (uint16_t)(loc.usages[0] >> 16);
                    uid = (uint16_t)(loc.usages[0] & 0xFFFFU);
                } else if (loc.has_min) {
                    uid = (uint16_t)(loc.usage_min & 0xFFFFU);
                }
                int pm = (coll_depth > 0) ? coll[coll_depth - 1].in_mouse : 0;
                int pk = (coll_depth > 0) ? coll[coll_depth - 1].in_kbd : 0;
                int is_m = pm || (up == 0x01U && (uid == 0x02U || uid == 0x01U));
                int is_k = pk || (up == 0x01U && uid == 0x06U);
                if (coll_depth < HID_MAX_COLL) {
                    coll[coll_depth].in_mouse = is_m;
                    coll[coll_depth].in_kbd = is_k;
                    coll[coll_depth].tlc_usage = pm ? coll[coll_depth - 1].tlc_usage : uid;
                    coll_depth++;
                }
                if (is_k) {
                    *is_kbd_out = 1;
                }
                hid_lreset(&loc);
            } else if (itag == 0xCU) {
                if (coll_depth > 0) {
                    coll_depth--;
                }
                hid_lreset(&loc);
            } else if (itag == 0x8U) {
                uint32_t rsize = g.report_size;
                uint32_t rcnt = g.report_count;
                if (rsize > 256U) { rsize = 256U; }
                if (rcnt > 256U) { rcnt = 256U; }
                uint32_t total_bits = rsize * rcnt;

                int ridx = hid_rpos_find_add(rpos, &rpos_cnt, g.report_id);
                uint16_t cur_bit = (ridx >= 0) ? rpos[ridx].bits : 0U;

                int in_mouse = (coll_depth > 0) && coll[coll_depth - 1].in_mouse;
                int in_kbd = (coll_depth > 0) && coll[coll_depth - 1].in_kbd;
                if (in_kbd && g.usage_page == 0x07U && g.report_id != 0U && !*kbd_has_rid) {
                    *kbd_has_rid = 1;
                    *kbd_rid = g.report_id;
                }

                int is_data = ((uval & 0x01U) == 0U);
                int is_var = ((uval & 0x02U) != 0U);
                int locked_other = (mouse_out->has_x && mouse_out->has_y &&
                                    g.report_id != mouse_out->mouse_report_id);

                if (in_mouse && is_data && is_var && !locked_other && rsize > 0U && rcnt > 0U) {
                    for (uint32_t i = 0; i < rcnt; i++) {
                        uint32_t fbit = (uint32_t)cur_bit + i * rsize;
                        if (fbit + rsize > (uint32_t)HID_RDESC_MAX * 8U) {
                            break;
                        }
                        uint32_t u32 = 0U;
                        if (loc.usage_cnt > 0) {
                            u32 = (i < (uint32_t)loc.usage_cnt)
                                      ? loc.usages[i]
                                      : loc.usages[loc.usage_cnt - 1];
                        } else if (loc.has_min && loc.has_max) {
                            uint32_t u = loc.usage_min + i;
                            if (u > loc.usage_max) {
                                u = loc.usage_max;
                            }
                            u32 = ((uint32_t)g.usage_page << 16) | (u & 0xFFFFU);
                        } else {
                            continue;
                        }
                        uint16_t up = (uint16_t)(u32 >> 16);
                        uint16_t uid = (uint16_t)(u32 & 0xFFFFU);

                        if (up == 0x09U) {
                            if (!mouse_out->has_buttons) {
                                mouse_out->has_buttons = 1;
                                mouse_out->btn_bit_off = (uint16_t)fbit;
                                mouse_out->btn_bit_width = (uint8_t)rsize;
                                mouse_out->mouse_report_id = g.report_id;
                            } else if (g.report_id == mouse_out->mouse_report_id &&
                                       fbit == (uint32_t)mouse_out->btn_bit_off + mouse_out->btn_bit_width &&
                                       (uint32_t)mouse_out->btn_bit_width + rsize <= 16U) {
                                mouse_out->btn_bit_width = (uint8_t)(mouse_out->btn_bit_width + rsize);
                            }
                        } else if (up == 0x01U) {
                            int is_rel = ((uval & 0x04U) != 0U);
                            int is_sgn = (g.logical_min < 0);
                            if (uid == 0x30U && !mouse_out->has_x) {
                                mouse_out->has_x = 1;
                                mouse_out->x_is_rel = is_rel;
                                mouse_out->x_is_signed = is_sgn;
                                mouse_out->x_bit_off = (uint16_t)fbit;
                                mouse_out->x_bit_width = (uint8_t)rsize;
                                mouse_out->x_log_min = g.logical_min;
                                mouse_out->x_log_max = g.logical_max;
                                mouse_out->mouse_report_id = g.report_id;
                                mouse_tlc = coll[coll_depth - 1].tlc_usage;
                            } else if (uid == 0x31U && !mouse_out->has_y) {
                                mouse_out->has_y = 1;
                                mouse_out->y_is_rel = is_rel;
                                mouse_out->y_is_signed = is_sgn;
                                mouse_out->y_bit_off = (uint16_t)fbit;
                                mouse_out->y_bit_width = (uint8_t)rsize;
                                mouse_out->y_log_min = g.logical_min;
                                mouse_out->y_log_max = g.logical_max;
                                mouse_out->mouse_report_id = g.report_id;
                                mouse_tlc = coll[coll_depth - 1].tlc_usage;
                            } else if (uid == 0x38U && !mouse_out->has_wheel) {
                                mouse_out->has_wheel = 1;
                                mouse_out->wheel_is_signed = is_sgn;
                                mouse_out->wheel_bit_off = (uint16_t)fbit;
                                mouse_out->wheel_bit_width = (uint8_t)rsize;
                                mouse_out->mouse_report_id = g.report_id;
                            }
                        }
                    }
                }

                if (ridx >= 0) {
                    uint32_t nxt = (uint32_t)cur_bit + total_bits;
                    rpos[ridx].bits = (nxt > 0xFFFFU) ? 0xFFFFU : (uint16_t)nxt;
                }
                hid_lreset(&loc);
            } else if (itag == 0x9U || itag == 0xBU) {
                hid_lreset(&loc);
            }
        }
    }

    mouse_out->has_report_id = any_rid;
    mouse_out->valid = (mouse_out->has_x && mouse_out->has_y &&
                        (mouse_tlc == 0x02U || (mouse_out->x_is_rel && mouse_out->y_is_rel)));
    if (mouse_out->valid) {
        uint16_t bits = hid_rpos_get(rpos, rpos_cnt, mouse_out->mouse_report_id);
        uint16_t payload_bytes = (uint16_t)((bits + 7U) / 8U);
        mouse_out->report_byte_len = (uint16_t)(payload_bytes + (mouse_out->has_report_id ? 1U : 0U));
    }
}

static uint32_t hid_extract_u(const uint8_t *buf, int byte_len, uint16_t off, uint8_t width) {
    if (!buf || byte_len <= 0 || width == 0U || width > 32U) {
        return 0U;
    }
    if ((uint32_t)off + width > (uint32_t)byte_len * 8U) {
        return 0U;
    }
    uint32_t raw = 0U;
    for (uint8_t b = 0; b < width; b++) {
        uint32_t bi = (uint32_t)off + b;
        if ((buf[bi >> 3] >> (bi & 7U)) & 1U) {
            raw |= (1U << b);
        }
    }
    return raw;
}

static int32_t hid_extract_s(const uint8_t *buf, int byte_len, uint16_t off, uint8_t width) {
    uint32_t raw = hid_extract_u(buf, byte_len, off, width);
    if (width == 0U || width >= 32U) {
        return (int32_t)raw;
    }
    uint32_t sbit = 1U << (width - 1U);
    if (raw & sbit) {
        raw |= (~0U << width);
    }
    return (int32_t)raw;
}

/* =========================================================================
 * Mouse & Keyboard Packet Decoding -> ASI Injection
 * ========================================================================= */

static void hid_process_mouse(hid_dev_t *hd, const uint8_t *buf, int len) {
    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    int sw = (hi && hi->ready && hi->width) ? (int)hi->width : 1280;
    int sh = (hi && hi->ready && hi->height) ? (int)hi->height : 720;

    if (!s_cur_init) {
        s_cur_x = sw / 2;
        s_cur_y = sh / 2;
        s_cur_init = 1;
    }

    int dx = 0, dy = 0, scroll = 0;
    int abs_x = -1, abs_y = -1;
    uint8_t buttons = 0U;

    if (!hd->use_report_proto || !hd->mouse.valid) {
        if (len < 3) {
            return;
        }
        buttons = buf[0] & 0x07U;
        dx = (int)(int8_t)buf[1];
        dy = (int)(int8_t)buf[2];
        scroll = (len >= 4) ? (int)(int8_t)buf[3] : 0;
    } else {
        const hid_mouse_layout_t *m = &hd->mouse;
        const uint8_t *payload = buf;
        int plen = len;
        if (m->has_report_id) {
            if (len < 2 || buf[0] != m->mouse_report_id) {
                return;
            }
            payload = buf + 1;
            plen = len - 1;
        }
        if (m->has_buttons && m->btn_bit_width > 0U) {
            uint8_t bw = (m->btn_bit_width > 8U) ? 8U : m->btn_bit_width;
            buttons = (uint8_t)(hid_extract_u(payload, plen, m->btn_bit_off, bw) & 0x07U);
        }
        int32_t rx = 0, ry = 0, rwh = 0;
        if (m->has_x && m->x_bit_width > 0U) {
            rx = m->x_is_signed ? hid_extract_s(payload, plen, m->x_bit_off, m->x_bit_width)
                                : (int32_t)hid_extract_u(payload, plen, m->x_bit_off, m->x_bit_width);
        }
        if (m->has_y && m->y_bit_width > 0U) {
            ry = m->y_is_signed ? hid_extract_s(payload, plen, m->y_bit_off, m->y_bit_width)
                                : (int32_t)hid_extract_u(payload, plen, m->y_bit_off, m->y_bit_width);
        }
        if (m->has_wheel && m->wheel_bit_width > 0U) {
            rwh = m->wheel_is_signed ? hid_extract_s(payload, plen, m->wheel_bit_off, m->wheel_bit_width)
                                     : (int32_t)hid_extract_u(payload, plen, m->wheel_bit_off, m->wheel_bit_width);
        }
        if (m->x_is_rel && m->y_is_rel) {
            dx = (int)rx;
            dy = (int)ry;
        } else {
            int32_t xrange = m->x_log_max - m->x_log_min;
            int32_t yrange = m->y_log_max - m->y_log_min;
            if (xrange > 0 && yrange > 0) {
                abs_x = (int)(((int64_t)(rx - m->x_log_min) * (sw - 1)) / xrange);
                abs_y = (int)(((int64_t)(ry - m->y_log_min) * (sh - 1)) / yrange);
            }
        }
        scroll = (int)rwh;
    }

    if (abs_x >= 0 && abs_y >= 0) {
        s_cur_x = abs_x;
        s_cur_y = abs_y;
    } else {
        s_cur_x += dx;
        s_cur_y += dy;
    }
    if (s_cur_x < 0) s_cur_x = 0;
    if (s_cur_y < 0) s_cur_y = 0;
    if (s_cur_x >= sw) s_cur_x = sw - 1;
    if (s_cur_y >= sh) s_cur_y = sh - 1;

    if (abs_x >= 0 || dx != 0 || dy != 0 || scroll != 0 || buttons != hd->prev_buttons) {
        hd->prev_buttons = buttons;
        arm64_input_inject_mouse(s_cur_x, s_cur_y, (int)buttons, scroll);
    }
}

static uint32_t hid_usage_to_cp(uint8_t usage, int shift) {
    if (usage >= 0x04U && usage <= 0x1DU) {
        int upper = shift ^ s_caps_lock;
        return (uint32_t)((upper ? 'A' : 'a') + (usage - 0x04U));
    }
    if (usage >= 0x1EU && usage <= 0x27U) {
        static const char norm[10]  = { '1','2','3','4','5','6','7','8','9','0' };
        static const char shft[10]  = { '!','@','#','$','%','^','&','*','(',')' };
        int idx = (int)(usage - 0x1EU);
        return (uint32_t)(shift ? shft[idx] : norm[idx]);
    }
    switch (usage) {
        case 0x28U: return '\n';
        case 0x29U: return 0x1BU; /* ESC */
        case 0x2AU: return '\b';
        case 0x2BU: return '\t';
        case 0x2CU: return ' ';
        case 0x2DU: return (uint32_t)(shift ? '_' : '-');
        case 0x2EU: return (uint32_t)(shift ? '+' : '=');
        case 0x2FU: return (uint32_t)(shift ? '{' : '[');
        case 0x30U: return (uint32_t)(shift ? '}' : ']');
        case 0x31U: return (uint32_t)(shift ? '|' : '\\');
        case 0x32U: return (uint32_t)(shift ? '~' : '#');
        case 0x33U: return (uint32_t)(shift ? ':' : ';');
        case 0x34U: return (uint32_t)(shift ? '"' : '\'');
        case 0x35U: return (uint32_t)(shift ? '~' : '`');
        case 0x36U: return (uint32_t)(shift ? '<' : ',');
        case 0x37U: return (uint32_t)(shift ? '>' : '.');
        case 0x38U: return (uint32_t)(shift ? '?' : '/');
        case 0x4AU: return 2U;    /* LV_KEY_HOME */
        case 0x4CU: return 127U;  /* LV_KEY_DEL */
        case 0x4DU: return 3U;    /* LV_KEY_END */
        case 0x4FU: return 19U;   /* LV_KEY_RIGHT */
        case 0x50U: return 20U;   /* LV_KEY_LEFT */
        case 0x51U: return 18U;   /* LV_KEY_DOWN */
        case 0x52U: return 17U;   /* LV_KEY_UP */
        case 0x54U: return '/';
        case 0x55U: return '*';
        case 0x56U: return '-';
        case 0x57U: return '+';
        case 0x58U: return '\n';
        case 0x59U: case 0x5AU: case 0x5BU: case 0x5CU: case 0x5DU:
        case 0x5EU: case 0x5FU: case 0x60U: case 0x61U:
            return (uint32_t)('1' + (usage - 0x59U));
        case 0x62U: return '0';
        case 0x63U: return '.';
        case 0x64U: return (uint32_t)(shift ? '>' : '<');
        default:    return 0U;
    }
}

static void hid_process_kbd(hid_dev_t *hd, const uint8_t *buf, int len) {
    const uint8_t *pkt = buf;
    int plen = len;
    if (hd->kbd_has_report_id) {
        if (len < 9 || buf[0] != hd->kbd_report_id) {
            return;
        }
        pkt = buf + 1;
        plen = len - 1;
    }
    if (plen < 8 || pkt[2] == 0x01U) {
        return;
    }

    uint8_t mod = pkt[0];
    hd->prev_mod = mod;
    int ctrl  = ((mod & 0x11U) != 0U) ? 1 : 0;
    int shift = ((mod & 0x22U) != 0U) ? 1 : 0;
    int alt   = ((mod & 0x44U) != 0U) ? 1 : 0;
    int win   = ((mod & 0x88U) != 0U) ? 1 : 0;
    arm64_input_set_mods(ctrl, shift, alt, win);

    for (int i = 2; i < 8; i++) {
        uint8_t k = pkt[i];
        if (k < 0x04U) {
            continue;
        }
        int already = 0;
        for (int j = 0; j < 6; j++) {
            if (hd->prev_keys[j] == k) {
                already = 1;
                break;
            }
        }
        if (!already) {
            if (k == 0x39U) {
                s_caps_lock = !s_caps_lock;
            } else {
                uint32_t cp = hid_usage_to_cp(k, shift);
                if (cp != 0U) {
                    arm64_input_inject_key(cp);
                }
            }
        }
    }
    for (int i = 0; i < 6; i++) {
        hd->prev_keys[i] = pkt[2 + i];
    }
}

static void hid_arm_intr(int hidx) {
    hid_dev_t *hd = &s_hids[hidx];
    if (!hd->active || hd->armed) {
        return;
    }
    if (xhci_ensure_ep_ring(hd->slot_id, hd->dci) != 0) {
        return;
    }
    kmemset(s_intr_buf[hidx], 0, 64U);
    dcache_clean_inv(s_intr_buf[hidx], 64U);
    s_xhci.xfer_done[hd->slot_id][hd->dci] = 0;

    xhci_ring_t *r = &s_ep_rings[hd->slot_id][hd->dci];
    uint32_t ctrl = (TRB_NORMAL << 10) | TRB_IOC | TRB_ISP;
    xhci_ring_push(r, (uint64_t)(uintptr_t)s_intr_buf[hidx], (uint32_t)hd->req_len, ctrl);
    hd->armed = 1;
    x_doorbell(hd->slot_id, hd->dci);
}

/* =========================================================================
 * USB Device / Hub / Composite HID Enumeration
 * ========================================================================= */

static int xhci_reset_root_port(int port) {
    uint32_t sc = x_port_r32(port, XHCI_PORTSC);
    if (!(sc & XHCI_PORTSC_CCS)) {
        return -1;
    }
    sc &= ~(XHCI_PORTSC_RW1C_MASK | XHCI_PORTSC_RESET | XHCI_PORTSC_WPR);
    x_port_w32(port, XHCI_PORTSC, sc | XHCI_PORTSC_PP | XHCI_PORTSC_RW1C_MASK);

    sc = x_port_r32(port, XHCI_PORTSC);
    if (s_xhci.port_proto[port] == 3U && (sc & XHCI_PORTSC_PED)) {
        return 0;
    }

    uint32_t wr = (sc & ~(XHCI_PORTSC_RW1C_MASK | XHCI_PORTSC_WPR)) |
                  XHCI_PORTSC_PP | XHCI_PORTSC_RESET;
    x_port_w32(port, XHCI_PORTSC, wr);

    for (int t = 0; t < 200; t++) {
        msleep(1);
        sc = x_port_r32(port, XHCI_PORTSC);
        if (!(sc & XHCI_PORTSC_RESET) && (sc & (XHCI_PORTSC_PRC | XHCI_PORTSC_PED))) {
            break;
        }
    }
    msleep(10);
    sc = x_port_r32(port, XHCI_PORTSC);
    sc &= ~(XHCI_PORTSC_RW1C_MASK | XHCI_PORTSC_RESET | XHCI_PORTSC_WPR);
    x_port_w32(port, XHCI_PORTSC, sc | XHCI_PORTSC_PP | XHCI_PORTSC_PRC | XHCI_PORTSC_CSC | XHCI_PORTSC_PEC);

    sc = x_port_r32(port, XHCI_PORTSC);
    return ((sc & XHCI_PORTSC_CCS) && (sc & XHCI_PORTSC_PED)) ? 0 : -1;
}

static uint16_t default_ep0_mps(int xhci_spd) {
    switch (xhci_spd) {
        case 1: return 8U;
        case 2: return 8U;
        case 3: return 64U;
        case 4:
        case 5: return 512U;
        default: return 8U;
    }
}

typedef struct {
    uint8_t       iface_num;
    uint8_t       cls;
    uint8_t       subcls;
    uint8_t       proto;
    usb_ep_desc_t eps[MAX_EPS];
    int           ep_cnt;
    uint16_t      rdesc_len;
} iface_info_t;

static int usb_set_hid_protocol(int slot_id, uint8_t iface, uint16_t proto) {
    usb_setup_t st = { 0x21U, HID_REQ_SET_PROTOCOL, proto, iface, 0U };
    return xhci_ctrl_xfer(slot_id, &st, NULL, USB_DIR_OUT, NULL);
}

static void usb_set_hid_idle(int slot_id, uint8_t iface) {
    usb_setup_t st = { 0x21U, HID_REQ_SET_IDLE, 0U, iface, 0U };
    (void)xhci_ctrl_xfer(slot_id, &st, NULL, USB_DIR_OUT, NULL);
}

static int usb_fetch_hid_rdesc(int slot_id, uint8_t iface, uint16_t rlen, uint8_t *buf, int max_len) {
    uint16_t want = (rlen > 0U && (int)rlen <= max_len) ? rlen : (uint16_t)max_len;
    usb_setup_t st = { 0x81U, USB_REQ_GET_DESCRIPTOR, (uint16_t)(USB_DESC_REPORT << 8), iface, want };
    int got = 0;
    if (xhci_ctrl_xfer(slot_id, &st, buf, USB_DIR_IN, &got) != 0) {
        return -1;
    }
    return (got > 0) ? got : (int)want;
}

static int enumerate_usb_device(int root_port, uint32_t route_str, int xhci_spd,
                                int parent_hub_slot, int parent_hub_port,
                                int depth, int *slot_out);

static int hub_get_port_status(int hub_slot, int port1, uint16_t *status_out, uint16_t *change_out) {
    uint8_t st4[4];
    usb_setup_t st = { 0xA3U, USB_REQ_GET_STATUS, 0U, (uint16_t)port1, 4U };
    if (xhci_ctrl_xfer(hub_slot, &st, st4, USB_DIR_IN, NULL) != 0) {
        return -1;
    }
    *status_out = (uint16_t)st4[0] | ((uint16_t)st4[1] << 8);
    *change_out = (uint16_t)st4[2] | ((uint16_t)st4[3] << 8);
    return 0;
}

static void hub_clear_port_feature(int hub_slot, int port1, uint16_t feat) {
    usb_setup_t st = { 0x23U, USB_REQ_CLEAR_FEATURE, feat, (uint16_t)port1, 0U };
    (void)xhci_ctrl_xfer(hub_slot, &st, NULL, USB_DIR_OUT, NULL);
}

static int hub_set_port_feature(int hub_slot, int port1, uint16_t feat) {
    usb_setup_t st = { 0x23U, USB_REQ_SET_FEATURE, feat, (uint16_t)port1, 0U };
    return xhci_ctrl_xfer(hub_slot, &st, NULL, USB_DIR_OUT, NULL);
}

static void hub_scan_ports(usb_hub_t *hub) {
    for (int p = 1; p <= (int)hub->num_ports && p < 16; p++) {
        uint16_t st = 0U, chg = 0U;
        if (hub_get_port_status(hub->slot_id, p, &st, &chg) != 0) {
            continue;
        }
        if (chg & 0x0001U) {
            hub_clear_port_feature(hub->slot_id, p, HUB_FEAT_C_PORT_CONN);
        }
        int conn = (st & 0x0001U) ? 1 : 0;
        if (conn && hub->port_slot[p] <= 0) {
            if (hub_set_port_feature(hub->slot_id, p, HUB_FEAT_PORT_RESET) != 0) {
                continue;
            }
            int rst_ok = 0;
            for (int t = 0; t < 100; t++) {
                msleep(2);
                if (hub_get_port_status(hub->slot_id, p, &st, &chg) == 0) {
                    if (!(st & 0x0010U) && (st & 0x0002U)) {
                        rst_ok = 1;
                        break;
                    }
                }
            }
            hub_clear_port_feature(hub->slot_id, p, HUB_FEAT_C_PORT_RESET);
            hub_clear_port_feature(hub->slot_id, p, HUB_FEAT_C_PORT_CONN);
            if (!rst_ok) {
                continue;
            }

            int child_spd = 1; /* Full Speed */
            if (st & 0x0200U) {
                child_spd = 2; /* Low Speed */
            } else if (st & 0x0400U) {
                child_spd = 3; /* High Speed */
            }
            uint32_t child_route = hub->route_str | ((uint32_t)(p & 0x0F) << ((hub->depth - 1) * 4));
            int p_slot = (hub->speed == 3 && child_spd < 3) ? hub->slot_id : 0;
            int p_port = (hub->speed == 3 && child_spd < 3) ? p : 0;
            int child_slot = -1;
            if (enumerate_usb_device(hub->root_port, child_route, child_spd,
                                     p_slot, p_port, hub->depth + 1, &child_slot) == 0) {
                hub->port_slot[p] = child_slot;
            }
        } else if (!conn && hub->port_slot[p] > 0) {
            xhci_disable_slot(hub->port_slot[p]);
            hub->port_slot[p] = -1;
        }
    }
}

static int enumerate_usb_device(int root_port, uint32_t route_str, int xhci_spd,
                                int parent_hub_slot, int parent_hub_port,
                                int depth, int *slot_out) {
    uint16_t ep0_mps = default_ep0_mps(xhci_spd);
    int slot_id = xhci_enable_slot();
    if (slot_id <= 0) {
        return -1;
    }
    if (xhci_address_device(slot_id, root_port, route_str, xhci_spd, ep0_mps,
                            parent_hub_slot, parent_hub_port) != 0) {
        xhci_disable_slot(slot_id);
        return -1;
    }
    msleep(2);

    uint8_t dbuf[18];
    usb_setup_t st = { 0x80U, USB_REQ_GET_DESCRIPTOR, (uint16_t)(USB_DESC_DEVICE << 8), 0U, 8U };
    if (xhci_ctrl_xfer(slot_id, &st, dbuf, USB_DIR_IN, NULL) != 0) {
        xhci_disable_slot(slot_id);
        return -1;
    }
    uint16_t real_mps0 = (xhci_spd >= 4 && dbuf[7] < 16U) ? (uint16_t)(1U << dbuf[7]) : (uint16_t)dbuf[7];
    if (real_mps0 == 0U) {
        real_mps0 = ep0_mps;
    }
    if (real_mps0 != ep0_mps) {
        (void)xhci_evaluate_ep0(slot_id, real_mps0);
    }

    st.wLength = 18U;
    if (xhci_ctrl_xfer(slot_id, &st, dbuf, USB_DIR_IN, NULL) != 0) {
        xhci_disable_slot(slot_id);
        return -1;
    }
    const usb_dev_desc_t *dd = (const usb_dev_desc_t *)dbuf;

    uint8_t cfg9[9];
    st.wValue = (uint16_t)(USB_DESC_CONFIG << 8);
    st.wLength = 9U;
    if (xhci_ctrl_xfer(slot_id, &st, cfg9, USB_DIR_IN, NULL) != 0) {
        xhci_disable_slot(slot_id);
        return -1;
    }
    const usb_cfg_desc_t *cfg = (const usb_cfg_desc_t *)cfg9;
    uint16_t total_len = cfg->wTotalLength;
    if (total_len < 9U) total_len = 9U;
    if (total_len > 1024U) total_len = 1024U;

    uint8_t full_cfg[1024];
    st.wLength = total_len;
    if (xhci_ctrl_xfer(slot_id, &st, full_cfg, USB_DIR_IN, NULL) != 0) {
        xhci_disable_slot(slot_id);
        return -1;
    }

    iface_info_t ifaces[MAX_IFACES];
    int iface_cnt = 0;
    kmemset(ifaces, 0, sizeof(ifaces));
    usb_ep_desc_t all_eps[MAX_EPS];
    int all_ep_cnt = 0;

    int cur = -1;
    int cur_alt = 0;
    uint8_t *p = full_cfg + 9;
    uint8_t *end = full_cfg + total_len;
    while (p + 2 <= end) {
        uint8_t dlen = p[0];
        if (dlen < 2U || p + dlen > end) {
            break;
        }
        if (p[1] == USB_DESC_INTERFACE && dlen >= 9U) {
            const usb_ifc_desc_t *ifc = (const usb_ifc_desc_t *)p;
            cur_alt = (int)ifc->bAlternateSetting;
            cur = -1;
            for (int k = 0; k < iface_cnt; k++) {
                if (ifaces[k].iface_num == ifc->bInterfaceNumber) {
                    cur = k;
                    break;
                }
            }
            if (cur < 0 && cur_alt == 0 && iface_cnt < MAX_IFACES) {
                cur = iface_cnt++;
                ifaces[cur].iface_num = ifc->bInterfaceNumber;
                ifaces[cur].cls = ifc->bInterfaceClass;
                ifaces[cur].subcls = ifc->bInterfaceSubClass;
                ifaces[cur].proto = ifc->bInterfaceProtocol;
            }
        } else if (p[1] == USB_DESC_HID && dlen >= 9U && cur >= 0 && cur_alt == 0) {
            uint8_t nd = p[5];
            for (uint8_t d = 0; d < nd; d++) {
                uint32_t off = 6U + (uint32_t)d * 3U;
                if (off + 3U > dlen) {
                    break;
                }
                if (p[off] == USB_DESC_REPORT) {
                    ifaces[cur].rdesc_len = (uint16_t)p[off + 1] | ((uint16_t)p[off + 2] << 8);
                    break;
                }
            }
        } else if (p[1] == USB_DESC_ENDPOINT && dlen >= 7U && cur >= 0 && cur_alt == 0) {
            usb_ep_desc_t ep;
            kmemcpy(&ep, p, sizeof(ep));
            ep.wMaxPacketSize &= 0x07FFU;
            if (ifaces[cur].ep_cnt < MAX_EPS) {
                ifaces[cur].eps[ifaces[cur].ep_cnt++] = ep;
            }
            int dup = 0;
            for (int e = 0; e < all_ep_cnt; e++) {
                if (all_eps[e].bEndpointAddress == ep.bEndpointAddress) {
                    dup = 1;
                    break;
                }
            }
            if (!dup && all_ep_cnt < MAX_EPS) {
                all_eps[all_ep_cnt++] = ep;
            }
        }
        p += dlen;
    }

    usb_setup_t set_cfg = { 0x00U, USB_REQ_SET_CONFIGURATION, cfg->bConfigurationValue, 0U, 0U };
    if (xhci_ctrl_xfer(slot_id, &set_cfg, NULL, USB_DIR_OUT, NULL) != 0) {
        xhci_disable_slot(slot_id);
        return -1;
    }

    /* Handle USB Hub devices (including VL805 internal 2109:3431 USB2 hub!) */
    if (dd->bDeviceClass == USB_CLASS_HUB && depth <= 3) {
        uint8_t hdesc[9];
        usb_setup_t get_hub = { 0xA0U, USB_REQ_GET_DESCRIPTOR, (uint16_t)(USB_DESC_HUB << 8), 0U, 8U };
        if (xhci_ctrl_xfer(slot_id, &get_hub, hdesc, USB_DIR_IN, NULL) == 0 && hdesc[2] > 0U) {
            uint8_t nports = hdesc[2];
            if (nports > 15U) {
                nports = 15U;
            }
            uint16_t hchars = (uint16_t)hdesc[3] | ((uint16_t)hdesc[4] << 8);
            uint8_t ttt = (uint8_t)((hchars >> 5) & 3U);
            uint8_t mtt = (dd->bDeviceProtocol == 2U) ? 1U : 0U;
            (void)xhci_evaluate_hub_slot(slot_id, nports, mtt, ttt);
            (void)xhci_configure_endpoints(slot_id, all_eps, all_ep_cnt, xhci_spd);

            uart_printf("[xhci-rpi4] Hub slot=%d VID=%04x PID=%04x ports=%u depth=%d\n",
                        slot_id, dd->idVendor, dd->idProduct, nports, depth);

            for (int hp = 1; hp <= (int)nports; hp++) {
                (void)hub_set_port_feature(slot_id, hp, HUB_FEAT_PORT_POWER);
            }
            uint32_t pwr_ms = (uint32_t)hdesc[5] * 2U;
            if (pwr_ms < 50U) {
                pwr_ms = 50U;
            }
            msleep(pwr_ms);

            for (int h = 0; h < MAX_HUBS; h++) {
                if (!s_hubs[h].active) {
                    kmemset(&s_hubs[h], 0, sizeof(s_hubs[h]));
                    s_hubs[h].active = 1;
                    s_hubs[h].slot_id = slot_id;
                    s_hubs[h].root_port = root_port;
                    s_hubs[h].speed = xhci_spd;
                    s_hubs[h].route_str = route_str;
                    s_hubs[h].num_ports = nports;
                    s_hubs[h].depth = (uint8_t)depth;
                    for (int k = 0; k < 16; k++) {
                        s_hubs[h].port_slot[k] = -1;
                    }
                    hub_scan_ports(&s_hubs[h]);
                    break;
                }
            }
            if (slot_out) {
                *slot_out = slot_id;
            }
            return 0;
        }
    }

    if (xhci_configure_endpoints(slot_id, all_eps, all_ep_cnt, xhci_spd) != 0) {
        xhci_disable_slot(slot_id);
        return -1;
    }

    /* Bind HID Mouse / Keyboard interfaces (including composite protocol==0 / protocol==2) */
    for (int k = 0; k < iface_cnt; k++) {
        if (ifaces[k].cls != USB_CLASS_HID) {
            continue;
        }
        int intr_dci = -1;
        int intr_mps = 8;
        for (int e = 0; e < ifaces[k].ep_cnt; e++) {
            if ((ifaces[k].eps[e].bEndpointAddress & 0x80U) &&
                (ifaces[k].eps[e].bmAttributes & 0x03U) == 3U) {
                uint8_t epn = ifaces[k].eps[e].bEndpointAddress & 0x0FU;
                intr_dci = (int)epn * 2 + 1;
                intr_mps = (int)(ifaces[k].eps[e].wMaxPacketSize & 0x07FFU);
                if (intr_mps <= 0) intr_mps = 8;
                if (intr_mps > 64) intr_mps = 64;
                break;
            }
        }
        if (intr_dci <= 0 || intr_dci >= MAX_DCI) {
            continue;
        }

        uint8_t rdesc[HID_RDESC_MAX];
        int rlen = usb_fetch_hid_rdesc(slot_id, ifaces[k].iface_num, ifaces[k].rdesc_len,
                                       rdesc, (int)sizeof(rdesc));
        hid_mouse_layout_t mlay;
        int is_kbd_desc = 0, kbd_has_rid = 0;
        uint8_t kbd_rid = 0U;
        if (rlen > 0) {
            hid_parse_rdesc(rdesc, rlen, &mlay, &is_kbd_desc, &kbd_has_rid, &kbd_rid);
        } else {
            kmemset(&mlay, 0, sizeof(mlay));
        }

        int kind = HID_KIND_NONE;
        if (ifaces[k].proto == USB_PROTO_MOUSE || (ifaces[k].proto == 0U && mlay.valid)) {
            kind = HID_KIND_MOUSE;
        } else if (ifaces[k].proto == USB_PROTO_KBD || (ifaces[k].proto == 0U && is_kbd_desc)) {
            kind = HID_KIND_KBD;
        }
        if (kind == HID_KIND_NONE) {
            continue;
        }

        int hidx = -1;
        for (int h = 0; h < MAX_HID_DEVS; h++) {
            if (!s_hids[h].active) {
                hidx = h;
                break;
            }
        }
        if (hidx < 0) {
            break;
        }

        hid_dev_t *hd = &s_hids[hidx];
        kmemset(hd, 0, sizeof(*hd));
        hd->active = 1;
        hd->kind = kind;
        hd->slot_id = slot_id;
        hd->dci = intr_dci;
        hd->mps = intr_mps;
        hd->iface_num = ifaces[k].iface_num;
        hd->protocol = ifaces[k].proto;

        if (kind == HID_KIND_KBD) {
            if (ifaces[k].proto == USB_PROTO_KBD) {
                (void)usb_set_hid_protocol(slot_id, hd->iface_num, HID_PROTOCOL_BOOT);
                hd->kbd_has_report_id = 0;
                hd->req_len = 8;
            } else {
                (void)usb_set_hid_protocol(slot_id, hd->iface_num, HID_PROTOCOL_REPORT);
                hd->kbd_has_report_id = kbd_has_rid;
                hd->kbd_report_id = kbd_rid;
                hd->req_len = (intr_mps >= 9) ? intr_mps : 9;
            }
            usb_set_hid_idle(slot_id, hd->iface_num);
            uart_printf("[xhci-rpi4] HID Keyboard slot=%d if=%u VID=%04x PID=%04x proto=%u\n",
                        slot_id, hd->iface_num, dd->idVendor, dd->idProduct, hd->protocol);
        } else {
            hd->mouse = mlay;
            if (ifaces[k].proto == 0U || (mlay.valid && mlay.has_report_id)) {
                (void)usb_set_hid_protocol(slot_id, hd->iface_num, HID_PROTOCOL_REPORT);
                hd->use_report_proto = 1;
            } else if (usb_set_hid_protocol(slot_id, hd->iface_num, HID_PROTOCOL_BOOT) == 0) {
                hd->use_report_proto = 0;
            } else {
                (void)usb_set_hid_protocol(slot_id, hd->iface_num, HID_PROTOCOL_REPORT);
                hd->use_report_proto = mlay.valid ? 1 : 0;
            }
            usb_set_hid_idle(slot_id, hd->iface_num);

            int req = intr_mps;
            if (hd->use_report_proto && mlay.valid && (int)mlay.report_byte_len > req) {
                req = (int)mlay.report_byte_len;
            }
            if (!hd->use_report_proto && req < 4) {
                req = 4;
            }
            if (req > 64) {
                req = 64;
            }
            hd->req_len = req;
            uart_printf("[xhci-rpi4] HID Mouse slot=%d if=%u VID=%04x PID=%04x proto=%u mode=%s rid=%d(%u) x=%u@%u y=%u@%u\n",
                        slot_id, hd->iface_num, dd->idVendor, dd->idProduct, hd->protocol,
                        hd->use_report_proto ? "report" : "boot",
                        mlay.has_report_id, mlay.mouse_report_id,
                        mlay.x_bit_width, mlay.x_bit_off, mlay.y_bit_width, mlay.y_bit_off);
        }

        hid_arm_intr(hidx);
    }

    if (slot_out) {
        *slot_out = slot_id;
    }
    return 0;
}

static void xhci_parse_ext_caps(void) {
    uint32_t hcc1 = x_r32(s_xhci.cap_base, XHCI_HCCPARAMS1);
    s_xhci.csz = (int)((hcc1 >> 2) & 1U);
    uint32_t xecp = (hcc1 >> 16) & 0xFFFFU;
    if (xecp == 0U) {
        return;
    }
    uint32_t off = xecp << 2;
    for (int guard = 0; guard < 64 && off >= 0x20U; guard++) {
        uint32_t cap = x_r32(s_xhci.cap_base, off);
        uint8_t id = (uint8_t)(cap & 0xFFU);
        uint8_t next = (uint8_t)((cap >> 8) & 0xFFU);
        if (id == 1U) {
            if (cap & (1U << 16)) {
                x_w32(s_xhci.cap_base, off, cap | (1U << 24));
                for (int t = 0; t < 200; t++) {
                    uint32_t v = x_r32(s_xhci.cap_base, off);
                    if (!(v & (1U << 16)) && (v & (1U << 24))) {
                        break;
                    }
                    msleep(1);
                }
            }
            x_w32(s_xhci.cap_base, off + 4U, 0xE0000000U);
        } else if (id == 2U) {
            uint8_t rev_maj = (uint8_t)((cap >> 24) & 0xFFU);
            uint32_t dw2 = x_r32(s_xhci.cap_base, off + 8U);
            uint8_t po = (uint8_t)(dw2 & 0xFFU);
            uint8_t pc = (uint8_t)((dw2 >> 8) & 0xFFU);
            for (int k = 0; k < (int)pc; k++) {
                int p = (int)po - 1 + k;
                if (p >= 0 && p < MAX_PORTS) {
                    s_xhci.port_proto[p] = rev_maj;
                }
            }
        }
        if (next == 0U) {
            break;
        }
        off += ((uint32_t)next << 2);
    }
}

/* =========================================================================
 * Public Init & Non-blocking Poll Entry Points
 * ========================================================================= */

int xhci_rpi4_init(void) {
    kmemset(&s_xhci, 0, sizeof(s_xhci));
    kmemset(s_hids, 0, sizeof(s_hids));
    kmemset(s_hubs, 0, sizeof(s_hubs));
    kmemset(s_ep_ring_init, 0, sizeof(s_ep_ring_init));
    for (int p = 0; p < MAX_PORTS; p++) {
        s_xhci.root_slot[p] = -1;
    }

    if (bcm2711_pcie_init() != 0) {
        return 0;
    }

    s_xhci.cap_base = PCIE_OUTBOUND_CPU_BASE;
    uint32_t cap0 = x_r32(s_xhci.cap_base, XHCI_CAPLENGTH);
    uint8_t cap_len = (uint8_t)(cap0 & 0xFFU);
    if (cap_len < 0x20U) {
        cap_len = 0x20U;
    }
    uint32_t dboff = x_r32(s_xhci.cap_base, XHCI_DBOFF) & ~0x3U;
    uint32_t rtsoff = x_r32(s_xhci.cap_base, XHCI_RTSOFF) & ~0x1FU;

    s_xhci.op_base = s_xhci.cap_base + cap_len;
    s_xhci.port_base = s_xhci.op_base + 0x400U;
    s_xhci.db_base = s_xhci.cap_base + dboff;
    s_xhci.rt_base = s_xhci.cap_base + rtsoff;

    uint32_t hcsp1 = x_r32(s_xhci.cap_base, XHCI_HCSPARAMS1);
    uint32_t hcsp2 = x_r32(s_xhci.cap_base, XHCI_HCSPARAMS2);
    uint32_t hcc1 = x_r32(s_xhci.cap_base, XHCI_HCCPARAMS1);
    s_xhci.n_slots = (int)(hcsp1 & 0xFFU);
    s_xhci.n_ports = (int)((hcsp1 >> 24) & 0xFFU);
    s_xhci.ppc = (int)((hcc1 >> 3) & 1U);
    if (s_xhci.n_slots >= MAX_SLOTS) s_xhci.n_slots = MAX_SLOTS - 1;
    if (s_xhci.n_ports > MAX_PORTS) s_xhci.n_ports = MAX_PORTS;

    xhci_parse_ext_caps();

    (void)x_wait_op_mask(XHCI_USBSTS, XHCI_STS_CNR, 0U, 500);
    uint32_t cmd = x_op_r32(XHCI_USBCMD);
    if (cmd & XHCI_CMD_RUN_STOP) {
        x_op_w32(XHCI_USBCMD, cmd & ~XHCI_CMD_RUN_STOP);
        (void)x_wait_op_mask(XHCI_USBSTS, XHCI_STS_HCH, XHCI_STS_HCH, 200);
    }

    x_op_w32(XHCI_USBCMD, XHCI_CMD_HC_RESET);
    if (x_wait_op_mask(XHCI_USBCMD, XHCI_CMD_HC_RESET, 0U, 500) != 0 ||
        x_wait_op_mask(XHCI_USBSTS, XHCI_STS_CNR, 0U, 500) != 0) {
        uart_printf("[xhci-rpi4] xHCI reset timeout\n");
        return -1;
    }

    x_op_w32(XHCI_CONFIG, (uint32_t)s_xhci.n_slots);

    kmemset(s_dcbaap, 0, sizeof(s_dcbaap));
    uint32_t max_sp = ((hcsp2 >> 27) & 0x1FU) | (((hcsp2 >> 21) & 0x1FU) << 5);
    if (max_sp > 0U) {
        if (max_sp > 256U) {
            max_sp = 256U;
        }
        uint64_t *sp_arr = (uint64_t *)kcalloc(1U, (size_t)max_sp * sizeof(uint64_t) + 4096U);
        if (sp_arr) {
            uintptr_t arr_al = ((uintptr_t)sp_arr + 4095U) & ~(uintptr_t)4095U;
            uint64_t *arr = (uint64_t *)arr_al;
            for (uint32_t i = 0; i < max_sp; i++) {
                void *raw = kcalloc(1U, 8192U);
                if (!raw) {
                    break;
                }
                uintptr_t pg = ((uintptr_t)raw + 4095U) & ~(uintptr_t)4095U;
                dcache_clean((void *)pg, 4096U);
                arr[i] = (uint64_t)pg;
            }
            dcache_clean(arr, (size_t)max_sp * sizeof(uint64_t));
            s_dcbaap[0] = (uint64_t)(uintptr_t)arr;
        }
    }
    dcache_clean(s_dcbaap, sizeof(s_dcbaap));
    x_op_w64(XHCI_DCBAAP, (uint64_t)(uintptr_t)s_dcbaap);

    xhci_ring_init(&s_cmd_ring, s_cmd_ring_buf);
    x_op_w64(XHCI_CRCR, s_cmd_ring.phys | 1ULL);

    kmemset(s_evt_ring_buf, 0, sizeof(s_evt_ring_buf));
    dcache_clean_inv(s_evt_ring_buf, sizeof(s_evt_ring_buf));
    s_xhci.evt_cycle = 1;
    s_xhci.evt_idx = 0;

    kmemset(s_erst, 0, sizeof(s_erst));
    s_erst[0].ring_seg_base = (uint64_t)(uintptr_t)s_evt_ring_buf;
    s_erst[0].ring_seg_size = RING_TRBS;
    dcache_clean(s_erst, sizeof(s_erst));

    x_w32(s_xhci.rt_base, XHCI_IR0_ERSTSZ, 1U);
    x_w64(s_xhci.rt_base, XHCI_IR0_ERDP, (uint64_t)(uintptr_t)s_evt_ring_buf);
    x_w64(s_xhci.rt_base, XHCI_IR0_ERSTBA, (uint64_t)(uintptr_t)s_erst);
    x_w32(s_xhci.rt_base, XHCI_IR0_IMOD, 0U);
    x_w32(s_xhci.rt_base, XHCI_IR0_IMAN, 0U);

    x_op_w32(XHCI_USBCMD, XHCI_CMD_RUN_STOP);
    if (x_wait_op_mask(XHCI_USBSTS, XHCI_STS_HCH, 0U, 200) != 0) {
        uart_printf("[xhci-rpi4] xHCI failed to start\n");
        return -1;
    }

    if (s_xhci.ppc) {
        for (int p = 0; p < s_xhci.n_ports; p++) {
            uint32_t sc = x_port_r32(p, XHCI_PORTSC);
            if (!(sc & XHCI_PORTSC_PP)) {
                x_port_w32(p, XHCI_PORTSC,
                           (sc & ~(XHCI_PORTSC_RW1C_MASK | XHCI_PORTSC_RESET | XHCI_PORTSC_WPR)) |
                               XHCI_PORTSC_PP);
            }
        }
        msleep(20);
    }

    s_xhci.ready = 1;
    uart_printf("[xhci-rpi4] VL805 xHCI started (%d slots, %d ports, csz=%d)\n",
                s_xhci.n_slots, s_xhci.n_ports, s_xhci.csz);

    for (int p = 0; p < s_xhci.n_ports; p++) {
        uint32_t sc = x_port_r32(p, XHCI_PORTSC);
        if ((sc & XHCI_PORTSC_CCS) && xhci_reset_root_port(p) == 0) {
            sc = x_port_r32(p, XHCI_PORTSC);
            int spd = (int)((sc & XHCI_PORTSC_SPD_MASK) >> XHCI_PORTSC_SPD_SHIFT);
            int slot_id = -1;
            if (enumerate_usb_device(p, 0U, spd, 0, 0, 1, &slot_id) == 0) {
                s_xhci.root_slot[p] = slot_id;
            }
        }
    }

    s_last_poll_us = timer_uptime_us();
    s_last_hp_ms = timer_uptime_ms();
    return 1;
}

void xhci_rpi4_poll(void) {
    if (!s_xhci.ready) {
        return;
    }
    uint64_t now_us = timer_uptime_us();
    if (now_us - s_last_poll_us < 500ULL) {
        return;
    }
    s_last_poll_us = now_us;

    xhci_poll_events();

    for (int i = 0; i < MAX_HID_DEVS; i++) {
        hid_dev_t *hd = &s_hids[i];
        if (!hd->active) {
            continue;
        }
        if (!hd->armed) {
            hid_arm_intr(i);
            continue;
        }
        if (!s_xhci.xfer_done[hd->slot_id][hd->dci]) {
            continue;
        }

        uint8_t cc = s_xhci.xfer_cc[hd->slot_id][hd->dci];
        uint32_t res = s_xhci.xfer_res[hd->slot_id][hd->dci];
        s_xhci.xfer_done[hd->slot_id][hd->dci] = 0;
        hd->armed = 0;

        if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) {
            int actual = hd->req_len;
            if (cc == CC_SHORT_PACKET && res <= (uint32_t)hd->req_len) {
                actual = hd->req_len - (int)res;
            }
            dcache_clean_inv(s_intr_buf[i], 64U);
            if (actual > 0) {
                if (hd->kind == HID_KIND_MOUSE) {
                    hid_process_mouse(hd, s_intr_buf[i], actual);
                } else if (hd->kind == HID_KIND_KBD) {
                    hid_process_kbd(hd, s_intr_buf[i], actual);
                }
            }
        } else if (cc == CC_STALL) {
            (void)xhci_reset_endpoint(hd->slot_id, hd->dci);
        }

        hid_arm_intr(i);
    }

    /* Periodic hotplug scan every 1000 ms for newly attached USB devices */
    uint64_t now_ms = timer_uptime_ms();
    if (now_ms - s_last_hp_ms >= 1000ULL) {
        s_last_hp_ms = now_ms;
        for (int p = 0; p < s_xhci.n_ports; p++) {
            uint32_t sc = x_port_r32(p, XHCI_PORTSC);
            int cur_slot = s_xhci.root_slot[p];
            if ((sc & XHCI_PORTSC_CCS) && cur_slot <= 0) {
                if (xhci_reset_root_port(p) == 0) {
                    sc = x_port_r32(p, XHCI_PORTSC);
                    int spd = (int)((sc & XHCI_PORTSC_SPD_MASK) >> XHCI_PORTSC_SPD_SHIFT);
                    int slot_id = -1;
                    if (enumerate_usb_device(p, 0U, spd, 0, 0, 1, &slot_id) == 0) {
                        s_xhci.root_slot[p] = slot_id;
                    }
                }
            } else if (!(sc & XHCI_PORTSC_CCS) && cur_slot > 0) {
                xhci_disable_slot(cur_slot);
                s_xhci.root_slot[p] = -1;
            }
        }
        for (int h = 0; h < MAX_HUBS; h++) {
            if (s_hubs[h].active) {
                hub_scan_ports(&s_hubs[h]);
            }
        }
    }
}
