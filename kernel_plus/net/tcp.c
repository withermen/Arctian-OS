#include "tcp.h"
#include "sched.h"
#include "spinlock.h"
#include "alloc.h"
#include "ipv4.h"
#include "net.h"
#include "net_task.h"
#include "firewall.h"
#include "kernel.h"
#include "clock.h"
#include "serial.h"
#include <string.h>

static tcp_connection_t tcp_connections[TCP_MAX_CONNECTIONS];
static spinlock_t net_lock = SPINLOCK_INIT;
static uint16_t tcp_ephemeral_port = 1024;
static uint32_t tcp_ticks = 0;
static uint32_t s_isn_counter = 0;

/* F2: Dinamik sira disi (OOO) yeniden birlestirme kuyrugu (yalniz OOO gelince kmalloc) */
typedef struct {
    bool     used;
    uint32_t seq;
    uint16_t len;
    uint8_t *data;
} tcp_ooo_slot_t;

typedef struct {
    tcp_ooo_slot_t slots[TCP_OOO_SLOTS];
} tcp_ooo_queue_t;

typedef struct {
    bool     valid;
    uint8_t  dst_ip[4];
    uint16_t len;
    uint8_t  buf[1500];
} tcp_tx_pkt_t;

static inline uint64_t tcp_rdtsc(void) {
#ifdef __x86_64__
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
#elif defined(__aarch64__)
    uint64_t cnt;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(cnt));
    return cnt;
#else
    return 0;
#endif
}

static inline bool tcp_rdrand64(uint64_t *out) {
#ifdef __x86_64__
    static int has_rdrand = -1;
    if (has_rdrand < 0) {
        uint32_t eax, ebx, ecx, edx;
        __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
        has_rdrand = (ecx & (1u << 30)) ? 1 : 0;
    }
    if (!has_rdrand) return false;
    for (int i = 0; i < 8; i++) {
        uint8_t ok = 0;
        uint64_t val = 0;
        __asm__ volatile("rdrand %0; setc %1" : "=r"(val), "=qm"(ok));
        if (ok) { *out = val; return true; }
    }
    return false;
#elif defined(__aarch64__)
    uint64_t cnt = 0;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(cnt));
    cnt ^= (uint64_t)(uintptr_t)out * 0x9E3779B97F4A7C15ULL;
    cnt ^= cnt >> 30;
    cnt *= 0xbf58476d1ce4e5b9ULL;
    cnt ^= cnt >> 27;
    cnt *= 0x94d049bb133111ebULL;
    cnt ^= cnt >> 31;
    *out = cnt;
    return true;
#else
    (void)out;
    return false;
#endif
}

static inline uint64_t tcp_avalanche64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

/* F2: Kriptografik karisimli / entropi tabanli ISN uretici */
static uint32_t tcp_gen_isn(const uint8_t local_ip[4], uint16_t local_port,
                            const uint8_t remote_ip[4], uint16_t remote_port) {
    uint64_t tsc = tcp_rdtsc();
    uint64_t ms  = clock_ms();
    uint32_t seq_cnt = __atomic_add_fetch(&s_isn_counter, 1u, __ATOMIC_RELAXED);
    uint64_t rdr = 0;
    (void)tcp_rdrand64(&rdr);

    uint64_t lip = ((uint64_t)local_ip[0] << 24) | ((uint64_t)local_ip[1] << 16) |
                   ((uint64_t)local_ip[2] << 8)  | (uint64_t)local_ip[3];
    uint64_t rip = ((uint64_t)remote_ip[0] << 24) | ((uint64_t)remote_ip[1] << 16) |
                   ((uint64_t)remote_ip[2] << 8)  | (uint64_t)remote_ip[3];
    uint64_t tuple1 = (lip << 32) | rip;
    uint64_t tuple2 = ((uint64_t)local_port << 16) | (uint64_t)remote_port | ((uint64_t)seq_cnt << 32);

    uint64_t h = tcp_avalanche64(tsc ^ 0x517cc1b727220a95ULL);
    h = tcp_avalanche64(h ^ rdr ^ (ms * 0x9e3779b97f4a7c15ULL));
    h = tcp_avalanche64(h ^ tuple1);
    h = tcp_avalanche64(h ^ tuple2);

    uint32_t isn = (uint32_t)(h ^ (h >> 32));
    return isn ? isn : 0x9E3779B9u;
}

static void tcp_ooo_free_all(tcp_connection_t *c) {
    if (!c || !c->ooo) return;
    tcp_ooo_queue_t *q = (tcp_ooo_queue_t *)c->ooo;
    for (int i = 0; i < TCP_OOO_SLOTS; i++) {
        if (q->slots[i].used && q->slots[i].data) {
            kfree(q->slots[i].data);
        }
        q->slots[i].data = 0;
        q->slots[i].used = false;
    }
    kfree(q);
    c->ooo = 0;
}

static void tcp_newreno_init(tcp_connection_t *c) {
    c->cwnd = 10u * TCP_MSS;  /* RFC 6928 IW10 (14600 bayt) */
    c->ssthresh = TCP_TXBUF_SIZE;
    c->dup_acks = 0;
    c->in_recovery = 0;
    c->fast_retx_pending = 0;
    c->recover_seq = c->send_seq;
    c->fin_received = 0;
    c->fin_seq = 0;
}

static void tcp_rtt_init(tcp_connection_t *c) {
    c->srtt8 = 0;
    c->rttvar4 = 0;
    c->rto_ms = TCP_RETRANSMIT_TIMEOUT;
    c->rtt_valid = 0;
    c->rtt_measuring = 0;
    c->rtt_seq = 0;
    c->rtt_ts = 0;
}

static inline void tcp_clear_children(tcp_connection_t *c) {
    for (int i = 0; i < TCP_LISTEN_BACKLOG; i++)
        c->child_ids[i] = -1;
}

static void tcp_release_conn(tcp_connection_t *c) {
    if (!c) return;
    tcp_ooo_free_all(c);
    if (c->send_buffer) {
        kfree(c->send_buffer);
        c->send_buffer = 0;
    }
    if (c->recv_buffer) {
        kfree(c->recv_buffer);
        c->recv_buffer = 0;
    }
    c->state = TCP_STATE_CLOSED;
    c->send_buf_head = 0;
    c->send_buf_len = 0;
    c->recv_buf_head = 0;
    c->recv_buf_tail = 0;
    tcp_clear_children(c);
    c->dup_acks = 0;
    c->in_recovery = 0;
    c->fast_retx_pending = 0;
    c->fin_received = 0;
    c->fin_seq = 0;
    c->nodelay = 0;
    c->keepalive = 0;
    c->keepalive_probes = 0;
    c->keepalive_ts = 0;
    tcp_rtt_init(c);
}

static inline uint32_t tcp_now(void) { return (uint32_t)clock_ms(); }
static inline bool tcp_ms_due(uint32_t start, uint32_t timeout_ms) {
    return (int32_t)(tcp_now() - start) >= (int32_t)timeout_ms;
}

/* RFC 6298: Jacobson SRTT/RTTVAR tabanli RTO + ustel geri cekilme */
static void tcp_rtt_sample(tcp_connection_t *c, uint32_t ack) {
    if (!c->rtt_measuring) return;
    if ((int32_t)(ack - c->rtt_seq) < 0) return;

    int32_t rtt = (int32_t)(tcp_now() - c->rtt_ts);
    if (rtt < 1) rtt = 1;
    uint32_t r = (uint32_t)rtt;

    if (!c->rtt_valid) {
        c->srtt8   = r << 3;
        c->rttvar4 = r << 1;
        c->rtt_valid = 1;
    } else {
        uint32_t srtt = c->srtt8 >> 3;
        uint32_t abs_d = (r > srtt) ? (r - srtt) : (srtt - r);
        c->rttvar4 = c->rttvar4 - (c->rttvar4 >> 2) + abs_d;
        c->srtt8   = c->srtt8 - (c->srtt8 >> 3) + r;
    }
    uint32_t var = (c->rttvar4 > 4u) ? c->rttvar4 : 4u;
    uint32_t rto = (c->srtt8 >> 3) + var;
    if (rto < TCP_RTO_MIN) rto = TCP_RTO_MIN;
    if (rto > TCP_RTO_MAX) rto = TCP_RTO_MAX;
    c->rto_ms = rto;
    c->rtt_measuring = 0;
}

static inline uint32_t tcp_rto(const tcp_connection_t *c) {
    uint32_t r = c->rto_ms ? c->rto_ms : TCP_RETRANSMIT_TIMEOUT;
    uint8_t count = c->retransmit_count;
    if (count > 5) count = 5;
    uint32_t scaled = r << count;
    if (scaled > TCP_RTO_MAX) scaled = TCP_RTO_MAX;
    if (scaled < TCP_RTO_MIN) scaled = TCP_RTO_MIN;
    return scaled;
}

static inline uint16_t htons16(uint16_t v) {
    return (uint16_t)((v >> 8) | (v << 8));
}

static inline uint32_t htonl32(uint32_t v) {
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
           ((v & 0x00FF0000u) >> 8) | ((v & 0xFF000000u) >> 24);
}

