#include "dns.h"
#include "udp.h"
#include "ipv4.h"
#include "net.h"
#include "kernel.h"
#include "clock.h"
#include "sched.h"
#include "sync.h"
#ifdef ARCTIAN_NET_SELFTEST
#include "serial.h"
#endif

/* Kaynak portu sabit 40000 idi; yanit takladi yapan biri hem portu hem
 * sirali xid'i bildigi icin zehirli cevap sikistirabiliyordu. Port ve
 * xid artik her sorguda rastgele (madde 28). */
#define DNS_SRC_PORT_MIN 49152u
static uint16_t dns_src_port = 0;

static uint16_t dns_query_xid = 0;
static int dns_name_len = 0;
static dns_result_t *dns_results_ptr = 0;
static int *dns_count_ptr = 0;
static uint32_t dns_min_ttl_s = 0;
static volatile bool dns_done = false;
static bool dns_bound = false;
static mutex_t s_dns_mutex;
static bool s_dns_mutex_inited = false;

/* TTL + LRU DNS onbellegi: tekrarlanan domain cozumlemelerinde UDP gecikmesini kaldirir. */
#define DNS_CACHE_MAX           64
#define DNS_CACHE_MIN_TTL_S     30u
#define DNS_CACHE_MAX_TTL_S     3600u
#define DNS_CACHE_DEFAULT_TTL_S 300u

typedef struct {
    bool     used;
    char     name[DNS_MAX_NAME_LEN];
    uint8_t  ips[DNS_RESULT_MAX][4];
    uint8_t  ip_count;
    uint64_t expire_ms;
    uint64_t last_used_ms;
} dns_cache_entry_t;

static dns_cache_entry_t s_dns_cache[DNS_CACHE_MAX];
static spinlock_t s_dns_cache_lock = { 0 };

static bool dns_name_eq(const char *a, const char *b) {
    for (;; a++, b++) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return false;
        if (ca == 0) return true;
    }
}

static void dns_name_copy(char *dst, const char *src, int cap) {
    int i = 0;
    for (; src[i] && i < cap - 1; i++) dst[i] = src[i];
    dst[i] = 0;
}

static int dns_encode_name(uint8_t *buf, const char *hostname) {
    int pos = 0;
    const char *p = hostname;
    while (*p) {
        const char *start = p;
        while (*p && *p != '.') p++;
        int len = (int)(p - start);
        if (len > 63) len = 63;
        buf[pos++] = (uint8_t)len;
        for (int i = 0; i < len; i++) buf[pos++] = (uint8_t)start[i];
        if (*p == '.') p++;
    }
    buf[pos++] = 0;
    return pos;
}

static int dns_decode_name(const uint8_t *buf, int offset, int max_len,
                           char *out, int out_max) {
    int opos = 0;
    int pos = offset;
    bool jumped = false;
    int jump_pos = 0;
    int jumps = 0;

    while (pos < max_len && opos < out_max) {
        uint8_t len = buf[pos];
        if (len == 0) {
            if (!jumped) return pos + 1 - offset;
            out[opos] = '\0';
            return jump_pos - offset;
        }
        if ((len & 0xC0) == 0xC0) {
            if (pos + 1 >= max_len) return -1;
            if (!jumped) jump_pos = pos + 2;
            jumped = true;
            /* A->B->A gibi zincirlenen isaretciler dongu kurabilir;
             * yasal cevaplar en fazla bir kac siralama isaretcisi icerir,
             * sayac dolunca cevabi bozuk sayip birakiyoruz. */
            if (++jumps > 8) return -1;
            pos = ((len & 0x3F) << 8) | buf[pos + 1];
            continue;
        }
        pos++;
        if (opos > 0) out[opos++] = '.';
        for (uint8_t i = 0; i < len && pos < max_len && opos < out_max; i++)
            out[opos++] = (char)buf[pos++];
    }
    out[opos] = '\0';
    return 0;
}

