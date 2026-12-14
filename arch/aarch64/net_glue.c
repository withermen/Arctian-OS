#include "arch.h"
#include "asi.h"
#include "kernel.h"
#include "clock.h"
#include "serial.h"
#include "sched.h"
#include "sync.h"
#include "caps.h"
#include "alloc.h"
#include "afs.h"
#include "net.h"
#include "ipv4.h"
#include "ipv6.h"
#include "arp.h"
#include "tcp.h"
#include "socket.h"
#include "dns.h"
#include "http.h"
#include "https.h"
#include "firewall.h"
#include "ntp.h"
#include "net_task.h"

#include <stdarg.h>
#include <string.h>

extern int vsnprintf(char *out, size_t cap, const char *fmt, va_list ap);

/* =========================================================================
 * Cooperative network polling flag
 * ========================================================================= */
static volatile int s_net_stack_ready = 0;
static volatile int s_coop_polling    = 0;

void arm64_net_coop_poll(void) {
    if (!s_net_stack_ready) return;
    if (__atomic_exchange_n(&s_coop_polling, 1, __ATOMIC_ACQ_REL) != 0) return;
    tcp_poll();
    __atomic_store_n(&s_coop_polling, 0, __ATOMIC_RELEASE);
}

/* =========================================================================
 * Clock & Time glue (clock.h)
 * ========================================================================= */
static uint64_t s_unix_base = 1797000000ULL;

void clock_init(void) {}

uint64_t clock_ms(void) {
    return timer_uptime_ms();
}

uint64_t clock_uptime_ms(void) {
    return timer_uptime_ms();
}

void clock_sleep_ms(uint32_t ms) {
    if (ms == 0) {
        arm64_net_coop_poll();
        return;
    }
    uint64_t deadline = timer_uptime_ms() + (uint64_t)ms;
    for (;;) {
        arm64_net_coop_poll();
        uint64_t now = timer_uptime_ms();
        if (now >= deadline) break;
        uint64_t rem = deadline - now;
        udelay((rem > 1ULL) ? 1000ULL : (rem * 1000ULL));
    }
}

uint32_t clock_unix(void) {
    return (uint32_t)(s_unix_base + (timer_uptime_ms() / 1000ULL));
}

void clock_set_unix(uint32_t unix_sec) {
    uint64_t up = timer_uptime_ms() / 1000ULL;
    s_unix_base = ((uint64_t)unix_sec > up) ? ((uint64_t)unix_sec - up) : 0ULL;
}

bool clock_now(asi_datetime_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    return false;
}

int64_t clock_ntp_offset(void) { return 0; }
void clock_set_tz_offset(int minutes) { (void)minutes; }
int  clock_tz_offset(void) { return 0; }

/* =========================================================================
 * Serial & Kernel Debug glue (serial.h, kernel.h)
 * ========================================================================= */
void serial_init(void) {}

void serial_putc(char c) {
    uart_putc(c);
}

void serial_puts(const char *s) {
    if (s) uart_puts(s);
}

void serial_printf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt ? fmt : "", ap);
    va_end(ap);
    uart_puts(buf);
}

void kernel_debug(const char *message, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, message);
    vsnprintf(buf, sizeof(buf), message ? message : "", ap);
    va_end(ap);
    uart_printf("[kdbg] %s\n", buf);
}

/* =========================================================================
 * Scheduler & IRQ glue (sched.h)
 * ========================================================================= */
uint64_t sched_irq_save(void) {
    uint64_t daif;
    __asm__ volatile("mrs %0, daif\n\tmsr daifset, #2" : "=r"(daif) :: "memory");
    return daif;
}

void sched_irq_restore(uint64_t flags) {
    __asm__ volatile("msr daif, %0" :: "r"(flags) : "memory");
}

void sched_yield(void) {
    arm64_net_coop_poll();
    __asm__ volatile("yield" ::: "memory");
}

void sched_sleep_ms(uint32_t ms) {
    clock_sleep_ms(ms);
}

sched_tid_t sched_current(void) {
    return 0;
}

/* =========================================================================
 * Spinlock & Mutex glue (sync.h)
 * ========================================================================= */
void spin_init(spinlock_t *l) {
    if (l) __atomic_store_n(&l->v, 0, __ATOMIC_RELAXED);
}

void spin_lock(spinlock_t *l) {
    if (!l) return;
    while (__atomic_exchange_n(&l->v, 1, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&l->v, __ATOMIC_RELAXED)) {
            cpu_relax();
        }
    }
}