void tcp_init(void) {
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        tcp_connections[i].state = TCP_STATE_CLOSED;
        tcp_connections[i].send_buffer = 0;
        tcp_connections[i].send_buf_head = 0;
        tcp_connections[i].send_buf_len = 0;
        tcp_connections[i].recv_buffer = 0;
        tcp_connections[i].recv_buf_head = 0;
        tcp_connections[i].recv_buf_tail = 0;
        tcp_connections[i].send_seq = 0;
        tcp_connections[i].recv_ack = 0;
        tcp_connections[i].send_unack = 0;
        tcp_connections[i].retransmit_count = 0;
        tcp_connections[i].retransmit_timer = 0;
        tcp_connections[i].last_activity = 0;
        tcp_clear_children(&tcp_connections[i]);
        tcp_connections[i].peer_window = 0;
        tcp_connections[i].idle_ms = 0;
        tcp_connections[i].ooo = 0;
        tcp_connections[i].nodelay = 0;
        tcp_connections[i].keepalive = 0;
        tcp_connections[i].keepalive_probes = 0;
        tcp_connections[i].keepalive_ts = 0;
        tcp_newreno_init(&tcp_connections[i]);
        tcp_rtt_init(&tcp_connections[i]);
    }
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
#ifdef ARCTIAN_NET_SELFTEST
    tcp_10_selftest();
#endif
}

static int tcp_alloc_conn_locked(uint8_t init_state) {
    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        if (tcp_connections[i].state == TCP_STATE_CLOSED) {
            tcp_connection_t *c = &tcp_connections[i];
            c->state = init_state;
            c->send_buf_head = 0;
            c->send_buf_len = 0;
            c->recv_buf_head = 0;
            c->recv_buf_tail = 0;
            c->retransmit_count = 0;
            c->retransmit_timer = tcp_now();
            c->send_unack = 0;
            tcp_clear_children(c);
            c->peer_window = TCP_MSS;
            c->idle_ms = tcp_now();
            c->nodelay = 0;
            c->keepalive = 0;
            c->keepalive_probes = 0;
            c->keepalive_ts = c->idle_ms;
            tcp_ooo_free_all(c);
            tcp_newreno_init(c);
            tcp_rtt_init(c);
            if (!c->send_buffer) {
                c->send_buffer = (uint8_t *)kmalloc(TCP_TXBUF_SIZE);
                if (!c->send_buffer) {
                    c->state = TCP_STATE_CLOSED;
                    return -1;
                }
            }
            if (!c->recv_buffer) {
                c->recv_buffer = (uint8_t *)kmalloc(TCP_RXBUF_SIZE);
                if (!c->recv_buffer) {
                    kfree(c->send_buffer);
                    c->send_buffer = 0;
                    c->state = TCP_STATE_CLOSED;
                    return -1;
                }
            }
            c->wscale_shift = TCP_WSCALE_SHIFT;
            c->peer_wscale = 0;
            c->last_adv_win = TCP_RXBUF_SIZE;
            c->ack_pending = 0;
            c->ack_pkts = 0;
            c->ack_ts = 0;
            return i;
        }
    }
    return -1;
}

static int tcp_alloc_conn(uint8_t init_state) {
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    int id = tcp_alloc_conn_locked(init_state);
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    return id;
}

static inline bool tcp_id_ok(int conn_id) {
    return conn_id >= 0 && conn_id < TCP_MAX_CONNECTIONS;
}

typedef uint32_t tcp_u32u __attribute__((aligned(1), may_alias));
typedef uint16_t tcp_u16u __attribute__((aligned(1), may_alias));

static uint16_t tcp_calc_checksum(const uint8_t *src_ip, const uint8_t *dst_ip,
                                  const uint8_t *tcp_segment, uint16_t tcp_len) {
    uint64_t sum = 0;
    sum += *(const tcp_u32u *)src_ip;
    sum += *(const tcp_u32u *)dst_ip;
    sum += ((uint32_t)IPV4_PROTO_TCP << 8) | ((uint32_t)htons16(tcp_len) << 16);

    const uint8_t *p = tcp_segment;
    uint16_t rem = tcp_len;
    while (rem >= 8u) {
        sum += *(const tcp_u32u *)p;
        sum += *(const tcp_u32u *)(p + 4);
        p += 8;
        rem -= 8u;
    }
    if (rem >= 4u) {
        sum += *(const tcp_u32u *)p;
        p += 4;
        rem -= 4u;
    }
    if (rem >= 2u) {
        sum += *(const tcp_u16u *)p;
        p += 2;
        rem -= 2u;
    }
    if (rem) sum += (uint32_t)*p;

    sum = (sum & 0xFFFFFFFFull) + (sum >> 32);
    sum = (sum & 0xFFFFFFFFull) + (sum >> 32);
    uint32_t s32 = (uint32_t)((sum & 0xFFFFu) + (sum >> 16));
    s32 = (s32 & 0xFFFFu) + (s32 >> 16);
    return htons16((uint16_t)~s32);
}

/* Dairesel TX halkasi yardimcilari (O(1) ekleme + peek) */
static inline void tcp_tx_write(tcp_connection_t *c, const uint8_t *src, uint32_t len) {
    if (!c->send_buffer || len == 0) return;
    uint32_t pos = (c->send_buf_head + c->send_buf_len) & TCP_TXBUF_MASK;
    uint32_t first = TCP_TXBUF_SIZE - pos;
    if (first > len) first = len;
    memcpy(&c->send_buffer[pos], src, first);
    if (len > first) memcpy(&c->send_buffer[0], src + first, len - first);
    c->send_buf_len += len;
}

static inline void tcp_tx_peek(const tcp_connection_t *c, uint8_t *dst, uint32_t len) {
    if (!c->send_buffer || len == 0) return;
    uint32_t pos = c->send_buf_head & TCP_TXBUF_MASK;
    uint32_t first = TCP_TXBUF_SIZE - pos;
    if (first > len) first = len;
    memcpy(dst, &c->send_buffer[pos], first);
    if (len > first) memcpy(dst + first, &c->send_buffer[0], len - first);
}

/* F3: dairesel RX tamponu — her tcp_receive'de memmove yok (O(1)). */
static inline void tcp_rx_write(tcp_connection_t *c, const uint8_t *src, uint32_t len) {
    if (!c->recv_buffer || len == 0) return;
    uint32_t pos = c->recv_buf_tail & TCP_RXBUF_MASK;
    uint32_t first = TCP_RXBUF_SIZE - pos;
    if (first > len) first = len;
    memcpy(&c->recv_buffer[pos], src, first);
    if (len > first) memcpy(&c->recv_buffer[0], src + first, len - first);
    c->recv_buf_tail += len;
}

static inline void tcp_rx_read(tcp_connection_t *c, uint8_t *dst, uint32_t len) {
    if (!c->recv_buffer || len == 0) return;
    uint32_t pos = c->recv_buf_head & TCP_RXBUF_MASK;
    uint32_t first = TCP_RXBUF_SIZE - pos;
    if (first > len) first = len;
    memcpy(dst, &c->recv_buffer[pos], first);
    if (len > first) memcpy(dst + first, &c->recv_buffer[0], len - first);
    c->recv_buf_head += len;
}

/* F2: Dinamik OOO kuyruguna sira disi segment ekle */
static void tcp_ooo_insert(tcp_connection_t *c, uint32_t seq, const uint8_t *data, uint16_t len) {
    if (!c || !data || len == 0) return;
    int32_t diff = (int32_t)(seq - c->recv_ack);
    if (diff <= 0 || (uint32_t)diff >= TCP_RXBUF_SIZE) return;

    tcp_ooo_queue_t *q = (tcp_ooo_queue_t *)c->ooo;
    if (!q) {
        q = (tcp_ooo_queue_t *)kmalloc(sizeof(tcp_ooo_queue_t));
        if (!q) return;
        memset(q, 0, sizeof(*q));
        c->ooo = q;
    }

    int free_idx = -1;
    int far_idx = -1;
    int32_t far_diff = diff;

    for (int i = 0; i < TCP_OOO_SLOTS; i++) {
        tcp_ooo_slot_t *s = &q->slots[i];
        if (!s->used) {
            if (free_idx < 0) free_idx = i;
            continue;
        }
        int32_t sd = (int32_t)(seq - s->seq);
        if (sd >= 0 && (uint32_t)sd + len <= s->len) {
            return;
        }
        int32_t s_diff = (int32_t)(s->seq - c->recv_ack);
        if (s_diff > far_diff) {
            far_diff = s_diff;
            far_idx = i;
        }
    }

    int idx = free_idx;
    if (idx < 0) {
        if (far_idx < 0) return;
        if (q->slots[far_idx].data) kfree(q->slots[far_idx].data);
        q->slots[far_idx].data = 0;
        q->slots[far_idx].used = false;
        idx = far_idx;
    }

    uint8_t *copy = (uint8_t *)kmalloc(len);
    if (!copy) return;
    memcpy(copy, data, len);
    q->slots[idx].used = true;
    q->slots[idx].seq  = seq;
    q->slots[idx].len  = len;
    q->slots[idx].data = copy;
}

