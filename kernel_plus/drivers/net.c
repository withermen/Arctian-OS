#include "kernel.h"
#include "net.h"
#ifdef __x86_64__
#include "pci.h"
#include "virtio_net.h"
#include "wifi.h"
#include "usb_net.h"
#endif
#include "serial.h"
#include "sync.h"
#include "sched.h"
#include <string.h>

#ifdef __aarch64__
#ifndef NET_TYPE_WIFI
#define NET_TYPE_WIFI  2
#endif
#ifndef NET_TYPE_GENET
#define NET_TYPE_GENET 10
#endif

extern int  genet_rpi4_present(void);
extern int  genet_rpi4_link_up(void);
extern void genet_rpi4_get_mac(uint8_t mac_out[6]);
extern int  brcm_wifi_hw_present(void);
extern void brcm_wifi_get_mac(uint8_t mac_out[6]);

extern bool arm64_genet_drv_send(void *ctx, const uint8_t *data, uint16_t length);
extern bool arm64_genet_drv_has(void *ctx);
extern bool arm64_genet_drv_recv(void *ctx, uint8_t *buf, uint16_t *length);
extern bool arm64_wifi_drv_send(void *ctx, const uint8_t *data, uint16_t length);
extern bool arm64_wifi_drv_has(void *ctx);
extern bool arm64_wifi_drv_recv(void *ctx, uint8_t *buf, uint16_t *length);
extern bool arm64_wifi_drv_link_up(void);
#endif

net_if_t net_if;

static net_driver_t net_drv;
static bool s_net_ready = false;
static spinlock_t s_net_tx_lock = { 0 };

#ifdef __x86_64__
extern void e1000_init(net_controller_t *nc);
extern bool e1000_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool e1000_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool e1000_has_packet(void *ctx);

extern void rtl8139_init(net_controller_t *nc);
extern bool rtl8139_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool rtl8139_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool rtl8139_has_packet(void *ctx);

extern void pcnet_init(net_controller_t *nc);
extern bool pcnet_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool pcnet_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool pcnet_has_packet(void *ctx);
extern bool pcnet_link_up(void);

extern void rtl8169_init(net_controller_t *nc);
extern bool rtl8169_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool rtl8169_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool rtl8169_has_packet(void *ctx);

extern void vmxnet3_init(net_controller_t *nc);
extern bool vmxnet3_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool vmxnet3_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool vmxnet3_has_packet(void *ctx);
extern bool vmxnet3_link_up(void);
extern int  vmxnet3_selftest(void);

extern void igb_init(net_controller_t *nc);
extern bool igb_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool igb_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool igb_has_packet(void *ctx);
extern bool igb_link_up(void);
extern int  igb_selftest(void);

extern void ne2k_pci_init(net_controller_t *nc);
extern bool ne2k_pci_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool ne2k_pci_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool ne2k_pci_has_packet(void *ctx);
extern bool ne2k_pci_link_up(void);
extern int  ne2k_pci_selftest(void);

extern int  rtw_pci_selftest(void);
extern int  usb_wifi_selftest(void);
extern int  usb_wifi_scan_bus(void);
extern int  wifi_mlme_selftest(void);
extern void tulip_init(net_controller_t *nc);
extern bool tulip_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool tulip_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);
extern bool tulip_has_packet(void *ctx);
extern bool tulip_link_up(void);
extern int  tulip_selftest(void);

extern void wifi_init(net_controller_t *nc);
extern bool wifi_send_packet(void *ctx, const uint8_t *data, uint16_t length);
extern bool wifi_has_packet(void *ctx);
extern bool wifi_receive_packet(void *ctx, uint8_t *buf, uint16_t *length);

extern bool e1000_link_up(void);
extern bool rtl8169_link_up(void);
extern int  rtl8169_selftest_layout(void);
extern int  e1000_selftest_64bit(void);
extern bool ipv4_is_virtual_nic_for_dev(int drv_type, uint16_t vendor, uint16_t device);
extern int  iwl_ax201_selftest(void);
extern int  ath9k_selftest(void);