static bool dns_cache_lookup(const char *hostname, dns_result_t results[DNS_RESULT_MAX], int *count) {
    uint64_t now = clock_ms();
    bool hit = false;
    uint64_t fl = sched_irq_save();
    spin_lock(&s_dns_cache_lock);
    for (int i = 0; i < DNS_CACHE_MAX; i++) {
        dns_cache_entry_t *e = &s_dns_cache[i];
        if (!e->used) continue;
        if ((int64_t)(now - e->expire_ms) >= 0) {
            e->used = false;
            continue;
        }
        if (dns_name_eq(e->name, hostname)) {
            int n = e->ip_count;
            if (n > DNS_RESULT_MAX) n = DNS_RESULT_MAX;
            for (int r = 0; r < n; r++) {
                for (int k = 0; k < 4; k++) results[r].ip[k] = e->ips[r][k];
            }
            if (count) *count = n;
            e->last_used_ms = now;
            hit = (n > 0);
            break;
        }
    }
    spin_unlock(&s_dns_cache_lock);
    sched_irq_restore(fl);
    return hit;
}

static void dns_cache_store(const char *hostname, const dns_result_t results[DNS_RESULT_MAX],
                            int count, uint32_t ttl_s) {
    if (!hostname || !hostname[0] || count <= 0) return;
    if (ttl_s == 0) ttl_s = DNS_CACHE_DEFAULT_TTL_S;
    else if (ttl_s < DNS_CACHE_MIN_TTL_S) ttl_s = DNS_CACHE_MIN_TTL_S;
    else if (ttl_s > DNS_CACHE_MAX_TTL_S) ttl_s = DNS_CACHE_MAX_TTL_S;

    if (count > DNS_RESULT_MAX) count = DNS_RESULT_MAX;
    uint64_t now = clock_ms();
    uint64_t exp = now + (uint64_t)ttl_s * 1000ull;

    uint64_t fl = sched_irq_save();
    spin_lock(&s_dns_cache_lock);
    int slot = -1;
    int lru = 0;
    uint64_t lru_ts = 0xFFFFFFFFFFFFFFFFull;
    for (int i = 0; i < DNS_CACHE_MAX; i++) {
        dns_cache_entry_t *e = &s_dns_cache[i];
        if (e->used && (int64_t)(now - e->expire_ms) >= 0) {
            e->used = false;
        }
        if (e->used && dns_name_eq(e->name, hostname)) {
            slot = i;
            break;
        }
        if (!e->used) {
            if (slot < 0) slot = i;
        } else if (e->last_used_ms < lru_ts) {
            lru_ts = e->last_used_ms;
            lru = i;
        }
    }
    if (slot < 0) slot = lru;

    dns_cache_entry_t *dst = &s_dns_cache[slot];
    dst->used = true;
    dns_name_copy(dst->name, hostname, (int)sizeof(dst->name));
    dst->ip_count = (uint8_t)count;
    for (int r = 0; r < count; r++) {
        for (int k = 0; k < 4; k++) dst->ips[r][k] = results[r].ip[k];
    }
    dst->expire_ms = exp;
    dst->last_used_ms = now;
    spin_unlock(&s_dns_cache_lock);
    sched_irq_restore(fl);
}

static void dns_cache_clear(void) {
    uint64_t fl = sched_irq_save();
    spin_lock(&s_dns_cache_lock);
    for (int i = 0; i < DNS_CACHE_MAX; i++) s_dns_cache[i].used = false;
    spin_unlock(&s_dns_cache_lock);
    sched_irq_restore(fl);
}