/* F2: recv_ack ilerledikce bitisik/ortusen OOO segmentlerini RX halkasina bosalt */
static uint32_t tcp_ooo_drain(tcp_connection_t *c) {
    if (!c || !c->ooo || !c->recv_buffer) return 0;
    tcp_ooo_queue_t *q = (tcp_ooo_queue_t *)c->ooo;
    uint32_t drained = 0;

    for (;;) {
        int best = -1;
        for (int i = 0; i < TCP_OOO_SLOTS; i++) {
            if (!q->slots[i].used) continue;
            int32_t diff = (int32_t)(q->slots[i].seq - c->recv_ack);
            if (diff <= 0) {
                if (best < 0 || (int32_t)(q->slots[i].seq - q->slots[best].seq) < 0)
                    best = i;
            }
        }
        if (best < 0) break;

        tcp_ooo_slot_t *s = &q->slots[best];
        int32_t diff = (int32_t)(s->seq - c->recv_ack);
        int32_t end_diff = diff + (int32_t)s->len;
        if (end_diff <= 0) {
            if (s->data) kfree(s->data);
            s->data = 0;
            s->used = false;
            continue;
        }

        uint32_t ov = (diff < 0) ? (uint32_t)(-diff) : 0u;
        uint32_t nl = (uint32_t)s->len - ov;
        uint32_t used = c->recv_buf_tail - c->recv_buf_head;
        uint32_t sp = (used < TCP_RXBUF_SIZE) ? (TCP_RXBUF_SIZE - used) : 0u;
        uint32_t take = (nl < sp) ? nl : sp;
        if (take == 0) break;

        tcp_rx_write(c, s->data + ov, take);
        c->recv_ack += take;
        drained += take;

        if (take == nl) {
            if (s->data) kfree(s->data);
            s->data = 0;
            s->used = false;
        } else {
            uint16_t rem = (uint16_t)(nl - take);
            memmove(s->data, s->data + ov + take, rem);
            s->seq = c->recv_ack;
            s->len = rem;
            break;
        }
    }
    return drained;
}

/* net_lock altinda TCP segmentini kur; kilidi biraktiktan sonra ipv4_send ile gonder */
static bool tcp_build_segment_locked(int conn_id, uint32_t seq, uint8_t flags,
                                     const uint8_t *data, uint16_t data_len,
                                     tcp_tx_pkt_t *out) {
    if (!out) return false;
    out->valid = false;
    if (!tcp_id_ok(conn_id)) return false;
    tcp_connection_t *conn = &tcp_connections[conn_id];
    if (conn->state == TCP_STATE_CLOSED) return false;

    uint16_t hdr_len = 20;
    if (flags & TCP_FLAG_SYN) {
        hdr_len = conn->wscale_shift ? 28 : 24;
    }
    if ((uint32_t)hdr_len + data_len > sizeof(out->buf)) return false;
    uint16_t tcp_len = hdr_len + data_len;

    tcp_header_t *hdr = (tcp_header_t *)out->buf;
    hdr->src_port    = htons16(conn->local_port);
    hdr->dst_port    = htons16(conn->remote_port);
    hdr->seq_num     = htonl32(seq);
    hdr->ack_num     = htonl32(conn->recv_ack);
    hdr->data_offset = (uint8_t)(hdr_len << 2);
    hdr->flags       = flags;
    uint32_t used  = conn->recv_buf_tail - conn->recv_buf_head;
    uint32_t avail = (used < TCP_RXBUF_SIZE) ? (TCP_RXBUF_SIZE - used) : 0;
    uint32_t win   = (flags & TCP_FLAG_SYN) ? avail : (avail >> conn->wscale_shift);
    if (win > 65535u) win = 65535u;
    hdr->window = htons16((uint16_t)win);
    if (flags & TCP_FLAG_SYN) {
        out->buf[20] = 2; out->buf[21] = 4;
        out->buf[22] = (uint8_t)(TCP_MSS >> 8);
        out->buf[23] = (uint8_t)(TCP_MSS & 0xFF);
        if (conn->wscale_shift) {
            out->buf[24] = 3; out->buf[25] = 3;
            out->buf[26] = conn->wscale_shift; out->buf[27] = 1;
        }
    }
    hdr->urgent_ptr = 0;
    hdr->checksum   = 0;

    if (data_len > 0 && data) memcpy(out->buf + hdr_len, data, data_len);

    hdr->checksum = htons16(tcp_calc_checksum(conn->local_ip, conn->remote_ip,
                                              out->buf, tcp_len));

    if (flags & TCP_FLAG_ACK) {
        conn->ack_pending = 0;
        conn->ack_pkts = 0;
        conn->ack_ts = 0;
        conn->last_adv_win = (flags & TCP_FLAG_SYN) ? win : (win << conn->wscale_shift);
    }

    for (int i = 0; i < 4; i++) out->dst_ip[i] = conn->remote_ip[i];
    out->len   = tcp_len;
    out->valid = true;
    return true;
}

static inline bool tcp_emit_pkt(const tcp_tx_pkt_t *p) {
    if (!p || !p->valid) return false;
    return ipv4_send(p->dst_ip, IPV4_PROTO_TCP, p->buf, p->len);
}

static int tcp_connect_start(const uint8_t dst_ip[4], uint16_t dst_port) {
    serial_printf("[tcp] connect -> %d.%d.%d.%d:%d\n",
                  dst_ip[0], dst_ip[1], dst_ip[2], dst_ip[3], (int)dst_port);
    if (!firewall_outbound(IPV4_PROTO_TCP, dst_ip, dst_port)) {
        serial_printf("[tcp] guvenlik duvari reddetti\n");
        return -1;
    }

    tcp_tx_pkt_t syn_pkt;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    int id = tcp_alloc_conn_locked(TCP_STATE_SYN_SENT);
    if (id < 0) {
        spin_unlock(&net_lock);
        sched_irq_restore(fl);
        return -1;
    }

    tcp_connection_t *conn = &tcp_connections[id];
    for (int i = 0; i < 4; i++) {
        conn->local_ip[i]  = ipv4_config.src_ip[i];
        conn->remote_ip[i] = dst_ip[i];
    }
    conn->local_port  = tcp_ephemeral_port++;
    if (tcp_ephemeral_port < 1024u) tcp_ephemeral_port = 1024u;
    conn->remote_port = dst_port;
    conn->send_seq = tcp_gen_isn(conn->local_ip, conn->local_port,
                                 conn->remote_ip, conn->remote_port);
    conn->recv_ack = 0;
    conn->send_unack = conn->send_seq;
    conn->recover_seq = conn->send_seq;
    conn->state = TCP_STATE_SYN_SENT;
    conn->retransmit_count = 0;
    conn->retransmit_timer = tcp_now();
    conn->last_activity = tcp_ticks;
    conn->idle_ms = tcp_now();
    conn->is_client = true;

    conn->rtt_measuring = 1;
    conn->rtt_seq = conn->send_seq + 1u;
    conn->rtt_ts  = conn->retransmit_timer;

    bool built = tcp_build_segment_locked(id, conn->send_seq, TCP_FLAG_SYN, 0, 0, &syn_pkt);
    if (built) conn->send_seq++;
    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    if (!built || !tcp_emit_pkt(&syn_pkt)) {
        serial_printf("[tcp] SYN gonderilemedi\n");
        fl = sched_irq_save();
        spin_lock(&net_lock);
        tcp_release_conn(conn);
        spin_unlock(&net_lock);
        sched_irq_restore(fl);
        return -1;
    }
    net_task_wake();
    return id;
}

int tcp_connect_async(const uint8_t dst_ip[4], uint16_t dst_port) {
    return tcp_connect_start(dst_ip, dst_port);
}

int tcp_connect(const uint8_t dst_ip[4], uint16_t dst_port) {
    int id = tcp_connect_start(dst_ip, dst_port);
    if (id < 0) return -1;

    uint64_t deadline = clock_ms() + 4000;
    int yield_cnt = 0;
    for (;;) {
        tcp_poll();
        int st = tcp_state(id);
        if (st == TCP_STATE_ESTABLISHED) return id;
        if (st == TCP_STATE_CLOSED || st < 0) return -1;
        if ((int64_t)(clock_ms() - deadline) >= 0) break;
        if (net_has_packet()) continue;
        if (yield_cnt < 2) { yield_cnt++; sched_yield(); }
        else { yield_cnt = 0; sched_sleep_ms(1); }
    }

    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    int st = tcp_connections[id].state;
    tcp_release_conn(&tcp_connections[id]);
    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    serial_printf("[tcp] connect %d.%d.%d.%d:%d basarisiz (son durum=%d)\n",
                  dst_ip[0], dst_ip[1], dst_ip[2], dst_ip[3], dst_port, st);
    return -1;
}

int tcp_listen(uint16_t port) {
    if (port == 0) return -1;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    int id = tcp_alloc_conn_locked(TCP_STATE_LISTEN);
    if (id >= 0) {
        tcp_connection_t *conn = &tcp_connections[id];
        for (int i = 0; i < 4; i++) {
            conn->local_ip[i] = ipv4_config.src_ip[i];
            conn->remote_ip[i] = 0;
        }
        conn->local_port = port;
        conn->remote_port = 0;
        conn->send_seq = 0;
        conn->recv_ack = 0;
        conn->send_unack = 0;
        conn->state = TCP_STATE_LISTEN;
        conn->is_client = false;
        tcp_clear_children(conn);
        conn->send_buf_head = 0;
        conn->send_buf_len = 0;
        conn->recv_buf_head = 0;
        conn->recv_buf_tail = 0;
        conn->retransmit_count = 0;
        conn->retransmit_timer = 0;
        conn->last_activity = tcp_ticks;
    }
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    if (id >= 0) net_task_wake();
    return id;
}