int net_v11_selftest(void);

typedef struct {
    net_driver_t drv;
    uint8_t      mac[NET_MAC_LEN];
    bool         mac_valid;
    bool         link_up;
    int          prio;   /* 3=wired+link, 2=usb+link, 1=wired(nolink), 0=wifi */
} net_cand_t;

static void net_apply_candidate(const net_cand_t *c) {
    net_drv = c->drv;
    if (c->mac_valid) {
        memcpy(net_if.mac, c->mac, NET_MAC_LEN);
        net_if.valid = true;
    }
}

bool net_is_ready(void) {
    return s_net_ready;
}

bool net_register_usb(void *ctx,
                      bool (*send)(void *, const uint8_t *, uint16_t),
                      bool (*has)(void *),
                      bool (*recv)(void *, uint8_t *, uint16_t *),
                      const uint8_t mac[6]) {
    if (!ctx || !send || !has || !recv || !mac) return false;

    if (net_drv.type == -1 || !net_link_up()) {
        net_drv.type           = NET_TYPE_USB;
        net_drv.driver_ctx     = ctx;
        net_drv.send_packet    = send;
        net_drv.has_packet     = has;
        net_drv.receive_packet = recv;
        net_drv.poll_rx        = 0;
        memcpy(net_if.mac, mac, NET_MAC_LEN);
        net_if.valid       = true;
        net_if.rx_head     = 0;
        net_if.rx_tail     = 0;
        net_if.queue_count = 0;
        serial_printf("[net] active=usb-net mac=%02X:%02X:%02X:%02X:%02X:%02X\n",
                      mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        return true;
    }
    serial_puts("[net] usb-net standby (mevcut baglanti etkin)\n");
    return false;
}
#endif

void net_init(void) {
    net_if.valid = false;
    net_if.rx_head = 0;
    net_if.rx_tail = 0;
    net_if.queue_count = 0;
    for (int i = 0; i < NET_RING_SIZE; i++) {
        net_if.pkts[i].length = 0;
        net_if.pkts[i].in_use = false;
    }

    net_drv.type = -1;
    net_drv.driver_ctx = 0;
    net_drv.send_packet = 0;
    net_drv.has_packet = 0;
    net_drv.receive_packet = 0;
    net_drv.poll_rx = 0;

    kernel_debug("NET: Ag sistemi baslatiliyor...");

#ifdef __x86_64__
    net_cand_t best;
    memset(&best, 0, sizeof(best));
    best.drv.type = -1;
    best.prio = -1;

    if (virtio_net_init() == 0) {
        net_cand_t c;
        memset(&c, 0, sizeof(c));
        c.drv.type           = NET_TYPE_VIRTIO;
        c.drv.driver_ctx     = &net_if;
        c.drv.send_packet    = virtio_net_drv_send;
        c.drv.has_packet     = virtio_net_drv_has;
        c.drv.receive_packet = virtio_net_drv_recv;
        c.drv.poll_rx        = virtio_net_drv_poll;
        c.mac_valid = net_if.valid;
        if (c.mac_valid) memcpy(c.mac, net_if.mac, NET_MAC_LEN);
        c.link_up = virtio_net_link_up();
        c.prio    = c.link_up ? 3 : 1;
        if (c.prio > best.prio) best = c;
        serial_printf("[net] probed=virtio-net link=%d\n", c.link_up ? 1 : 0);
    }

    /* Tum NIC'leri yokla: ilk NIC link-down ya da ilisiksiz Wi-Fi ise devam et */
    for (int i = 0; i < net_controller_count; i++) {
        net_controller_t *nc = &net_controllers[i];
        if (nc->initialized) continue;

        net_if.valid = false;
        net_cand_t c;
        memset(&c, 0, sizeof(c));
        c.drv.type = -1;

        if (nc->net_type == NET_TYPE_E1000) {
            kernel_debug("NET: E1000 sürücüsü yükleniyor #%d...", i);
            e1000_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_E1000;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = e1000_send_packet;
                c.drv.has_packet     = e1000_has_packet;
                c.drv.receive_packet = e1000_receive_packet;
                c.link_up = e1000_link_up();
                c.prio    = c.link_up ? 3 : 1;
                kernel_debug("NET: E1000 hazir (link=%d)", c.link_up ? 1 : 0);
            }
        } else if (nc->net_type == NET_TYPE_RTL8139) {
            kernel_debug("NET: RTL8139 sürücüsü yükleniyor #%d...", i);
            rtl8139_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_RTL8139;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = rtl8139_send_packet;
                c.drv.has_packet     = rtl8139_has_packet;
                c.drv.receive_packet = rtl8139_receive_packet;
                c.link_up = true;
                c.prio    = 3;
                kernel_debug("NET: RTL8139 hazir!");
            }
        } else if (nc->net_type == NET_TYPE_RTL8169) {
            kernel_debug("NET: RTL8169 sürücüsü yükleniyor #%d...", i);
            rtl8169_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_RTL8169;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = rtl8169_send_packet;
                c.drv.has_packet     = rtl8169_has_packet;
                c.drv.receive_packet = rtl8169_receive_packet;
                c.link_up = rtl8169_link_up();
                c.prio    = c.link_up ? 3 : 1;
                kernel_debug("NET: RTL8169 hazir (link=%d)", c.link_up ? 1 : 0);
            }
        } else if (nc->net_type == NET_TYPE_PCNET) {
            kernel_debug("NET: PCnet sürücüsü yükleniyor #%d...", i);
            pcnet_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_PCNET;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = pcnet_send_packet;
                c.drv.has_packet     = pcnet_has_packet;
                c.drv.receive_packet = pcnet_receive_packet;
                c.link_up = pcnet_link_up();
                c.prio    = c.link_up ? 3 : 1;
                kernel_debug("NET: PCnet hazir (link=%d)", c.link_up ? 1 : 0);
            }
        } else if (nc->net_type == NET_TYPE_VMXNET3) {
            kernel_debug("NET: VMXNET3 sürücüsü yükleniyor #%d...", i);
            vmxnet3_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_VMXNET3;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = vmxnet3_send_packet;
                c.drv.has_packet     = vmxnet3_has_packet;
                c.drv.receive_packet = vmxnet3_receive_packet;
                c.link_up = vmxnet3_link_up();
                c.prio    = c.link_up ? 3 : 1;
            }
        } else if (nc->net_type == NET_TYPE_IGB) {
            kernel_debug("NET: Intel IGB sürücüsü yükleniyor #%d...", i);
            igb_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_IGB;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = igb_send_packet;
                c.drv.has_packet     = igb_has_packet;
                c.drv.receive_packet = igb_receive_packet;
                c.link_up = igb_link_up();
                c.prio    = c.link_up ? 3 : 1;
            }
        } else if (nc->net_type == NET_TYPE_NE2K) {
            kernel_debug("NET: NE2000-PCI sürücüsü yükleniyor #%d...", i);
            ne2k_pci_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_NE2K;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = ne2k_pci_send_packet;
                c.drv.has_packet     = ne2k_pci_has_packet;
                c.drv.receive_packet = ne2k_pci_receive_packet;
                c.link_up = ne2k_pci_link_up();
                c.prio    = c.link_up ? 3 : 1;
            }
        } else if (nc->net_type == NET_TYPE_TULIP) {
            kernel_debug("NET: DEC Tulip sürücüsü yükleniyor #%d...", i);
            tulip_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_TULIP;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = tulip_send_packet;
                c.drv.has_packet     = tulip_has_packet;
                c.drv.receive_packet = tulip_receive_packet;
                c.link_up = tulip_link_up();
                c.prio    = c.link_up ? 3 : 1;
            }
        } else if (nc->net_type == NET_TYPE_WIFI) {
            kernel_debug("NET: WiFi sürücüsü yükleniyor #%d...", i);
            wifi_init(nc);
            if (nc->initialized) {
                c.drv.type           = NET_TYPE_WIFI;
                c.drv.driver_ctx     = nc;
                c.drv.send_packet    = wifi_send_packet;
                c.drv.has_packet     = wifi_has_packet;
                c.drv.receive_packet = wifi_receive_packet;
                c.link_up = wifi_up();
                c.prio    = c.link_up ? 3 : 0;
                kernel_debug("NET: WiFi karti tespit edildi");
            }
        }

        if (c.drv.type != -1) {
            c.mac_valid = net_if.valid;
            if (c.mac_valid) memcpy(c.mac, net_if.mac, NET_MAC_LEN);
            if (c.prio > best.prio) best = c;
        }
    }

    if (best.drv.type != -1) {
        net_apply_candidate(&best);
        serial_printf("[net] active type=%d link=%d\n",
                      net_drv.type, net_link_up() ? 1 : 0);
    }

    /* Kablolu link yoksa USB CDC-ECM / RNDIS tether ve USB Wi-Fi cihazlarini tara */
    usb_net_scan();
    usb_wifi_scan_bus();