void spin_unlock(spinlock_t *l) {
    if (l) __atomic_store_n(&l->v, 0, __ATOMIC_RELEASE);
}

void mutex_init(mutex_t *m) {
    if (!m) return;
    spin_init(&m->lock);
    m->locked = 0;
    m->owner  = -1;
    m->wq.n   = 0;
}

int mutex_trylock(mutex_t *m) {
    if (!m) return 0;
    uint64_t f = sched_irq_save();
    spin_lock(&m->lock);
    int ok = 0;
    if (!m->locked) {
        m->locked = 1;
        m->owner  = sched_current();
        ok = 1;
    }
    spin_unlock(&m->lock);
    sched_irq_restore(f);
    return ok;
}

void mutex_lock(mutex_t *m) {
    if (!m) return;
    while (!mutex_trylock(m)) {
        sched_yield();
    }
}

void mutex_unlock(mutex_t *m) {
    if (!m) return;
    uint64_t f = sched_irq_save();
    spin_lock(&m->lock);
    m->locked = 0;
    m->owner  = -1;
    spin_unlock(&m->lock);
    sched_irq_restore(f);
}

/* =========================================================================
 * Capabilities & Allocator stats glue (caps.h, alloc.h)
 * ========================================================================= */
uint32_t caps_current(void) { return CAP_ALL; }
void caps_set(uint32_t mask) { (void)mask; }
void caps_clear(void) {}

size_t kmalloc_total(void) {
    size_t total = 0;
    heap_get_stats(&total, NULL, NULL);
    return total;
}

size_t kmalloc_used(void) {
    size_t used = 0;
    heap_get_stats(NULL, &used, NULL);
    return used;
}

/* =========================================================================
 * Minimal AFS stubs for firewall.c & Linux auxval stubs for libgcc/mbedTLS
 * ========================================================================= */
unsigned long getauxval(unsigned long type) { (void)type; return 0UL; }
unsigned long __getauxval(unsigned long type) { (void)type; return 0UL; }

int      afs_is_locked(void) { return 1; }
void    *afs_create_handle(const char *name) { (void)name; return NULL; }
int      afs_write_handle(void *h, const void *data, uint32_t size) {
    (void)h; (void)data; (void)size;
    return -1;
}
uint32_t afs_read_path(const char *path, void *buf, uint32_t size) {
    (void)path; (void)buf; (void)size;
    return 0;
}
void     afs_get_subject(int *uid, int *gid) {
    if (uid) *uid = 0;
    if (gid) *gid = 0;
}
void     afs_set_subject(int uid, int gid) {
    (void)uid; (void)gid;
}

/* =========================================================================
 * genet_rpi4 / brcm_wifi -> net_driver_t adapter (for kernel_plus/drivers/net.c)
 * ========================================================================= */
static uint8_t  s_genet_peek_buf[NET_PKT_MAX];
static uint16_t s_genet_peek_len = 0;

static uint8_t  s_wifi_peek_buf[NET_PKT_MAX];
static uint16_t s_wifi_peek_len = 0;

bool arm64_genet_drv_send(void *ctx, const uint8_t *data, uint16_t length) {
    (void)ctx;
    return genet_rpi4_send(data, (uint32_t)length) == 0;
}

bool arm64_genet_drv_has(void *ctx) {
    (void)ctx;
    if (s_genet_peek_len > 0) return true;
    int r = genet_rpi4_recv(s_genet_peek_buf, sizeof(s_genet_peek_buf));
    if (r > 0 && r <= NET_PKT_MAX) {
        s_genet_peek_len = (uint16_t)r;
        return true;
    }
    return false;
}

bool arm64_genet_drv_recv(void *ctx, uint8_t *buf, uint16_t *length) {
    (void)ctx;
    if (!buf || !length || *length == 0) return false;
    if (s_genet_peek_len > 0) {
        if (*length < s_genet_peek_len) {
            *length = s_genet_peek_len;
            return false;
        }
        memcpy(buf, s_genet_peek_buf, s_genet_peek_len);
        *length = s_genet_peek_len;
        s_genet_peek_len = 0;
        return true;
    }
    int r = genet_rpi4_recv(buf, (uint32_t)*length);
    if (r > 0) {
        *length = (uint16_t)r;
        return true;
    }
    return false;
}

bool arm64_wifi_drv_link_up(void) {
    brcm_wifi_status_t wst;
    if (brcm_wifi_status(&wst) == 0 && wst.state == BRCM_WIFI_STATE_CONNECTED) {
        return true;
    }
    return false;
}