/* Dinleyici kuyrugundan kapanmis yuvalari temizle ve gerekirse kurulu olani cikar */
static void tcp_prune_backlog_locked(tcp_connection_t *l) {
    int w = 0;
    for (int r = 0; r < TCP_LISTEN_BACKLOG; r++) {
        int8_t cid = l->child_ids[r];
        if (cid < 0 || !tcp_id_ok(cid)) continue;
        uint8_t st = tcp_connections[cid].state;
        if (st == TCP_STATE_CLOSED || st == TCP_STATE_TIME_WAIT) continue;
        l->child_ids[w++] = cid;
    }
    while (w < TCP_LISTEN_BACKLOG) l->child_ids[w++] = -1;
}

bool tcp_has_pending_accept(int listen_id) {
    if (!tcp_id_ok(listen_id)) return false;
    bool ready = false;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *l = &tcp_connections[listen_id];
    if (l->state == TCP_STATE_LISTEN) {
        tcp_prune_backlog_locked(l);
        for (int i = 0; i < TCP_LISTEN_BACKLOG; i++) {
            int8_t cid = l->child_ids[i];
            if (cid >= 0 && tcp_connections[cid].state == TCP_STATE_ESTABLISHED) {
                ready = true;
                break;
            }
        }
    }
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    return ready;
}

int tcp_accept(int listen_id) {
    if (!tcp_id_ok(listen_id)) return -1;
    int res = -1;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *l = &tcp_connections[listen_id];
    if (l->state == TCP_STATE_LISTEN) {
        tcp_prune_backlog_locked(l);
        for (int i = 0; i < TCP_LISTEN_BACKLOG; i++) {
            int8_t cid = l->child_ids[i];
            if (cid >= 0 && tcp_connections[cid].state == TCP_STATE_ESTABLISHED) {
                for (int j = i; j + 1 < TCP_LISTEN_BACKLOG; j++)
                    l->child_ids[j] = l->child_ids[j + 1];
                l->child_ids[TCP_LISTEN_BACKLOG - 1] = -1;
                res = cid;
                break;
            }
        }
    }
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    return res;
}

#define TCP_TX_BURST 8u

/* Ayri noinline cerceve: pkts[8] (~12 KB) tcp_poll() yiginiyla ust uste binmez. */
static __attribute__((noinline)) int tcp_send_burst(int conn_id, const uint8_t *data,
                                                    uint32_t length, uint32_t *offset_io,
                                                    bool *need_wait_out) {
    tcp_tx_pkt_t pkts[TCP_TX_BURST];
    uint32_t pkt_lens[TCP_TX_BURST];
    uint32_t built_n = 0;
    bool abort_tx = false;
    *need_wait_out = false;
    uint32_t offset = *offset_io;

    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *conn = &tcp_connections[conn_id];
    if (conn->state != TCP_STATE_ESTABLISHED || !conn->send_buffer) {
        abort_tx = true;
    } else {
        uint32_t inflight = conn->send_seq - conn->send_unack;
        uint32_t eff_win  = conn->peer_window < conn->cwnd
                          ? conn->peer_window : conn->cwnd;
        uint32_t allow    = eff_win > inflight ? eff_win - inflight : 0;
        uint32_t space    = TCP_TXBUF_SIZE - conn->send_buf_len;
        uint32_t room     = allow < space ? allow : space;
        if (room == 0) {
            *need_wait_out = true;
        } else {
            uint32_t batch_off = 0;
            while (built_n < TCP_TX_BURST && room > 0 && (offset + batch_off) < length) {
                uint32_t rest = length - (offset + batch_off);
                uint32_t chunk = rest < room ? rest : room;
                if (chunk > TCP_MSS) chunk = TCP_MSS;

                uint32_t prev_len = conn->send_buf_len;
                uint32_t seg_seq  = conn->send_seq;
                bool first_out = (conn->send_seq == conn->send_unack);
                uint8_t seg_flags = TCP_FLAG_ACK;
                if (conn->nodelay || (offset + batch_off + chunk) >= length) {
                    seg_flags |= TCP_FLAG_PSH;
                }
                tcp_tx_write(conn, data + offset + batch_off, chunk);
                if (!tcp_build_segment_locked(conn_id, seg_seq, seg_flags,
                                              data + offset + batch_off, (uint16_t)chunk,
                                              &pkts[built_n])) {
                    conn->send_buf_len = prev_len;
                    if (built_n == 0) abort_tx = true;
                    break;
                }
                conn->send_seq += chunk;
                if (first_out) conn->retransmit_timer = tcp_now();
                if (!conn->rtt_measuring) {
                    conn->rtt_measuring = 1;
                    conn->rtt_seq = conn->send_seq;
                    conn->rtt_ts  = tcp_now();
                }
                pkt_lens[built_n] = chunk;
                built_n++;
                batch_off += chunk;
                room -= chunk;
            }
        }
    }
    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    if (abort_tx) return -1;
    if (*need_wait_out) return 0;

    for (uint32_t k = 0; k < built_n; k++) {
        if (!tcp_emit_pkt(&pkts[k])) {
            uint32_t unemitted = 0;
            for (uint32_t r = k; r < built_n; r++) unemitted += pkt_lens[r];
            fl = sched_irq_save();
            spin_lock(&net_lock);
            tcp_connection_t *c = &tcp_connections[conn_id];
            if (c->send_buf_len >= unemitted) c->send_buf_len -= unemitted;
            c->send_seq -= unemitted;
            spin_unlock(&net_lock);
            sched_irq_restore(fl);
            return -1;
        }
        offset += pkt_lens[k];
    }
    *offset_io = offset;
    return 1;
}

bool tcp_send(int conn_id, const uint8_t *data, uint32_t length) {
    if (!tcp_id_ok(conn_id)) return false;
    if (length == 0) return true;
    if (!data) return false;

    uint32_t offset = 0;
    uint64_t stall = clock_ms() + 10000;
    int yield_cnt = 0;
    while (offset < length) {
        bool need_wait = false;
        int rc = tcp_send_burst(conn_id, data, length, &offset, &need_wait);
        if (rc < 0) return false;
        if (need_wait) {
            if ((int32_t)(tcp_now() - (uint32_t)stall) >= 0) {
                serial_printf("[tcp] gonderim takildi: pencere/kabul yok\n");
                return false;
            }
            tcp_poll();
            bool should_sleep = false;
            uint64_t fl = sched_irq_save();
            spin_lock(&net_lock);
            tcp_connection_t *c = &tcp_connections[conn_id];
            uint32_t ew = c->peer_window < c->cwnd ? c->peer_window : c->cwnd;
            if (c->state == TCP_STATE_ESTABLISHED &&
                (ew <= (c->send_seq - c->send_unack) || c->send_buf_len >= TCP_TXBUF_SIZE))
                should_sleep = true;
            spin_unlock(&net_lock);
            sched_irq_restore(fl);
            if (should_sleep && !net_has_packet()) {
                if (yield_cnt < 2) { yield_cnt++; sched_yield(); }
                else { yield_cnt = 0; sched_sleep_ms(1); }
            }
            continue;
        }
        yield_cnt = 0;
        stall = clock_ms() + 10000;
    }

    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connections[conn_id].last_activity = tcp_ticks;
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    net_task_wake();
    return true;
}

/* Onaylanan baytlari dairesel TX halkasindan dusur (O(1)). */
static void tcp_ack_send(tcp_connection_t *conn, uint32_t ack) {
    int32_t acked = (int32_t)(ack - conn->send_unack);
    if (acked <= 0) return;
    tcp_rtt_sample(conn, ack);
    if ((uint32_t)acked <= conn->send_buf_len) {
        conn->send_buf_head = (conn->send_buf_head + (uint32_t)acked) & TCP_TXBUF_MASK;
        conn->send_buf_len -= (uint32_t)acked;
    } else {
        conn->send_buf_head = 0;
        conn->send_buf_len = 0;
    }
    conn->send_unack = ack;
    conn->retransmit_count = 0;
    if (conn->send_buf_len || conn->state == TCP_STATE_FIN_WAIT1)
        conn->retransmit_timer = tcp_now();
    if ((int32_t)(ack - conn->send_seq) > 0) conn->send_seq = ack;
}

/* F2: RFC 6582 NewReno tikaniklik denetimi (yavas baslangic, kacinma,
 * 3 yinelenen ACK ile hizli yeniden gonderim & hizli toparlanma). */
static void tcp_newreno_on_rto(tcp_connection_t *c) {
    uint32_t half = c->cwnd / 2u;
    c->ssthresh = (half > 2u * TCP_MSS) ? half : (2u * TCP_MSS);
    c->cwnd = TCP_MSS;
    c->dup_acks = 0;
    c->in_recovery = 0;
    c->fast_retx_pending = 0;
    c->recover_seq = c->send_seq;
    c->rtt_measuring = 0; /* Karn algoritmasi: belirsiz yeniden gonderim */
}