#elif defined(__aarch64__)
    if (genet_rpi4_present() && (genet_rpi4_link_up() || !brcm_wifi_hw_present())) {
        net_drv.type           = NET_TYPE_GENET;
        net_drv.driver_ctx     = &net_if;
        net_drv.send_packet    = arm64_genet_drv_send;
        net_drv.has_packet     = arm64_genet_drv_has;
        net_drv.receive_packet = arm64_genet_drv_recv;
        net_drv.poll_rx        = 0;
        genet_rpi4_get_mac(net_if.mac);
        net_if.valid = true;
        serial_printf("[net] active=genet_rpi4 link=%d mac=%02X:%02X:%02X:%02X:%02X:%02X\n",
                      genet_rpi4_link_up() ? 1 : 0,
                      net_if.mac[0], net_if.mac[1], net_if.mac[2],
                      net_if.mac[3], net_if.mac[4], net_if.mac[5]);
    } else if (brcm_wifi_hw_present()) {
        net_drv.type           = NET_TYPE_WIFI;
        net_drv.driver_ctx     = &net_if;
        net_drv.send_packet    = arm64_wifi_drv_send;
        net_drv.has_packet     = arm64_wifi_drv_has;
        net_drv.receive_packet = arm64_wifi_drv_recv;
        net_drv.poll_rx        = 0;
        brcm_wifi_get_mac(net_if.mac);
        net_if.valid = true;
        serial_printf("[net] active=brcm_wifi link=%d mac=%02X:%02X:%02X:%02X:%02X:%02X\n",
                      arm64_wifi_drv_link_up() ? 1 : 0,
                      net_if.mac[0], net_if.mac[1], net_if.mac[2],
                      net_if.mac[3], net_if.mac[4], net_if.mac[5]);
    }