bool arm64_wifi_drv_send(void *ctx, const uint8_t *data, uint16_t length) {
    (void)ctx;
    return brcm_wifi_send(data, (uint32_t)length) == 0;
}

bool arm64_wifi_drv_has(void *ctx) {
    (void)ctx;
    if (s_wifi_peek_len > 0) return true;
    int r = brcm_wifi_recv(s_wifi_peek_buf, sizeof(s_wifi_peek_buf));
    if (r > 0 && r <= NET_PKT_MAX) {
        s_wifi_peek_len = (uint16_t)r;
        return true;
    }
    return false;
}

bool arm64_wifi_drv_recv(void *ctx, uint8_t *buf, uint16_t *length) {
    (void)ctx;
    if (!buf || !length || *length == 0) return false;
    if (s_wifi_peek_len > 0) {
        if (*length < s_wifi_peek_len) {
            *length = s_wifi_peek_len;
            return false;
        }
        memcpy(buf, s_wifi_peek_buf, s_wifi_peek_len);
        *length = s_wifi_peek_len;
        s_wifi_peek_len = 0;
        return true;
    }
    int r = brcm_wifi_recv(buf, (uint32_t)*length);
    if (r > 0) {
        *length = (uint16_t)r;
        return true;
    }
    return false;
}

/* =========================================================================
 * ASI network & firewall wiring
 * ========================================================================= */
static int glue_net_has(void) {
    return net_has_packet() ? 1 : 0;
}

static void glue_net_ip(uint8_t out[4]) {
    if (!out) return;
    for (int i = 0; i < 4; i++) out[i] = ipv4_config.src_ip[i];
}

static void glue_net_netmask(uint8_t out[4]) {
    if (!out) return;
    for (int i = 0; i < 4; i++) out[i] = ipv4_config.subnet_mask[i];
}

static void glue_net_gateway(uint8_t out[4]) {
    if (!out) return;
    for (int i = 0; i < 4; i++) out[i] = ipv4_config.gateway[i];
}

static void glue_net_dns(uint8_t out[4]) {
    if (!out) return;
    for (int i = 0; i < 4; i++) out[i] = ipv4_config.dns_server[i];
}

static int glue_net_configured(void) {
    return ipv4_config.configured ? 1 : 0;
}

static int glue_net_autoconfig(void) {
    net_init();
    ipv4_config_dhcp();
    ipv6_send_rs();
    return ipv4_config.configured ? 0 : -1;
}

static void glue_net_poll(void) {
    ipv4_poll();
    tcp_poll();
}

static int glue_net_dns_resolve(const char *host, uint8_t out_ip[4]) {
    if (!host || !out_ip) return -1;
    dns_result_t r[DNS_RESULT_MAX];
    int n = 0;
    if (!dns_resolve(host, r, &n) || n <= 0) return -1;
    for (int i = 0; i < 4; i++) out_ip[i] = r[0].ip[i];
    return 0;
}

static int glue_net_tcp_connect(const uint8_t ip[4], uint16_t port) {
    return tcp_connect(ip, port);
}

static int glue_net_tcp_send(int c, const void *d, uint32_t n) {
    return tcp_send(c, (const uint8_t *)d, (uint16_t)n) ? 0 : -1;
}

static int glue_net_tcp_recv(int c, void *b, uint32_t n) {
    return tcp_receive(c, (uint8_t *)b, (uint16_t)n);
}

static int glue_net_tcp_close(int c) {
    return tcp_close(c) ? 0 : -1;
}

static int glue_net_tcp_state(int c) {
    return tcp_state(c);
}

static int glue_net_sock_socket(int type) {
    int t = (type == ASI_SOCK_DGRAM) ? KSOCK_DGRAM : KSOCK_STREAM;
    return ksock_socket(KSOCK_AF_INET, t, 0);
}

static int glue_net_sock_bind(int fd, const uint8_t ip[4], uint16_t port) {
    return ksock_bind(fd, ip, port);
}

static int glue_net_sock_listen(int fd) {
    return ksock_listen(fd);
}

static int glue_net_sock_accept(int fd) {
    return ksock_accept(fd);
}

static int glue_net_sock_connect(int fd, const uint8_t ip[4], uint16_t port) {
    return ksock_connect(fd, ip, port);
}

static int glue_net_sock_send(int fd, const void *d, uint32_t n) {
    return ksock_send(fd, d, n);
}

static int glue_net_sock_recv(int fd, void *b, uint32_t n) {
    return ksock_recv(fd, b, n);
}