static void tcp_newreno_on_ack(tcp_connection_t *conn, int conn_id,
                               uint32_t ack, uint32_t old_peer_win,
                               uint32_t new_peer_win, uint16_t data_len,
                               uint8_t flags, int *want_retx_out,
                               tcp_tx_pkt_t *retx_pkt_out) {
    int32_t acked = (int32_t)(ack - conn->send_unack);
    if (acked > 0) {
        tcp_ack_send(conn, ack);
        if (conn->in_recovery) {
            if ((int32_t)(ack - conn->recover_seq) >= 0) {
                conn->cwnd = conn->ssthresh;
                conn->in_recovery = 0;
                conn->fast_retx_pending = 0;
                conn->dup_acks = 0;
            } else {
                uint32_t acku = (uint32_t)acked;
                if (conn->cwnd > acku + TCP_MSS) conn->cwnd -= acku;
                else conn->cwnd = TCP_MSS;
                if (acku >= TCP_MSS) conn->cwnd += TCP_MSS;
                conn->dup_acks = 0;
                if (conn->send_buf_len > 0) {
                    if (want_retx_out) *want_retx_out = 1;
                    bool built = false;
                    if (conn_id >= 0 && retx_pkt_out && conn->send_buffer) {
                        uint16_t n = conn->send_buf_len < TCP_MSS
                                   ? (uint16_t)conn->send_buf_len : TCP_MSS;
                        uint8_t tmp[TCP_MSS];
                        tcp_tx_peek(conn, tmp, n);
                        built = tcp_build_segment_locked(conn_id, conn->send_unack,
                                                         TCP_FLAG_PSH | TCP_FLAG_ACK,
                                                         tmp, n, retx_pkt_out);
                    }
                    conn->fast_retx_pending = built ? 0 : 1;
                    conn->retransmit_timer = tcp_now();
                }
            }
        } else {
            conn->dup_acks = 0;
            conn->fast_retx_pending = 0;
            if (conn->cwnd < conn->ssthresh) {
                uint32_t inc = (uint32_t)acked;
                if (inc > 8u * TCP_MSS) inc = 8u * TCP_MSS;
                conn->cwnd += inc;
            } else {
                uint32_t d = conn->cwnd ? conn->cwnd : TCP_MSS;
                uint32_t inc = (TCP_MSS * TCP_MSS) / d;
                if (inc == 0) inc = 1;
                conn->cwnd += inc;
            }
            if (conn->cwnd > TCP_TXBUF_SIZE) conn->cwnd = TCP_TXBUF_SIZE;
        }
    } else if (acked == 0 && data_len == 0 &&
               !(flags & (TCP_FLAG_SYN | TCP_FLAG_FIN)) &&
               conn->send_buf_len > 0 && new_peer_win == old_peer_win) {
        if (!conn->in_recovery) {
            conn->dup_acks++;
            if (conn->dup_acks >= 3) {
                uint32_t half = conn->cwnd / 2u;
                conn->ssthresh = (half > 2u * TCP_MSS) ? half : (2u * TCP_MSS);
                conn->cwnd = conn->ssthresh + 3u * TCP_MSS;
                conn->in_recovery = 1;
                conn->recover_seq = conn->send_seq;
                conn->rtt_measuring = 0;
                if (want_retx_out) *want_retx_out = 1;
                bool built = false;
                if (conn_id >= 0 && retx_pkt_out && conn->send_buffer) {
                    uint16_t n = conn->send_buf_len < TCP_MSS
                               ? (uint16_t)conn->send_buf_len : TCP_MSS;
                    uint8_t tmp[TCP_MSS];
                    tcp_tx_peek(conn, tmp, n);
                    built = tcp_build_segment_locked(conn_id, conn->send_unack,
                                                     TCP_FLAG_PSH | TCP_FLAG_ACK,
                                                     tmp, n, retx_pkt_out);
                }
                conn->fast_retx_pending = built ? 0 : 1;
                conn->retransmit_timer = tcp_now();
            }
        } else {
            conn->cwnd += TCP_MSS;
            if (conn->cwnd > TCP_TXBUF_SIZE) conn->cwnd = TCP_TXBUF_SIZE;
        }
    }
}

int tcp_receive(int conn_id, uint8_t *buf, uint32_t buf_size) {
    if (!tcp_id_ok(conn_id)) return -1;

    uint32_t rx_used = 0;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *conn = &tcp_connections[conn_id];
    if (conn->state == TCP_STATE_CLOSED ||
        conn->state == TCP_STATE_TIME_WAIT ||
        !conn->recv_buffer) {
        spin_unlock(&net_lock);
        sched_irq_restore(fl);
        return -1;
    }
    rx_used = conn->recv_buf_tail - conn->recv_buf_head;
    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    if (rx_used == 0) {
        tcp_poll();
    } else if (rx_used < (TCP_RXBUF_SIZE - 4096u) && net_has_packet()) {
        ipv4_poll();
    }

    tcp_tx_pkt_t win_ack;
    win_ack.valid = false;
    uint32_t available = 0;

    fl = sched_irq_save();
    spin_lock(&net_lock);
    conn = &tcp_connections[conn_id];
    if (conn->state == TCP_STATE_CLOSED ||
        conn->state == TCP_STATE_TIME_WAIT ||
        !conn->recv_buffer) {
        spin_unlock(&net_lock);
        sched_irq_restore(fl);
        return -1;
    }
    available = conn->recv_buf_tail - conn->recv_buf_head;
    if (available == 0) {
        spin_unlock(&net_lock);
        sched_irq_restore(fl);
        return 0;
    }
    if (available > buf_size) available = buf_size;

    tcp_rx_read(conn, buf, available);
    if (conn->ooo) tcp_ooo_drain(conn);

    if (conn->state == TCP_STATE_ESTABLISHED || conn->state == TCP_STATE_CLOSE_WAIT) {
        uint32_t used    = conn->recv_buf_tail - conn->recv_buf_head;
        uint32_t avail   = (used < TCP_RXBUF_SIZE) ? (TCP_RXBUF_SIZE - used) : 0;
        uint32_t max_win = conn->wscale_shift ? TCP_RXBUF_SIZE : 65535u;
        uint32_t adv_avail = (avail > max_win) ? max_win : avail;
        if (adv_avail >= conn->last_adv_win + 32768u ||
            (conn->last_adv_win < 65536u && adv_avail >= 32768u && adv_avail > conn->last_adv_win) ||
            (conn->last_adv_win < 4u * TCP_MSS && adv_avail >= 2u * TCP_MSS && adv_avail > conn->last_adv_win) ||
            (conn->last_adv_win == 0u && adv_avail > 0u)) {
            tcp_build_segment_locked(conn_id, conn->send_seq, TCP_FLAG_ACK, 0, 0, &win_ack);
        }
    }
    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    if (win_ack.valid) tcp_emit_pkt(&win_ack);
    return (int)available;
}

bool tcp_close(int conn_id) {
    if (!tcp_id_ok(conn_id)) return false;

    tcp_tx_pkt_t fin_pkt;
    fin_pkt.valid = false;

    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *conn = &tcp_connections[conn_id];

    if (conn->state == TCP_STATE_LISTEN) {
        for (int i = 0; i < TCP_LISTEN_BACKLOG; i++) {
            int8_t cid = conn->child_ids[i];
            if (cid >= 0 && tcp_id_ok(cid))
                tcp_release_conn(&tcp_connections[cid]);
            conn->child_ids[i] = -1;
        }
        tcp_release_conn(conn);
        spin_unlock(&net_lock);
        sched_irq_restore(fl);
        return true;
    }

    if (conn->state != TCP_STATE_ESTABLISHED &&
        conn->state != TCP_STATE_CLOSE_WAIT) {
        spin_unlock(&net_lock);
        sched_irq_restore(fl);
        return false;
    }

    conn->state = (conn->state == TCP_STATE_CLOSE_WAIT)
                ? TCP_STATE_LAST_ACK : TCP_STATE_FIN_WAIT1;
    tcp_build_segment_locked(conn_id, conn->send_seq, TCP_FLAG_FIN | TCP_FLAG_ACK, 0, 0, &fin_pkt);
    conn->send_seq++;
    conn->retransmit_timer = tcp_now();
    conn->retransmit_count = 0;
    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    if (fin_pkt.valid) tcp_emit_pkt(&fin_pkt);

    uint64_t deadline = clock_ms() + 1000;
    int yield_cnt = 0;
    for (;;) {
        tcp_poll();
        int st = tcp_state(conn_id);
        if (st == TCP_STATE_CLOSED || st == TCP_STATE_TIME_WAIT || st < 0)
            return true;
        if ((int64_t)(clock_ms() - deadline) >= 0) break;
        if (net_has_packet()) continue;
        if (yield_cnt < 2) { yield_cnt++; sched_yield(); }
        else { yield_cnt = 0; sched_sleep_ms(1); }
    }

    fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_release_conn(&tcp_connections[conn_id]);
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    return true;
}

void tcp_abort(int conn_id) {
    if (!tcp_id_ok(conn_id)) return;
    tcp_tx_pkt_t rst_pkt;
    rst_pkt.valid = false;

    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *c = &tcp_connections[conn_id];
    if (c->state == TCP_STATE_ESTABLISHED || c->state == TCP_STATE_CLOSE_WAIT)
        tcp_build_segment_locked(conn_id, c->send_seq, TCP_FLAG_RST, 0, 0, &rst_pkt);
    if (c->state == TCP_STATE_LISTEN) {
        for (int i = 0; i < TCP_LISTEN_BACKLOG; i++) {
            int8_t cid = c->child_ids[i];
            if (cid >= 0 && tcp_id_ok(cid))
                tcp_release_conn(&tcp_connections[cid]);
            c->child_ids[i] = -1;
        }
    }
    tcp_release_conn(c);
    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    if (rst_pkt.valid) tcp_emit_pkt(&rst_pkt);
}

int tcp_state(int conn_id) {
    if (!tcp_id_ok(conn_id)) return -1;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    int st = tcp_connections[conn_id].state;
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    return st;
}