#endif

    if (net_drv.type == -1) {
        kernel_debug("NET: Ag karti sürücüsü yüklenemedi!");
    }
    s_net_ready = true;
#ifdef ARCTIAN_KERNEL_SELFTESTS
    net_v11_selftest();
#endif
}

bool net_send_packet(const uint8_t *data, uint16_t length) {
    if (!net_drv.send_packet || !net_drv.driver_ctx) return false;
    if (length > NET_PKT_MAX) return false;
    uint64_t fl = sched_irq_save();
    spin_lock(&s_net_tx_lock);
    bool ok = net_drv.send_packet(net_drv.driver_ctx, data, length);
    spin_unlock(&s_net_tx_lock);
    sched_irq_restore(fl);
    return ok;
}

bool net_receive_packet(uint8_t *buf, uint16_t *length) {
    if (!net_drv.receive_packet || !net_drv.driver_ctx) return false;

    if (net_if.queue_count > 0) {
        uint16_t idx = net_if.rx_tail;
        if (buf && length && *length >= net_if.pkts[idx].length) {
            memcpy(buf, net_if.pkts[idx].data, net_if.pkts[idx].length);
            *length = net_if.pkts[idx].length;
        } else if (length) {
            *length = net_if.pkts[idx].length;
            return false;
        }
        net_if.pkts[idx].in_use = false;
        net_if.rx_tail = (net_if.rx_tail + 1) % NET_RING_SIZE;
        net_if.queue_count--;
        return true;
    }

    /* F2: cift kopyayi kaldir — surucuden dogrudan cagiranin tamponuna oku. */
    if (!buf || !length) return false;
    uint16_t cap = *length;
    uint16_t pkt_len = cap;
    bool ok = net_drv.receive_packet(net_drv.driver_ctx, buf, &pkt_len);
    if (!ok) return false;
    *length = pkt_len;
    return pkt_len <= cap;
}