/* udp_bind(dns_src_port) tarafindan cagrilir. */
static void dns_udp_handler(const uint8_t src_ip[4], uint16_t src_port,
                            uint16_t dst_port, const uint8_t *udp_data,
                            uint16_t udp_len) {
    (void)src_ip; (void)dst_port;
    if (__atomic_load_n(&dns_done, __ATOMIC_ACQUIRE) ||
        !dns_results_ptr || !dns_count_ptr || udp_len < 12) return;
    /* Yanit, sorgumuzu gonderdigin sunucudan (port 53) gelmeli ve bir
     * soru kaydi tasimali; uydurma/ektra cevaplar elenir. */
    if (src_port != DNS_PORT) return;
    if ((udp_data[2] & 0x80) == 0) return;          /* QR: yanit olmali */
    if (udp_data[3] & 0x0F) return;                 /* rcode != 0 */
    if (udp_data[4] || udp_data[5] != 1) return;    /* QDCOUNT == 1 */
#ifdef ARCTIAN_NET_SELFTEST
    serial_printf("[dns] rx len=%d xid=%d\n", (int)udp_len,
                  (int)(((uint16_t)udp_data[0] << 8) | udp_data[1]));
#endif
    if (udp_data[0] != ((dns_query_xid >> 8) & 0xFF) ||
        udp_data[1] != (dns_query_xid & 0xFF)) return;

    uint16_t ancount = ((uint16_t)udp_data[6] << 8) | udp_data[7];
    if (ancount == 0) {
        *dns_count_ptr = 0;
        __atomic_store_n(&dns_done, true, __ATOMIC_RELEASE);
        return;
    }

    int pos = 12 + dns_name_len + 4;
    int cnt = 0;
    for (uint16_t a = 0; a < ancount && cnt < DNS_RESULT_MAX; a++) {
        char name[256];
        int name_adv = dns_decode_name(udp_data, pos, udp_len, name, sizeof(name));
        if (name_adv <= 0) break;
        pos += name_adv;
        if (pos + 10 > udp_len) break;

        uint16_t rtype = ((uint16_t)udp_data[pos] << 8) | udp_data[pos + 1];
        pos += 2;
        pos += 2;                 /* class */
        uint32_t rr_ttl = ((uint32_t)udp_data[pos] << 24) |
                          ((uint32_t)udp_data[pos + 1] << 16) |
                          ((uint32_t)udp_data[pos + 2] << 8) |
                          (uint32_t)udp_data[pos + 3];
        pos += 4;                 /* ttl */
        uint16_t rdlen = ((uint16_t)udp_data[pos] << 8) | udp_data[pos + 1];
        pos += 2;

        if (rtype == 1 && rdlen == 4 && pos + 4 <= udp_len) {
            dns_results_ptr[cnt].ip[0] = udp_data[pos];
            dns_results_ptr[cnt].ip[1] = udp_data[pos + 1];
            dns_results_ptr[cnt].ip[2] = udp_data[pos + 2];
            dns_results_ptr[cnt].ip[3] = udp_data[pos + 3];
            if (rr_ttl > 0 && (dns_min_ttl_s == 0 || rr_ttl < dns_min_ttl_s))
                dns_min_ttl_s = rr_ttl;
            cnt++;
        }
        pos += rdlen;
    }

    *dns_count_ptr = cnt;
    __atomic_store_n(&dns_done, true, __ATOMIC_RELEASE);
}

/* Her sorguda yeni rastgele kaynak port: port + xid birlikte tahmin
 * edilemesin diye ikisi de her seferinde yenilenir. */
static void dns_rebind(void) {
    uint16_t p = (uint16_t)(DNS_SRC_PORT_MIN + (net_rand32() % 16383u));
    if (dns_bound && dns_src_port)
        udp_unbind(dns_src_port, dns_udp_handler);
    dns_src_port = p;
    udp_bind(p, dns_udp_handler);
    dns_bound = true;
}

void dns_init(void) {
    if (!s_dns_mutex_inited) {
        mutex_init(&s_dns_mutex);
        s_dns_mutex_inited = true;
    }
    dns_rebind();
}

void dns_set_server(const uint8_t server[4]) {
    bool changed = false;
    for (int i = 0; i < 4; i++) {
        if (ipv4_config.dns_server[i] != server[i]) changed = true;
        ipv4_config.dns_server[i] = server[i];
    }
    if (changed) dns_cache_clear();
}

/* "a.b.c.d" bicimli IPv4 literalini ayristirir (DNS sorgusu gerekmez). */
static bool dns_parse_ipv4_literal(const char *s, uint8_t out[4]) {
    int part = 0;
    uint32_t val = 0;
    int digits = 0;
    for (;; s++) {
        char c = *s;
        if (c >= '0' && c <= '9') {
            val = val * 10u + (uint32_t)(c - '0');
            if (val > 255u) return false;
            digits++;
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || part > 3) return false;
            out[part++] = (uint8_t)val;
            val = 0;
            digits = 0;
            if (c == '\0') break;
        } else {
            return false;
        }
    }
    return part == 4;
}