uint32_t tcp_rx_avail(int conn_id) {
    if (!tcp_id_ok(conn_id)) return 0;
    uint32_t avail = 0;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *c = &tcp_connections[conn_id];
    if (c->state != TCP_STATE_CLOSED && c->recv_buffer)
        avail = c->recv_buf_tail - c->recv_buf_head;
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    return avail;
}

void tcp_set_nodelay(int conn_id, bool enable) {
    if (!tcp_id_ok(conn_id)) return;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connections[conn_id].nodelay = enable ? 1 : 0;
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
}

void tcp_set_keepalive(int conn_id, bool enable) {
    if (!tcp_id_ok(conn_id)) return;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    tcp_connection_t *c = &tcp_connections[conn_id];
    c->keepalive = enable ? 1 : 0;
    c->keepalive_probes = 0;
    c->keepalive_ts = tcp_now();
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
}

/* F3: SYN/SYN-ACK seceneklerinden window scale olcegini oku (-1 = yok). */
static int tcp_parse_wscale(const uint8_t *packet, uint16_t hdr_len) {
    uint16_t o = 20;
    while (o < hdr_len) {
        uint8_t kind = packet[o];
        if (kind == 0) break;
        if (kind == 1) { o++; continue; }
        if (o + 2 > hdr_len) break;
        uint8_t len = packet[o + 1];
        if (len < 2 || o + len > hdr_len) break;
        if (kind == 3 && len == 3) {
            uint8_t sh = packet[o + 2];
            return (int)(sh > 14 ? 14 : sh);
        }
        o = (uint16_t)(o + len);
    }
    return -1;
}

void tcp_flush_acks(void) {
    tcp_tx_pkt_t pkts[8];
    for (;;) {
        int n = 0;
        uint64_t fl = sched_irq_save();
        spin_lock(&net_lock);
        for (int i = 0; i < TCP_MAX_CONNECTIONS && n < 8; i++) {
            tcp_connection_t *c = &tcp_connections[i];
            if ((c->state == TCP_STATE_ESTABLISHED || c->state == TCP_STATE_CLOSE_WAIT) &&
                c->ack_pending) {
                if (tcp_build_segment_locked(i, c->send_seq, TCP_FLAG_ACK, 0, 0, &pkts[n]))
                    n++;
            }
        }
        spin_unlock(&net_lock);
        sched_irq_restore(fl);

        if (n == 0) break;
        for (int k = 0; k < n; k++) tcp_emit_pkt(&pkts[k]);
        if (n < 8) break;
    }
}