__attribute__((noinline))
static int net_poll_rx_single(net_rx_cb_t cb, void *ctx, uint32_t budget) {
    int count = 0;
    for (uint32_t i = 0; i < budget; i++) {
        uint8_t rx_buf[NET_PKT_MAX];
        uint16_t rx_len = sizeof(rx_buf);
        if (!net_drv.receive_packet(net_drv.driver_ctx, rx_buf, &rx_len)) break;
        if (rx_len > 0) cb(rx_buf, rx_len, ctx);
        count++;
    }
    return count;
}

int net_poll_rx(net_rx_cb_t cb, void *ctx, uint32_t budget) {
    if (!cb || budget == 0) return 0;
    int total = 0;
    while (net_if.queue_count > 0 && (uint32_t)total < budget) {
        uint16_t idx = net_if.rx_tail;
        uint16_t len = net_if.pkts[idx].length;
        uint8_t tmp[NET_PKT_MAX];
        if (len > NET_PKT_MAX) len = NET_PKT_MAX;
        memcpy(tmp, net_if.pkts[idx].data, len);
        net_if.pkts[idx].in_use = false;
        net_if.rx_tail = (net_if.rx_tail + 1) % NET_RING_SIZE;
        net_if.queue_count--;
        cb(tmp, len, ctx);
        total++;
    }
    if ((uint32_t)total >= budget) return total;
    if (!net_drv.driver_ctx) return total;
    if (net_drv.poll_rx) {
        total += net_drv.poll_rx(net_drv.driver_ctx, cb, ctx, budget - (uint32_t)total);
    } else if (net_drv.receive_packet) {
        total += net_poll_rx_single(cb, ctx, budget - (uint32_t)total);
    }
    return total;
}

bool net_has_packet(void) {
    if (net_if.queue_count > 0) return true;
    if (net_drv.has_packet && net_drv.driver_ctx) {
        return net_drv.has_packet(net_drv.driver_ctx);
    }
    return false;
}

const uint8_t *net_get_mac(void) {
    if (net_if.valid) return net_if.mac;
    return 0;
}

uint32_t net_rand32(void) {
#ifdef __x86_64__
    static int has_rdrand = -1;
    if (has_rdrand < 0) {
        uint32_t a, b, c, d;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
        has_rdrand = (c & (1u << 30)) ? 1 : 0;
    }
    if (has_rdrand) {
        for (int t = 0; t < 32; t++) {
            uint32_t v; uint8_t ok;
            __asm__ volatile("rdrand %0; setc %1" : "=r"(v), "=qm"(ok));
            if (ok) return v;
        }
    }
    uint64_t tsc;
    __asm__ volatile("rdtsc" : "=A"(tsc));
#elif defined(__aarch64__)
    uint64_t tsc = 0;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(tsc));
#else
    uint64_t tsc = 0;
#endif
    static uint64_t mix = 0x9E3779B97F4A7C15ull;
    mix ^= tsc + 0xA5A5A5A5A5A5A5A5ull;
    mix *= 0x100000001B3ull;
    return (uint32_t)(mix >> 32) ^ (uint32_t)mix;
}

int net_driver_type(void) { return net_drv.type; }