bool dns_resolve(const char *hostname, dns_result_t results[DNS_RESULT_MAX], int *count) {
    if (!ipv4_config.configured || !hostname || !hostname[0]) return false;

    /* Dotted-quad ise dogrudan kullan (http://IP:port destegi). */
    uint8_t lit[4];
    if (dns_parse_ipv4_literal(hostname, lit)) {
        for (int i = 0; i < 4; i++) results[0].ip[i] = lit[i];
        if (count) *count = 1;
        return true;
    }

    /* TTL onbelleginde varsa ag sorgusu yapmadan hemen don. */
    if (dns_cache_lookup(hostname, results, count)) {
        return true;
    }

    if (!s_dns_mutex_inited) {
        mutex_init(&s_dns_mutex);
        s_dns_mutex_inited = true;
    }
    mutex_lock(&s_dns_mutex);

    /* Kilit beklerken baska bir is parcacigi ayni ismi cozmus olabilir. */
    if (dns_cache_lookup(hostname, results, count)) {
        mutex_unlock(&s_dns_mutex);
        return true;
    }

    if (!dns_bound) dns_init();

    uint8_t query[512];
    for (int i = 0; i < 512; i++) query[i] = 0;

    uint16_t xid = (uint16_t)net_rand32();
    dns_rebind();                      /* yeni port, yeni sorgu */
    query[0] = (xid >> 8) & 0xFF;
    query[1] = xid & 0xFF;
    query[2] = 0x01; query[3] = 0x00;
    query[4] = 0x00; query[5] = 0x01;
    query[6] = 0x00; query[7] = 0x00;
    query[8] = 0x00; query[9] = 0x00;
    query[10] = 0x00; query[11] = 0x00;

    int name_len = dns_encode_name(query + 12, hostname);
    int qpos = 12 + name_len;
    query[qpos++] = 0x00; query[qpos++] = 0x01;
    query[qpos++] = 0x00; query[qpos++] = 0x01;

    int local_cnt = 0;
    dns_query_xid = xid;
    dns_name_len = name_len;
    dns_results_ptr = results;
    dns_count_ptr = count ? count : &local_cnt;
    dns_min_ttl_s = 0;
    __atomic_store_n(&dns_done, false, __ATOMIC_RELEASE);
    *dns_count_ptr = 0;

    if (!udp_send(ipv4_config.dns_server, dns_src_port, DNS_PORT, query, qpos)) {
#ifdef ARCTIAN_NET_SELFTEST
        serial_printf("[dns] udp_send FAILED\n");
#endif
        dns_results_ptr = 0;
        dns_count_ptr = 0;
        mutex_unlock(&s_dns_mutex);
        return false;
    }
#ifdef ARCTIAN_NET_SELFTEST
    serial_printf("[dns] query sent xid=%d name=%s\n", (int)xid, hostname);
#endif

    /* Yanit kaybina karsi 3 kez gonder; kisa hizli yoklamadan sonra CPU yakmadan 1ms uyu. */
    for (int attempt = 0; attempt < 3 && !__atomic_load_n(&dns_done, __ATOMIC_ACQUIRE); attempt++) {
        for (int fast = 0; fast < 24 && !__atomic_load_n(&dns_done, __ATOMIC_ACQUIRE); fast++) {
            for (int w = 0; w < 400; w++) { cpu_relax(); }
            ipv4_poll();
        }
        uint64_t deadline = clock_ms() + 1500;
        while (!__atomic_load_n(&dns_done, __ATOMIC_ACQUIRE) && (int64_t)(clock_ms() - deadline) < 0) {
            sched_sleep_ms(1);
            ipv4_poll();
        }
        if (!__atomic_load_n(&dns_done, __ATOMIC_ACQUIRE) && attempt < 2) {
            if (!udp_send(ipv4_config.dns_server, dns_src_port, DNS_PORT, query, qpos))
                break;
#ifdef ARCTIAN_NET_SELFTEST
            serial_printf("[dns] retry xid=%d name=%s\n", (int)xid, hostname);
#endif
        }
    }

    int got_cnt = *dns_count_ptr;
    uint32_t ttl_s = dns_min_ttl_s;
    bool ok = __atomic_load_n(&dns_done, __ATOMIC_ACQUIRE) && (got_cnt > 0);
    dns_results_ptr = 0;
    dns_count_ptr = 0;
    mutex_unlock(&s_dns_mutex);

    if (ok) {
        dns_cache_store(hostname, results, got_cnt, ttl_s);
    }
    return ok;
}