bool tcp_receive_packet(const uint8_t *src_ip, const uint8_t *packet, uint16_t length) {
    if (length < 20) return false;

    const tcp_header_t *hdr = (const tcp_header_t *)packet;
    uint16_t src_port = htons16(hdr->src_port);
    uint16_t dst_port = htons16(hdr->dst_port);

    tcp_tx_pkt_t out_pkt, retx_pkt;
    out_pkt.valid  = false;
    retx_pkt.valid = false;
    bool handled = false;

    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);

    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        tcp_connection_t *conn = &tcp_connections[i];
        if (conn->state == TCP_STATE_CLOSED) continue;

        if (conn->remote_port == src_port && conn->local_port == dst_port &&
            conn->remote_ip[0] == src_ip[0] && conn->remote_ip[1] == src_ip[1] &&
            conn->remote_ip[2] == src_ip[2] && conn->remote_ip[3] == src_ip[3]) {

            uint32_t seq = htonl32(hdr->seq_num);
            uint32_t ack = htonl32(hdr->ack_num);
            uint8_t flags = hdr->flags;
            uint8_t data_offset = hdr->data_offset >> 4;
            uint16_t hdr_len = data_offset * 4;
            if (hdr_len < 20 || hdr_len > length) {
                spin_unlock(&net_lock);
                sched_irq_restore(fl);
                return false;
            }
            uint16_t data_len = length - hdr_len;
            const uint8_t *data = packet + hdr_len;

            conn->last_activity = tcp_ticks;
            conn->idle_ms = tcp_now();
            conn->keepalive_probes = 0;

            if (flags & TCP_FLAG_RST) {
                bool rst_valid = false;
                if (conn->state == TCP_STATE_SYN_SENT) {
                    rst_valid = ((flags & TCP_FLAG_ACK) != 0 && ack == conn->send_seq);
                } else if (conn->state >= TCP_STATE_ESTABLISHED) {
                    rst_valid = ((int32_t)(seq - conn->recv_ack) >= 0 &&
                                 (uint32_t)(seq - conn->recv_ack) < TCP_RXBUF_SIZE);
                } else if (conn->state == TCP_STATE_SYN_RECEIVED) {
                    rst_valid = (seq == conn->recv_ack);
                }
                if (rst_valid) {
                    tcp_release_conn(conn);
                }
                spin_unlock(&net_lock);
                sched_irq_restore(fl);
                return true;
            }

            if (conn->state == TCP_STATE_SYN_SENT) {
                if ((flags & TCP_FLAG_SYN) && (flags & TCP_FLAG_ACK) &&
                    ack == conn->send_seq) {
                    tcp_rtt_sample(conn, ack);
                    conn->recv_ack = seq + 1;
                    conn->recv_seq = seq;
                    int pws = tcp_parse_wscale(packet, hdr_len);
                    if (pws >= 0) {
                        conn->peer_wscale = (uint8_t)pws;
                    } else {
                        conn->wscale_shift = 0;
                        conn->peer_wscale = 0;
                    }
                    conn->peer_window = (uint32_t)htons16(hdr->window);
                    conn->send_seq = ack;
                    conn->send_unack = ack;
                    tcp_newreno_init(conn);
                    conn->state = TCP_STATE_ESTABLISHED;
                    tcp_build_segment_locked(i, conn->send_seq, TCP_FLAG_ACK, 0, 0, &out_pkt);
                }
                handled = true;
                break;
            }

            if (conn->state == TCP_STATE_SYN_RECEIVED) {
                if (flags & TCP_FLAG_SYN) {
                    /* Yinelenen SYN: SYN+ACK yeniden gonder */
                    tcp_build_segment_locked(i, conn->send_unack,
                                             TCP_FLAG_SYN | TCP_FLAG_ACK, 0, 0, &out_pkt);
                } else if ((flags & TCP_FLAG_ACK) && ack == conn->send_seq) {
                    conn->peer_window = ((uint32_t)htons16(hdr->window)) << conn->peer_wscale;
                    tcp_ack_send(conn, ack);
                    tcp_newreno_init(conn);
                    conn->state = TCP_STATE_ESTABLISHED;
                }
                handled = true;
                break;
            }

            if (conn->state == TCP_STATE_FIN_WAIT1) {
                if (flags & TCP_FLAG_ACK) {
                    conn->peer_window = ((uint32_t)htons16(hdr->window)) << conn->peer_wscale;
                    int fin_acked = ((int32_t)(ack - conn->send_seq) >= 0);
                    tcp_ack_send(conn, ack);
                    if (fin_acked) {
                        conn->state = TCP_STATE_FIN_WAIT2;
                        conn->idle_ms = tcp_now();
                    }
                }
                if (flags & TCP_FLAG_FIN) {
                    conn->recv_ack = seq + 1;
                    conn->state = (conn->state == TCP_STATE_FIN_WAIT2)
                                ? TCP_STATE_TIME_WAIT : TCP_STATE_CLOSING;
                    conn->idle_ms = tcp_now();
                    tcp_build_segment_locked(i, conn->send_seq, TCP_FLAG_ACK, 0, 0, &out_pkt);
                }
                handled = true;
                break;
            }

            if (conn->state == TCP_STATE_CLOSING) {
                if (flags & TCP_FLAG_ACK) {
                    tcp_ack_send(conn, ack);
                    if ((int32_t)(ack - conn->send_seq) >= 0) {
                        conn->state = TCP_STATE_TIME_WAIT;
                        conn->idle_ms = tcp_now();
                    }
                }
                handled = true;
                break;
            }

            if (conn->state == TCP_STATE_FIN_WAIT2 && (flags & TCP_FLAG_FIN)) {
                conn->recv_ack = seq + 1;
                conn->state = TCP_STATE_TIME_WAIT;
                conn->idle_ms = tcp_now();
                tcp_build_segment_locked(i, conn->send_seq, TCP_FLAG_ACK, 0, 0, &out_pkt);
                handled = true;
                break;
            }

            if (conn->state == TCP_STATE_LAST_ACK) {
                if (flags & TCP_FLAG_ACK) {
                    tcp_ack_send(conn, ack);
                    if ((int32_t)(ack - conn->send_seq) >= 0)
                        tcp_release_conn(conn);
                }
                handled = true;
                break;
            }

            if (conn->state == TCP_STATE_CLOSE_WAIT) {
                if (flags & TCP_FLAG_ACK) {
                    uint32_t old_win = conn->peer_window;
                    uint32_t new_win = ((uint32_t)htons16(hdr->window)) << conn->peer_wscale;
                    conn->peer_window = new_win;
                    tcp_newreno_on_ack(conn, i, ack, old_win, new_win, data_len,
                                       flags, 0, &retx_pkt);
                }
                if (data_len > 0) {
                    int32_t diff = (int32_t)(seq - conn->recv_ack);
                    if (diff <= 0) {
                        uint32_t ov = (uint32_t)(-diff);
                        if (ov < data_len) {
                            uint32_t nl = data_len - ov;
                            uint32_t used = conn->recv_buf_tail - conn->recv_buf_head;
                            uint32_t sp = (used < TCP_RXBUF_SIZE)
                                        ? (TCP_RXBUF_SIZE - used) : 0;
                            uint32_t take = nl < sp ? nl : sp;
                            if (take > 0) {
                                tcp_rx_write(conn, data + ov, take);
                                conn->recv_ack += take;
                                if (conn->ooo) tcp_ooo_drain(conn);
                            }
                        }
                    }
                    if (!conn->ack_pending) conn->ack_ts = tcp_now();
                    conn->ack_pending = 1;
                    if (conn->nodelay || ++conn->ack_pkts >= 2 || (flags & TCP_FLAG_PSH))
                        tcp_build_segment_locked(i, conn->send_seq, TCP_FLAG_ACK, 0, 0, &out_pkt);
                }
                handled = true;
                break;
            }

            if (conn->state == TCP_STATE_ESTABLISHED) {
                if (flags & TCP_FLAG_ACK) {
                    uint32_t old_win = conn->peer_window;
                    uint32_t new_win = ((uint32_t)htons16(hdr->window)) << conn->peer_wscale;
                    conn->peer_window = new_win;
                    tcp_newreno_on_ack(conn, i, ack, old_win, new_win, data_len,
                                       flags, 0, &retx_pkt);
                }

                bool immediate_ack = false;
                if (data_len > 0) {
                    int32_t diff = (int32_t)(seq - conn->recv_ack);
                    if (diff <= 0) {
                        uint32_t ov = (uint32_t)(-diff);
                        uint32_t take = 0;
                        if (ov < data_len) {
                            uint32_t nl = data_len - ov;
                            uint32_t used = conn->recv_buf_tail - conn->recv_buf_head;
                            uint32_t sp = (used < TCP_RXBUF_SIZE)
                                        ? (TCP_RXBUF_SIZE - used) : 0;
                            take = nl < sp ? nl : sp;
                            if (take > 0) {
                                tcp_rx_write(conn, data + ov, take);
                                conn->recv_ack += take;
                                if (conn->ooo) {
                                    if (tcp_ooo_drain(conn) > 0) immediate_ack = true;
                                }
                            }
                        }
                        if (take > 0) {
                            if (!conn->ack_pending) conn->ack_ts = tcp_now();
                            conn->ack_pending = 1;
                            uint32_t used_now = conn->recv_buf_tail - conn->recv_buf_head;
                            uint32_t avail_now = (used_now < TCP_RXBUF_SIZE)
                                               ? (TCP_RXBUF_SIZE - used_now) : 0u;
                            uint32_t max_win = conn->wscale_shift ? TCP_RXBUF_SIZE : 65535u;
                            if (avail_now > max_win) avail_now = max_win;
                            if (conn->nodelay || ++conn->ack_pkts >= 2 ||
                                (flags & TCP_FLAG_PSH) ||
                                avail_now >= conn->last_adv_win + 32768u)
                                immediate_ack = true;
                        } else {
                            /* Tekrar paket, keepalive yoklamasi, veya tampon dolu */
                            immediate_ack = true;
                        }
                    } else {
                        tcp_ooo_insert(conn, seq, data, data_len);
                        immediate_ack = true;
                    }
                } else if (conn->keepalive && (int32_t)(seq - (conn->recv_ack - 1u)) == 0) {
                    /* Keepalive yoklamasi (seq == recv_ack - 1) -> ACK ile yanitla */
                    immediate_ack = true;
                }

                if (flags & TCP_FLAG_FIN) {
                    conn->fin_received = 1;
                    conn->fin_seq = seq + data_len;
                }

                if (conn->fin_received && conn->recv_ack == conn->fin_seq) {
                    conn->fin_received = 0;
                    conn->recv_ack = conn->fin_seq + 1;
                    conn->state = TCP_STATE_CLOSE_WAIT;
                    tcp_build_segment_locked(i, conn->send_seq, TCP_FLAG_ACK, 0, 0, &out_pkt);
                    handled = true;
                    break;
                }

                if (immediate_ack) {
                    tcp_build_segment_locked(i, conn->send_seq, TCP_FLAG_ACK, 0, 0, &out_pkt);
                }
                handled = true;
                break;
            }

            handled = true;
            break;
        }
    }

    if (!handled && (hdr->flags & TCP_FLAG_SYN) && !(hdr->flags & TCP_FLAG_ACK)) {
        for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
            tcp_connection_t *l = &tcp_connections[i];
            if (l->state != TCP_STATE_LISTEN || l->local_port != dst_port) continue;

            tcp_prune_backlog_locked(l);
            int bl_slot = -1;
            for (int b = 0; b < TCP_LISTEN_BACKLOG; b++) {
                if (l->child_ids[b] < 0) { bl_slot = b; break; }
            }
            if (bl_slot < 0) continue;

            int cid = tcp_alloc_conn_locked(TCP_STATE_SYN_RECEIVED);
            if (cid < 0) continue;

            tcp_connection_t *c = &tcp_connections[cid];
            for (int k = 0; k < 4; k++) {
                c->local_ip[k] = l->local_ip[k];
                c->remote_ip[k] = src_ip[k];
            }
            c->local_port = l->local_port;
            c->remote_port = src_port;
            c->recv_seq = htonl32(hdr->seq_num);
            c->recv_ack = c->recv_seq + 1;
            c->send_seq = tcp_gen_isn(c->local_ip, c->local_port,
                                      c->remote_ip, c->remote_port);
            c->send_unack = c->send_seq;
            c->recover_seq = c->send_seq;
            c->send_buf_head = 0;
            c->send_buf_len = 0;
            c->recv_buf_head = 0;
            c->recv_buf_tail = 0;
            c->retransmit_count = 0;
            c->retransmit_timer = tcp_now();
            c->last_activity = tcp_ticks;
            c->idle_ms = tcp_now();
            c->peer_window = (uint32_t)htons16(hdr->window);
            c->nodelay = l->nodelay;
            c->keepalive = l->keepalive;
            {
                uint16_t syn_hlen = (uint16_t)((hdr->data_offset >> 4) * 4);
                int pws = tcp_parse_wscale(packet, syn_hlen <= length ? syn_hlen : length);
                if (pws >= 0) {
                    c->peer_wscale = (uint8_t)pws;
                } else {
                    c->wscale_shift = 0;
                    c->peer_wscale = 0;
                }
            }
            c->state = TCP_STATE_SYN_RECEIVED;
            c->is_client = false;
            tcp_clear_children(c);

            c->rtt_measuring = 1;
            c->rtt_seq = c->send_seq + 1u;
            c->rtt_ts  = c->retransmit_timer;

            if (!tcp_build_segment_locked(cid, c->send_seq,
                                          TCP_FLAG_SYN | TCP_FLAG_ACK, 0, 0, &out_pkt)) {
                tcp_release_conn(c);
                continue;
            }
            c->send_seq++;
            l->child_ids[bl_slot] = (int8_t)cid;
            handled = true;
            break;
        }
    }

    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    if (retx_pkt.valid) tcp_emit_pkt(&retx_pkt);
    if (out_pkt.valid)  tcp_emit_pkt(&out_pkt);
    return handled;
}