bool net_link_up(void) {
#ifdef __x86_64__
    if (net_drv.type == NET_TYPE_VIRTIO) return virtio_net_link_up();
    if (net_drv.type == NET_TYPE_E1000) return e1000_link_up();
    if (net_drv.type == NET_TYPE_RTL8139) return true;
    if (net_drv.type == NET_TYPE_RTL8169) return rtl8169_link_up();
    if (net_drv.type == NET_TYPE_PCNET) return pcnet_link_up();
    if (net_drv.type == NET_TYPE_VMXNET3) return vmxnet3_link_up();
    if (net_drv.type == NET_TYPE_IGB) return igb_link_up();
    if (net_drv.type == NET_TYPE_NE2K) return ne2k_pci_link_up();
    if (net_drv.type == NET_TYPE_TULIP) return tulip_link_up();
    if (net_drv.type == NET_TYPE_WIFI) return wifi_up();
    if (net_drv.type == NET_TYPE_USB) return usb_net_link_up();
#elif defined(__aarch64__)
    if (net_drv.type == NET_TYPE_GENET) return genet_rpi4_link_up() != 0;
    if (net_drv.type == NET_TYPE_WIFI) return arm64_wifi_drv_link_up();
#endif
    return false;
}

#if defined(ARCTIAN_KERNEL_SELFTESTS) && defined(__x86_64__)
int net_v11_selftest(void) {
    bool rtl_ok = (rtl8169_selftest_layout() == 0);
    bool e1000_ok = (e1000_selftest_64bit() == 0);
    bool dhcp_honesty_ok =
        ipv4_is_virtual_nic_for_dev(NET_TYPE_VIRTIO, PCI_VENDOR_VIRTIO, 0x1041) &&
        ipv4_is_virtual_nic_for_dev(NET_TYPE_E1000, PCI_VENDOR_INTEL, PCI_DEV_E1000_82540EM) &&
        ipv4_is_virtual_nic_for_dev(NET_TYPE_RTL8139, PCI_VENDOR_REALTEK, PCI_DEV_RTL8139) &&
        ipv4_is_virtual_nic_for_dev(NET_TYPE_PCNET, PCI_VENDOR_AMD, PCI_DEV_PCNET_II) &&
        !ipv4_is_virtual_nic_for_dev(NET_TYPE_E1000, PCI_VENDOR_INTEL, 0x15F3) &&
        !ipv4_is_virtual_nic_for_dev(NET_TYPE_E1000, PCI_VENDOR_INTEL, 0x156F) &&
        !ipv4_is_virtual_nic_for_dev(NET_TYPE_RTL8169, PCI_VENDOR_REALTEK, 0x8168) &&
        !ipv4_is_virtual_nic_for_dev(NET_TYPE_WIFI, PCI_VENDOR_INTEL, 0x51F0);
    bool wifi_ok = (iwl_ax201_selftest() == 0) && (ath9k_selftest() == 0) &&
                   (rtw_pci_selftest() == 0) && (usb_wifi_selftest() == 0) &&
                   (wifi_mlme_selftest() == 0);
    bool nic12_ok = (vmxnet3_selftest() == 0) && (igb_selftest() == 0) &&
                    (ne2k_pci_selftest() == 0) && (tulip_selftest() == 0);
    bool pass = rtl_ok && e1000_ok && dhcp_honesty_ok && wifi_ok && nic12_ok;

    serial_printf("[net12] selftest: rtl8169=%s e1000_64=%s nic12(vmxnet3+igb+ne2k+tulip)=%s dhcp_honesty=%s wifi+wpa2_ccmp_loopback=%s -> %s\n",
                  rtl_ok ? "OK" : "FAIL",
                  e1000_ok ? "OK" : "FAIL",
                  nic12_ok ? "OK" : "FAIL",
                  dhcp_honesty_ok ? "OK" : "FAIL",
                  wifi_ok ? "OK" : "FAIL",
                  pass ? "PASS" : "FAIL");
    return pass ? 0 : -1;
}
#endif