static int glue_net_sock_close(int fd) {
    return ksock_close(fd);
}

static int glue_net_sock_state(int fd) {
    return ksock_state(fd);
}

static int glue_net_sock_port(int fd) {
    return ksock_port(fd);
}

static const char *glue_net_http_get(const char *url, uint32_t *len_out) {
    return https_fetch_body(url, len_out);
}

static const char *glue_net_http_request(const char *method, const char *url,
                                         const char *content_type, const char *extra_headers,
                                         const void *body, uint32_t body_len,
                                         int *status_out, uint32_t *len_out) {
    return https_request(method, url, content_type, extra_headers,
                         body, body_len, status_out, len_out);
}

static int glue_net_download(const char *url, void *dst, uint32_t cap, uint32_t *len_out) {
    if (!url || !dst) return -1;
    if (url[0] == 'h' && url[1] == 't' && url[2] == 't' && url[3] == 'p' && url[4] == 's') {
        uint32_t n = 0;
        const char *body = https_fetch_body(url, &n);
        if (!body || n == 0) return -1;
        if (n > cap) return -2;
        memcpy(dst, body, n);
        if (len_out) *len_out = n;
        return 0;
    }
    return http_download(url, dst, cap, len_out);
}

void arm64_net_stack_init(asi_net_t *net_api, asi_firewall_t *fw_api) {
    net_init();
    ipv4_init();
    arp_init();
    ipv6_init();
    tcp_init();
    ksock_init();
    firewall_init();
    dns_init();
    net_task_init();

    s_net_stack_ready = 1;

    if (net_link_up()) {
        ipv4_config_dhcp();
        ipv6_send_rs();
    }

    if (net_api) {
        net_api->has           = glue_net_has;
        net_api->ip            = glue_net_ip;
        net_api->netmask       = glue_net_netmask;
        net_api->gateway       = glue_net_gateway;
        net_api->dns           = glue_net_dns;
        net_api->configured    = glue_net_configured;
        net_api->autoconfig    = glue_net_autoconfig;
        net_api->poll          = glue_net_poll;
        net_api->dns_resolve   = glue_net_dns_resolve;
        net_api->tcp_connect   = glue_net_tcp_connect;
        net_api->tcp_send      = glue_net_tcp_send;
        net_api->tcp_recv      = glue_net_tcp_recv;
        net_api->tcp_close     = glue_net_tcp_close;
        net_api->tcp_state     = glue_net_tcp_state;
        net_api->sock_socket   = glue_net_sock_socket;
        net_api->sock_bind     = glue_net_sock_bind;
        net_api->sock_listen   = glue_net_sock_listen;
        net_api->sock_accept   = glue_net_sock_accept;
        net_api->sock_connect  = glue_net_sock_connect;
        net_api->sock_send     = glue_net_sock_send;
        net_api->sock_recv     = glue_net_sock_recv;
        net_api->sock_close    = glue_net_sock_close;
        net_api->sock_state    = glue_net_sock_state;
        net_api->sock_port     = glue_net_sock_port;
        net_api->http_get      = glue_net_http_get;
        net_api->https_get     = glue_net_http_get;
        net_api->download      = glue_net_download;
        net_api->dl_size       = http_head_length;
        net_api->http_request  = glue_net_http_request;
        net_api->last_url      = https_fetch_last_url;
        net_api->cookie_set    = https_cookie_set;
        net_api->cookie_set2   = https_cookie_set2;
        net_api->cookie_export = https_ck_export;
        net_api->ws_open       = https_ws_open;
        net_api->ws_send       = https_ws_send;
        net_api->ws_recv       = https_ws_recv;
        net_api->ws_state      = https_ws_state;
        net_api->ws_close      = https_ws_close;
        net_api->submit        = net_task_submit;
        net_api->busy          = net_task_busy;
        net_api->service       = net_task_service;
    }

    if (fw_api) {
        fw_api->enabled     = firewall_enabled;
        fw_api->set_enabled = firewall_set_enabled;
        fw_api->count       = firewall_count;
        fw_api->rule        = firewall_get_rule;
        fw_api->add         = firewall_add_rule;
        fw_api->remove      = firewall_remove_rule;
        fw_api->clear       = firewall_clear;
        fw_api->save        = firewall_save;
        fw_api->load        = firewall_load;
        fw_api->selftest    = firewall_selftest;
    }

    uart_printf("[net] TCP/IP + DNS + DHCP + HTTP + mbedTLS TLS 1.3 initialized\n");
}