void tcp_poll(void) {
    tcp_ticks++;

    /* RX kuyrugunu bosalt (kilitsiz cagri -> iceride net_lock kilitlenir) */
    ipv4_poll();

    tcp_tx_pkt_t tx_pkts[8];
    int ntx = 0;

    uint32_t now = tcp_now();
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);

    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        tcp_connection_t *c = &tcp_connections[i];
        switch (c->state) {
        case TCP_STATE_SYN_SENT:
            if (tcp_ms_due(c->retransmit_timer, tcp_rto(c))) {
                if (++c->retransmit_count > 5) { tcp_release_conn(c); break; }
                c->retransmit_timer = now;
                c->rtt_measuring = 0;
                if (ntx < 8 &&
                    tcp_build_segment_locked(i, c->send_unack, TCP_FLAG_SYN, 0, 0, &tx_pkts[ntx]))
                    ntx++;
            }
            break;
        case TCP_STATE_SYN_RECEIVED:
            if (tcp_ms_due(c->retransmit_timer, tcp_rto(c))) {
                if (++c->retransmit_count > 5) { tcp_release_conn(c); break; }
                c->retransmit_timer = now;
                c->rtt_measuring = 0;
                if (ntx < 8 &&
                    tcp_build_segment_locked(i, c->send_unack,
                                             TCP_FLAG_SYN | TCP_FLAG_ACK, 0, 0, &tx_pkts[ntx]))
                    ntx++;
            }
            break;
        case TCP_STATE_ESTABLISHED:
            if (c->fast_retx_pending && c->send_buf_len && c->send_buffer && ntx < 8) {
                uint16_t n = c->send_buf_len < TCP_MSS ? (uint16_t)c->send_buf_len : TCP_MSS;
                uint8_t tmp[TCP_MSS];
                tcp_tx_peek(c, tmp, n);
                if (tcp_build_segment_locked(i, c->send_unack,
                                             TCP_FLAG_PSH | TCP_FLAG_ACK,
                                             tmp, n, &tx_pkts[ntx])) {
                    ntx++;
                    c->fast_retx_pending = 0;
                    c->retransmit_timer = now;
                }
            }
            if (c->send_buf_len &&
                tcp_ms_due(c->retransmit_timer, tcp_rto(c))) {
                if (++c->retransmit_count > 8) {
                    serial_printf("[tcp] slot %d onaysiz veri, kapatiliyor\n", i);
                    tcp_release_conn(c);
                    break;
                }
                tcp_newreno_on_rto(c);
                c->retransmit_timer = now;
                if (ntx < 8 && c->send_buffer) {
                    uint16_t n = c->send_buf_len < TCP_MSS ? (uint16_t)c->send_buf_len : TCP_MSS;
                    uint8_t tmp[TCP_MSS];
                    tcp_tx_peek(c, tmp, n);
                    if (tcp_build_segment_locked(i, c->send_unack,
                                                 TCP_FLAG_PSH | TCP_FLAG_ACK,
                                                 tmp, n, &tx_pkts[ntx]))
                        ntx++;
                }
            } else if (c->ack_pending && tcp_ms_due(c->ack_ts, TCP_DELACK_MS)) {
                if (ntx < 8 &&
                    tcp_build_segment_locked(i, c->send_seq, TCP_FLAG_ACK, 0, 0, &tx_pkts[ntx]))
                    ntx++;
            } else if (c->keepalive && c->send_buf_len == 0 &&
                       tcp_ms_due(c->idle_ms, 30000u) &&
                       tcp_ms_due(c->keepalive_ts, 5000u)) {
                if (++c->keepalive_probes > 5) {
                    tcp_release_conn(c);
                    break;
                }
                c->keepalive_ts = now;
                if (ntx < 8 &&
                    tcp_build_segment_locked(i, c->send_unack - 1u,
                                             TCP_FLAG_ACK, 0, 0, &tx_pkts[ntx]))
                    ntx++;
            }
            break;
        case TCP_STATE_CLOSE_WAIT:
            if (c->ack_pending && tcp_ms_due(c->ack_ts, TCP_DELACK_MS)) {
                if (ntx < 8 &&
                    tcp_build_segment_locked(i, c->send_seq, TCP_FLAG_ACK, 0, 0, &tx_pkts[ntx]))
                    ntx++;
            }
            break;
        case TCP_STATE_FIN_WAIT1:
        case TCP_STATE_CLOSING:
        case TCP_STATE_LAST_ACK:
            if (tcp_ms_due(c->retransmit_timer, tcp_rto(c))) {
                if (++c->retransmit_count > 5) { tcp_release_conn(c); break; }
                c->retransmit_timer = now;
                c->rtt_measuring = 0;
                if (ntx < 8 &&
                    tcp_build_segment_locked(i, c->send_seq - 1,
                                             TCP_FLAG_FIN | TCP_FLAG_ACK, 0, 0, &tx_pkts[ntx]))
                    ntx++;
            }
            break;
        case TCP_STATE_FIN_WAIT2:
            if (tcp_ms_due(c->idle_ms, 10000)) tcp_release_conn(c);
            break;
        case TCP_STATE_TIME_WAIT:
            if (tcp_ms_due(c->idle_ms, 5000)) tcp_release_conn(c);
            break;
        default:
            break;
        }
    }

    spin_unlock(&net_lock);
    sched_irq_restore(fl);

    for (int k = 0; k < ntx; k++) {
        tcp_emit_pkt(&tx_pkts[k]);
    }
}

int tcp_activity_state(void) {
    int state = 0;
    uint64_t fl = sched_irq_save();
    spin_lock(&net_lock);
    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        const tcp_connection_t *c = &tcp_connections[i];
        if (c->state == TCP_STATE_CLOSED) continue;
        if (c->state == TCP_STATE_SYN_SENT || c->state == TCP_STATE_SYN_RECEIVED ||
            c->state == TCP_STATE_FIN_WAIT1 || c->state == TCP_STATE_CLOSING ||
            c->state == TCP_STATE_LAST_ACK ||
            c->send_buf_len > 0 || c->ack_pending ||
            (c->recv_buf_tail != c->recv_buf_head)) {
            state = 2;
            break;
        }
        state = 1;
    }
    spin_unlock(&net_lock);
    sched_irq_restore(fl);
    return state;
}

void tcp_10_selftest(void) {
    /* 1. ISN benzersizligi (32 ardisik uretim) */
    uint8_t lip[4] = {10, 0, 2, 15};
    uint8_t rip[4] = {1, 1, 1, 1};
    uint32_t isns[32];
    int isn_ok = 1;
    for (int i = 0; i < 32; i++) {
        isns[i] = tcp_gen_isn(lip, (uint16_t)(40000 + (i & 3)), rip, 443);
        if (isns[i] == 0) isn_ok = 0;
        for (int j = 0; j < i; j++) {
            if (isns[j] == isns[i]) isn_ok = 0;
        }
    }

    /* 2. RFC 6582 NewReno durum makinesi */
    int nr_ok = 1;
    tcp_connection_t tc;
    memset(&tc, 0, sizeof(tc));
    tc.state = TCP_STATE_ESTABLISHED;
    tc.send_unack = 10000u;
    tc.send_seq = 10000u + 4u * TCP_MSS;
    tc.send_buf_len = 4u * TCP_MSS;
    tc.peer_window = 65535u;
    tcp_newreno_init(&tc);
    tcp_rtt_init(&tc);
    if (tc.cwnd != 10u * TCP_MSS || tc.ssthresh != TCP_TXBUF_SIZE) nr_ok = 0;

    int retx = 0;
    tcp_newreno_on_ack(&tc, -1, 10000u + TCP_MSS, 65535u, 65535u, 0, TCP_FLAG_ACK, &retx, 0);
    if (tc.cwnd != 11u * TCP_MSS || retx != 0) nr_ok = 0;

    uint32_t pre_cwnd = tc.cwnd;
    uint32_t exp_ssthresh = pre_cwnd / 2u;
    for (int d = 0; d < 3; d++) {
        retx = 0;
        tcp_newreno_on_ack(&tc, -1, tc.send_unack, 65535u, 65535u, 0, TCP_FLAG_ACK, &retx, 0);
    }
    if (!tc.in_recovery || tc.ssthresh != exp_ssthresh ||
        tc.cwnd != exp_ssthresh + 3u * TCP_MSS || retx != 1) nr_ok = 0;

    retx = 0;
    tcp_newreno_on_ack(&tc, -1, tc.send_unack + TCP_MSS, 65535u, 65535u, 0, TCP_FLAG_ACK, &retx, 0);
    if (!tc.in_recovery || retx != 1) nr_ok = 0;

    tcp_newreno_on_ack(&tc, -1, tc.recover_seq, 65535u, 65535u, 0, TCP_FLAG_ACK, &retx, 0);
    if (tc.in_recovery || tc.cwnd != tc.ssthresh || tc.dup_acks != 0) nr_ok = 0;

    uint32_t ca_before = tc.cwnd;
    tc.send_seq += TCP_MSS;
    tc.send_buf_len = TCP_MSS;
    tcp_newreno_on_ack(&tc, -1, tc.send_unack + TCP_MSS, 65535u, 65535u, 0, TCP_FLAG_ACK, &retx, 0);
    if (tc.cwnd <= ca_before) nr_ok = 0;

    tcp_newreno_on_rto(&tc);
    if (tc.cwnd != TCP_MSS || tc.in_recovery || tc.dup_acks != 0) nr_ok = 0;

    /* 3. OOO yeniden siralama + RX teslimi */
    int ooo_ok = 1;
    int cid = tcp_alloc_conn(TCP_STATE_ESTABLISHED);
    if (cid < 0) {
        ooo_ok = 0;
    } else {
        tcp_connection_t *oc = &tcp_connections[cid];
        oc->recv_ack = 5000u;
        oc->recv_buf_head = 0;
        oc->recv_buf_tail = 0;
        tcp_ooo_insert(oc, 5005u, (const uint8_t *)"WORLD", 5);
        tcp_ooo_insert(oc, 5010u, (const uint8_t *)"!", 1);
        tcp_ooo_insert(oc, 5005u, (const uint8_t *)"WORLD", 5);
        if (oc->recv_ack != 5000u || oc->recv_buf_tail != 0) ooo_ok = 0;

        tcp_rx_write(oc, (const uint8_t *)"HELLO", 5);
        oc->recv_ack += 5;
        uint32_t drained = tcp_ooo_drain(oc);
        if (drained != 6u || oc->recv_ack != 5011u || tcp_rx_avail(cid) != 11u) ooo_ok = 0;

        uint8_t out[16];
        memset(out, 0, sizeof(out));
        tcp_rx_read(oc, out, 11);
        if (memcmp(out, "HELLOWORLD!", 11) != 0) ooo_ok = 0;

        tcp_release_conn(oc);
        if (oc->ooo != 0 || oc->recv_buffer != 0 || oc->send_buffer != 0 ||
            oc->state != TCP_STATE_CLOSED) ooo_ok = 0;
    }

    serial_printf("[tcp10] selftest: max_conn=%d win=%u ISN=%s NewReno=%s OOO=%s -> %s\n",
                  TCP_MAX_CONNECTIONS, (unsigned)TCP_WINDOW_SIZE,
                  isn_ok ? "OK" : "FAIL",
                  nr_ok ? "OK" : "FAIL",
                  ooo_ok ? "OK" : "FAIL",
                  (isn_ok && nr_ok && ooo_ok) ? "PASS" : "FAIL");
}
