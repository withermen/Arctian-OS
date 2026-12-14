/* mbedTLS tabanli HTTPS (TLS 1.3) istemcisi - Arctian. */
#include "https.h"
#include "roots.h"
#include "kernel.h"
#include "net.h"
#include "tcp.h"
#include "sched.h"
#include "dns.h"
#include "ipv4.h"
#include "serial.h"
#include "http.h"
#include "clock.h"
#include "alloc.h"
#include "inflate_gzip.h"
#include "afs.h"

#include "mbedtls/ssl.h"
#include "mbedtls/ssl_ciphersuites.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/memory_buffer_alloc.h"
#include "mbedtls/error.h"
#include "psa/crypto.h"

#define TLS_HEAP_SIZE    (1024 * 1024)
#define HTTPS_READ_CHUNK 16384u
/* Govde tamponunun sabit ust siniri yok: yanit geldikce geometrik buyur
 * (kmalloc + kopya + kfree). Tek sinir bos heap; yetmezse istek sessiz
 * kesme yerine durust hata koduyla (-5) biter. */

static unsigned char tls_heap[TLS_HEAP_SIZE];
static char *https_buf;
static uint32_t https_buf_cap;
static uint8_t *s_gunzip_buf;

static void *https_inf_alloc(size_t n) { return kmalloc(n ? n : 1); }
static void  https_inf_free(void *p) { if (p) kfree(p); }


static int https_grow(uint32_t need) {
    uint32_t nc = https_buf_cap ? https_buf_cap : 64u * 1024u;
    while (nc < need) {
        if (nc > 0x40000000u) return -1;
        nc *= 2;
    }
    size_t room = kmalloc_total() - kmalloc_used() + https_buf_cap;
    if ((size_t)nc > room) return -1;
    char *p = (char *)kmalloc(nc);
    if (!p) return -1;
    if (https_buf) {
        memcpy(p, https_buf, https_buf_cap);
        kfree(https_buf);
    }
    https_buf = p;
    https_buf_cap = nc;
    return 0;
}

static mbedtls_entropy_context  s_entropy;
static mbedtls_ctr_drbg_context s_drbg;
static mbedtls_x509_crt         s_ca;
static mbedtls_ssl_config       s_conf;

static bool s_inited = false;
static bool s_disk_ca_loaded = false;
static int  s_last_err = 0;
static char s_last_url[512];

/* AFS baglandiginda tam CA deposunu (/etc/ssl/certs/ca-certificates.crt)
 * calisma aninda yukler; yoksa roots.c'deki 4 yedek kok CA ile devam eder. */
static void https_try_load_disk_ca(void) {
#ifdef __x86_64__
    if (s_disk_ca_loaded) return;
    if (afs_version() == 0 || afs_is_locked()) return;

    void *h = afs_find_handle("C:/etc/ssl/certs/ca-certificates.crt");
    if (!h) h = afs_find_handle("/etc/ssl/certs/ca-certificates.crt");
    if (!h) return;

    asi_stat_t st;
    if (afs_stat_handle(h, &st) != 0 || st.size == 0 || st.size > (1024u * 1024u))
        return;

    uint8_t *pem = (uint8_t *)kmalloc((size_t)st.size + 1u);
    if (!pem) return;

    uint32_t got = afs_read_at(h, pem, (uint32_t)st.size, 0);
    if (got > 0) {
        pem[got] = '\0';
        int ret = mbedtls_x509_crt_parse(&s_ca, pem, (size_t)got + 1u);
        if (ret >= 0) {
            s_disk_ca_loaded = true;
            serial_printf("[tls] disk CA yuklendi (%u bayt, skip=%d)\n",
                          (unsigned)got, ret);
        }
    }
    kfree(pem);
#endif
}

static void cdbg(const char *tag, const char *s, int n) {
    char buf[4200];
    int o = 0;
    while (tag && *tag && o < 4000) buf[o++] = *tag++;
    for (int i = 0; s && i < n && o < 4180; i++) {
        char ch = s[i];
        buf[o++] = (ch >= 32 && ch < 127) ? ch : '.';
    }
    buf[o++] = '\n';
    buf[o] = 0;
    serial_puts(buf);
}

void https_init(void) {
    if (s_inited) return;

    mbedtls_memory_buffer_alloc_init(tls_heap, sizeof(tls_heap));

    mbedtls_entropy_init(&s_entropy);
    mbedtls_ctr_drbg_init(&s_drbg);
    psa_crypto_init();

    static const char pers[] = "arctian-tls";
    int ret = mbedtls_ctr_drbg_seed(&s_drbg, mbedtls_entropy_func, &s_entropy,
                                    (const unsigned char *)pers, sizeof(pers) - 1);
    if (ret != 0) { s_last_err = ret; return; }

    mbedtls_x509_crt_init(&s_ca);
    /* Kucuk yedek kok CA demetini (roots.c) yukle, ardindan AFS hazirsa
     * C:/etc/ssl/certs/ca-certificates.crt dosyasini calisma aninda ekle. */
    int ca_ret = mbedtls_x509_crt_parse(&s_ca, ca_bundle_pem, ca_bundle_pem_len);
#ifdef ARCTIAN_NET_SELFTEST
    serial_printf("[tls] fallback CA parse ret=%d\n", ca_ret);
#endif
    if (ca_ret < 0) {
        /* Kok CA yuklenemezse dogrulama yapilamaz. */
        s_last_err = ca_ret;
        return;
    }
    https_try_load_disk_ca();

    mbedtls_ssl_config_init(&s_conf);
    mbedtls_ssl_config_defaults(&s_conf, MBEDTLS_SSL_IS_CLIENT,
                                MBEDTLS_SSL_TRANSPORT_STREAM,
                                MBEDTLS_SSL_PRESET_DEFAULT);
    mbedtls_ssl_conf_rng(&s_conf, mbedtls_ctr_drbg_random, &s_drbg);
    mbedtls_ssl_conf_ca_chain(&s_conf, &s_ca, NULL);
    mbedtls_ssl_conf_authmode(&s_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_min_tls_version(&s_conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&s_conf, MBEDTLS_SSL_VERSION_TLS1_3);

    /* Gercek Chrome ClientHello'suna yaklastir: ALPN, cipher ve egriler. */
    static const char *s_alpn[] = { "http/1.1", NULL };
    mbedtls_ssl_conf_alpn_protocols(&s_conf, s_alpn);

    /* F4: AES-NI varsa AES-GCM donanimda hizli; yoksa (QEMU TCG, eski
     * CPU) yazilim AES-GCM yavas -> ChaCha20-Poly1305 yazilimda cok daha
     * hizli. Liste CPUID'e gore kurulur; CBC yedek olarak kalir. */
    static int s_ciphersuites[20];
    {
        int aesni = 0;
#ifdef __x86_64__
        uint32_t a, b, c, d;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                                 : "a"(1), "c"(0));
        aesni = ((c >> 25) & 1) && ((c >> 1) & 1);
#endif
        int n = 0;
        if (aesni) {
            s_ciphersuites[n++] = MBEDTLS_TLS1_3_AES_128_GCM_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS1_3_AES_256_GCM_SHA384;
            s_ciphersuites[n++] = MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256;
        } else {
            s_ciphersuites[n++] = MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS1_3_AES_128_GCM_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS1_3_AES_256_GCM_SHA384;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384;
            s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384;
        }
        s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA;
        s_ciphersuites[n++] = MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA;
        s_ciphersuites[n++] = MBEDTLS_TLS_RSA_WITH_AES_128_CBC_SHA;
        s_ciphersuites[n++] = MBEDTLS_TLS_RSA_WITH_AES_256_CBC_SHA;
        s_ciphersuites[n++] = 0;
    }
    mbedtls_ssl_conf_ciphersuites(&s_conf, s_ciphersuites);

    static const uint16_t s_groups[] = {
        MBEDTLS_SSL_IANA_TLS_GROUP_X25519,
        MBEDTLS_SSL_IANA_TLS_GROUP_SECP256R1,
        MBEDTLS_SSL_IANA_TLS_GROUP_SECP384R1,
        0
    };
    mbedtls_ssl_conf_groups(&s_conf, s_groups);

    static const uint16_t s_sig_algs[] = {
        MBEDTLS_TLS1_3_SIG_ECDSA_SECP256R1_SHA256,
        MBEDTLS_TLS1_3_SIG_RSA_PSS_RSAE_SHA256,
        MBEDTLS_TLS1_3_SIG_RSA_PKCS1_SHA256,
        MBEDTLS_TLS1_3_SIG_ECDSA_SECP384R1_SHA384,
        MBEDTLS_TLS1_3_SIG_RSA_PSS_RSAE_SHA384,
        MBEDTLS_TLS1_3_SIG_RSA_PKCS1_SHA384,
        MBEDTLS_TLS1_3_SIG_RSA_PSS_RSAE_SHA512,
        MBEDTLS_TLS1_3_SIG_RSA_PKCS1_SHA512,
        MBEDTLS_TLS1_3_SIG_ECDSA_SECP521R1_SHA512,
        MBEDTLS_TLS1_3_SIG_NONE
    };
    mbedtls_ssl_conf_sig_algs(&s_conf, s_sig_algs);

    mbedtls_ssl_conf_tls13_key_exchange_modes(
        &s_conf, MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL |
                 MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL);

    s_inited = true;
    s_last_err = 0;
}

/* ---- BIO: mbedTLS'i mevcut TCP yigini uzerinden tasir ---- */
static int tls_bio_send(void *ctx, const unsigned char *buf, size_t len) {
    int conn = *(int *)ctx;
    if (len == 0) return 0;
    if (len > 16384) len = 16384;
    /* En fazla 1400 baytlik parcalarla gonder; pencere yetmezse kucult.
     * Dikkat: eski parcalama mantiginda len <= 1400 iken gonderim cagrisi
     * hic yapilmadan "tamam" donuyordu; ClientHello (<=1400 bayt) bu yuzden
     * hic yola cikmiyor, el sikisma boslukta zaman asimina dusuyordu. */
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > 1400) n = 1400;
        while (n > 0 && !tcp_send(conn, (const uint8_t *)buf + off, (uint16_t)n))
            n >>= 1;
        if (n == 0) break;               /* 1 bayt bile sigmadi: ilerleme yok */
        off += n;
    }
    if (off == 0) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return (int)off;                     /* kismi ise mbedTLS devamini ister */
}

static int tls_bio_recv(void *ctx, unsigned char *buf, size_t len) {
    int conn = *(int *)ctx;
    if (len == 0) return 0;
    if (len > 16384) len = 16384;

    /* Okuma zaman asimi: TCG/emulasyonda 3 sn yetmiyordu; yavas ama
     * calisan baglantilar "TLS hatasi" gibi gorunuyordu. */
    uint64_t deadline = clock_ms() + 6000;
    for (;;) {
        int st = tcp_state(conn);
        int n = tcp_receive(conn, (uint8_t *)buf, (uint16_t)len);
        if (n > 0) return n;
        if (n < 0 || st == TCP_STATE_CLOSED || st == TCP_STATE_TIME_WAIT ||
            st == TCP_STATE_CLOSE_WAIT)
            return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
        if ((int64_t)(clock_ms() - deadline) >= 0) return MBEDTLS_ERR_SSL_TIMEOUT;
        sched_sleep_ms(1);   /* F2: pause-spin yerine uyku (RX halkasi tasmaz) */
    }
}

/* ---- Cerez deposu: Set-Cookie sakla, Cookie gonder ---- */
#define CK_MAX      128
#define CK_HOSTMAX  128
#define CK_NAMEMAX  64
#define CK_VALMAX   4096

typedef struct {
    char host[CK_HOSTMAX];
    char name[CK_NAMEMAX];
    char val[CK_VALMAX];
    char secure;      /* 1: cerez TLS uzerinde kuruldu ya da Secure
                       * bayrakli geldi; duz http'ye hic gitmez (madde 27) */
} ck_ent_t;

static ck_ent_t s_ck[CK_MAX];
static int s_ck_count = 0;

static int ck_len(const char *s) {
    int n = 0;
    if (s) while (s[n]) n++;
    return n;
}

static void ck_copy(char *dst, int cap, const char *src, int n) {
    if (cap <= 0) return;
    if (n > cap - 1) n = cap - 1;
    for (int i = 0; i < n; i++) dst[i] = src[i];
    dst[n] = 0;
}

static char ck_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int ck_eqn(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        if (!a[i] || !b[i] || ck_lower(a[i]) != ck_lower(b[i])) return 0;
    }
    return 1;
}

static int ck_host_match(const char *req, const char *dom) {
    int rl = ck_len(req), dl = ck_len(dom);
    if (dl == 0 || rl < dl) return 0;
    if (rl == dl) return ck_eqn(req, dom, dl);
    int off = rl - dl;
    return (req[off - 1] == '.') && ck_eqn(req + off, dom, dl);
}

static void ck_set(const char *host, const char *name, int nlen,
                   const char *val, int vlen, int secure) {
    if (!host || !name || nlen <= 0) return;
    int idx = -1;
    int hl = ck_len(host);
    for (int i = 0; i < s_ck_count; i++) {
        if (ck_eqn(s_ck[i].name, name, nlen) &&
            ck_eqn(s_ck[i].host, host, hl) &&
            ck_len(s_ck[i].name) == nlen && ck_len(s_ck[i].host) == hl) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        if (s_ck_count < CK_MAX) idx = s_ck_count++;
        else idx = 0;
    }
    ck_copy(s_ck[idx].host, CK_HOSTMAX, host, hl);
    ck_copy(s_ck[idx].name, CK_NAMEMAX, name, nlen);
    ck_copy(s_ck[idx].val, CK_VALMAX, val, vlen);
    s_ck[idx].secure = (char)(secure ? 1 : 0);
}

static int ck_build(const char *host, int tls, char *out, int cap) {
    int o = 0;
    for (int i = 0; i < s_ck_count; i++) {
        if (!ck_host_match(host, s_ck[i].host)) continue;
        if (s_ck[i].secure && !tls) continue;   /* guvenli cerez http'ye gitmez */
        int need = ck_len(s_ck[i].name) + 1 + ck_len(s_ck[i].val) + (o ? 2 : 0);
        if (o + need >= cap - 1) break;
        if (o) { out[o++] = ';'; out[o++] = ' '; }
        for (const char *n = s_ck[i].name; *n && o < cap - 1; n++) out[o++] = *n;
        if (o < cap - 1) out[o++] = '=';
        for (const char *v = s_ck[i].val; *v && o < cap - 1; v++) out[o++] = *v;
    }
    out[o] = 0;
    return o;
}

static void ck_absorb(const char *hdr, uint32_t hlen, const char *host, int tls) {
    uint32_t i = 0;
    while (i < hlen) {
        uint32_t ls = i;
        while (i < hlen && hdr[i] != '\n') i++;
        uint32_t le = i;
        if (i < hlen) i++;
        if (le > ls && hdr[le - 1] == '\r') le--;
        if (le - ls <= 11) continue;
        if (!ck_eqn(hdr + ls, "set-cookie:", 11)) continue;

        uint32_t p = ls + 11;
        while (p < le && (hdr[p] == ' ' || hdr[p] == '\t')) p++;
        uint32_t ns = p;
        while (p < le && hdr[p] != '=' && hdr[p] != ';') p++;
        if (p >= le || hdr[p] != '=') continue;
        uint32_t ne = p;
        p++;
        uint32_t vs = p;
        while (p < le && hdr[p] != ';') p++;
        uint32_t ve = p;
        while (ve > vs && (hdr[ve - 1] == ' ' || hdr[ve - 1] == '\t')) ve--;

        char dom[CK_HOSTMAX];
        ck_copy(dom, CK_HOSTMAX, host, ck_len(host));
        int secure = tls;              /* TLS uzerinde kuruldu: Secure gibi */
        int dom_done = 0;
        int dom_override = 0;
        uint32_t q = ve;
        while (q + 6 <= le) {
            if (!dom_done && q + 7 <= le && ck_eqn(hdr + q, "domain=", 7)) {
                uint32_t ds = q + 7;
                uint32_t de = ds;
                while (de < le && hdr[de] != ';' && hdr[de] != ' ' && hdr[de] != '\t') de++;
                if (ds < de && hdr[ds] == '.') ds++;
                if (de > ds) {
                    ck_copy(dom, CK_HOSTMAX, hdr + ds, (int)(de - ds));
                    dom_override = 1;
                }
                dom_done = 1;
            }
            if ((q == ve || hdr[q - 1] == ';') && le - q >= 6 &&
                ck_eqn(hdr + q, "secure", 6)) {
                uint32_t e2 = q + 6;
                if (e2 == le || hdr[e2] == ';' || hdr[e2] == ' ' || hdr[e2] == '\t')
                    secure = 1;
            }
            q++;
        }
        if (dom_override) {
            int has_dot = 0;
            for (int k = 0; dom[k]; k++) {
                if (dom[k] == '.') { has_dot = 1; break; }
            }
            if (!has_dot || !ck_host_match(host, dom)) continue;
        }
        ck_set(dom, hdr + ns, (int)(ne - ns), hdr + vs, (int)(ve - vs), secure);
        cdbg("[ck] absorb ", hdr + ns, (int)(ne - ns));
    }
}

void https_cookie_set(const char *host, const char *name, const char *value) {
    https_cookie_set2(host, name, value, 0);
}

/* secure=1: cerez yalnizca TLS baglantilarina gonderilir (madde 27). */
void https_cookie_set2(const char *host, const char *name, const char *value,
                       int secure) {
    if (!host || !name || !name[0]) return;
    cdbg("[ck] jsset name=", name, ck_len(name));
    cdbg("[ck] jsval=", value ? value : "", ck_len(value ? value : ""));
    ck_set(host, name, ck_len(name), value ? value : "", ck_len(value ? value : ""),
           secure);
}

/* http yigininin (http.c) cerez deposuna erisimi (madde 27). */
int https_ck_build(const char *host, int tls, char *out, int cap) {
    return ck_build(host, tls, out, cap);
}

void https_ck_absorb(const char *hdr, uint32_t hlen, const char *host, int tls) {
    ck_absorb(hdr, hlen, host, tls);
}

uint32_t https_ck_export(char *out, uint32_t cap) {
    if (!out || cap < 2) return 0;
    uint32_t o = 0;
    for (int i = 0; i < s_ck_count; i++) {
        int hl = ck_len(s_ck[i].host);
        int nl = ck_len(s_ck[i].name);
        int vl = ck_len(s_ck[i].val);
        if (hl <= 0 || nl <= 0) continue;
        if (o + (uint32_t)(hl + nl + vl + 6) >= cap) break;
        for (int k = 0; k < hl; k++) out[o++] = s_ck[i].host[k];
        out[o++] = '\t';
        for (int k = 0; k < nl; k++) out[o++] = s_ck[i].name[k];
        out[o++] = '\t';
        for (int k = 0; k < vl; k++) {
            char ch = s_ck[i].val[k];
            out[o++] = (ch == '\n' || ch == '\r' || ch == '\t') ? ' ' : ch;
        }
        out[o++] = '\t';
        out[o++] = s_ck[i].secure ? '1' : '0';
        out[o++] = '\n';
    }
    out[o] = 0;
    return o;
}

static const char *https_send_raw(const char *method, const char *host, uint16_t port,
                                  const char *path, const char *content_type,
                                  const char *extra_headers, const void *body,
                                  uint32_t body_len, uint32_t *len_out) {
    if (!s_inited) https_init();
    if (!s_inited) return 0;
    if (!s_disk_ca_loaded) https_try_load_disk_ca();
    if (!host || !host[0]) return 0;
    if (!method || !method[0]) method = "GET";
    if (!path || !path[0]) path = "/";
    cdbg("[ck] REQ ", path, (int)ck_len(path));

    uint8_t ip[4];
    dns_result_t res[DNS_RESULT_MAX];
    int dn = 0;
    if (!dns_resolve(host, res, &dn) || dn <= 0) { s_last_err = -2; return 0; }
    for (int i = 0; i < 4; i++) ip[i] = res[0].ip[i];

    int conn = tcp_connect(ip, port);
    if (conn < 0) { s_last_err = -3; return 0; }

    mbedtls_ssl_context ssl;
    mbedtls_ssl_init(&ssl);

    int ret = mbedtls_ssl_setup(&ssl, &s_conf);
    if (ret == 0) {
        mbedtls_ssl_set_hostname(&ssl, host);
        mbedtls_ssl_set_bio(&ssl, &conn, tls_bio_send, tls_bio_recv, NULL);

        uint64_t hs_deadline = clock_ms() + 30000;
        for (;;) {
            ret = mbedtls_ssl_handshake(&ssl);
            if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
                ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                if ((int64_t)(clock_ms() - hs_deadline) >= 0) {
                    ret = MBEDTLS_ERR_SSL_TIMEOUT;
                    break;
                }
                continue;
            }
            break;
        }
    }

    if (ret == 0) {
        char req[8192];
        uint32_t r = 0;
        for (int i = 0; method[i] && r < 24; i++) req[r++] = method[i];
        req[r++] = ' ';
        for (int i = 0; path[i] && r < 3000; i++) req[r++] = path[i];
        const char *v = " HTTP/1.1\r\nHost: ";
        while (*v) req[r++] = *v++;
        for (int i = 0; host[i] && r < 3100; i++) req[r++] = host[i];
        char ck[6144];
        if (ck_build(host, 1, ck, sizeof(ck)) > 0) {
            cdbg("[ck] cookie=", ck, (int)ck_len(ck));
            const char *ch = "\r\nCookie: ";
            while (*ch) req[r++] = *ch++;
            for (int i = 0; ck[i] && r < 6800; i++) req[r++] = ck[i];
        }
        const char *tail =
            "\r\nUser-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
            "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/122.0.0.0 Safari/537.36"
            "\r\nsec-ch-ua: \"Chromium\";v=\"122\", \"Not(A:Brand\";v=\"24\", "
            "\"Google Chrome\";v=\"122\""
            "\r\nsec-ch-ua-mobile: ?0"
            "\r\nsec-ch-ua-platform: \"Windows\""
            "\r\nAccept: text/html,application/xhtml+xml,application/xml;q=0.9,"
            "image/avif,image/webp,image/apng,*/*;q=0.8"
            "\r\nAccept-Language: tr-TR,tr;q=0.9,en-US;q=0.8,en;q=0.7"
            "\r\nAccept-Encoding: gzip, deflate"
            "\r\nConnection: close";
        while (*tail && r < 7600) req[r++] = *tail++;

        if (content_type && content_type[0]) {
            const char *cth = "\r\nContent-Type: ";
            while (*cth && r < 7750) req[r++] = *cth++;
            for (int i = 0; content_type[i] && r < 7850; i++) req[r++] = content_type[i];
        }
        if (extra_headers && extra_headers[0]) {
            if (r < 7950) { req[r++] = '\r'; req[r++] = '\n'; }
            for (int i = 0; extra_headers[i] && r < 8080; i++) req[r++] = extra_headers[i];
            while (r >= 2 && req[r - 2] == '\r' && req[r - 1] == '\n') r -= 2;
        }
        int need_cl = (body_len > 0) ||
                      (method[0] == 'P' && (method[1] == 'O' || method[1] == 'U' || method[1] == 'A'));
        if (need_cl) {
            const char *clh = "\r\nContent-Length: ";
            while (*clh && r < 8140) req[r++] = *clh++;
            char nb[16]; int ni = 0; uint32_t bl = body_len;
            if (bl == 0) nb[ni++] = '0';
            while (bl) { nb[ni++] = (char)('0' + (bl % 10u)); bl /= 10u; }
            while (ni && r < 8170) req[r++] = nb[--ni];
        }
        req[r++] = '\r'; req[r++] = '\n'; req[r++] = '\r'; req[r++] = '\n';

        size_t off = 0;
        uint64_t wr_deadline = clock_ms() + 20000;
        while (off < r) {
            ret = mbedtls_ssl_write(&ssl, (const unsigned char *)req + off, r - off);
            if (ret > 0) { off += (size_t)ret; continue; }
            if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                if ((int64_t)(clock_ms() - wr_deadline) >= 0) { ret = -100; break; }
                continue;
            }
            break;
        }
        if (ret >= 0 && body && body_len > 0) {
            const unsigned char *bp = (const unsigned char *)body;
            size_t bo = 0;
            while (bo < body_len) {
                ret = mbedtls_ssl_write(&ssl, bp + bo, body_len - bo);
                if (ret > 0) { bo += (size_t)ret; continue; }
                if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                    if ((int64_t)(clock_ms() - wr_deadline) >= 0) { ret = -100; break; }
                    continue;
                }
                break;
            }
        }
    }

    uint32_t total = 0;
    int hdr_end = -1;
    int has_cl = 0;
    uint32_t content_len = 0;
    uint64_t rd_deadline = clock_ms() + 20000;   /* son bayttan beri 20 sn */
    if (ret >= 0) {
        for (;;) {
            uint32_t rd_want = HTTPS_READ_CHUNK;
            if (hdr_end > 0 && has_cl) {
                uint32_t end_pos = (uint32_t)hdr_end + content_len;
                if (total < end_pos && (end_pos - total) < rd_want)
                    rd_want = end_pos - total;
            }
            if (total + rd_want + 1u > https_buf_cap &&
                https_grow(total + rd_want + 1u) != 0) { ret = -5; break; }
            ret = mbedtls_ssl_read(&ssl, (unsigned char *)https_buf + total, rd_want);
            if (ret > 0) {
                rd_deadline = clock_ms() + 20000;
                total += (uint32_t)ret;

                if (hdr_end < 0) {
                    for (uint32_t i = 0; i + 3 < total; i++) {
                        if (https_buf[i] == '\r' && https_buf[i + 1] == '\n' &&
                            https_buf[i + 2] == '\r' && https_buf[i + 3] == '\n') {
                            hdr_end = (int)(i + 4);
                            break;
                        }
                    }
                    if (hdr_end > 0) {
                        static const char clname[] = "content-length";
                        for (int i = 0; i + 14 < hdr_end; i++) {
                            int m = 1;
                            for (int k = 0; k < 14; k++) {
                                char a = https_buf[i + k];
                                if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                                if (a != clname[k]) { m = 0; break; }
                            }
                            if (!m) continue;
                            int j = i + 14;
                            while (j < hdr_end && (https_buf[j] == ' ' || https_buf[j] == '\t' ||
                                   https_buf[j] == ':')) j++;
                            uint32_t v = 0;
                            while (j < hdr_end && https_buf[j] >= '0' && https_buf[j] <= '9') {
                                v = v * 10u + (uint32_t)(https_buf[j] - '0');
                                j++;
                            }
                            has_cl = 1; content_len = v;
                            break;
                        }
                    }
                }

                if (hdr_end > 0 && has_cl &&
                    total >= (uint32_t)hdr_end + content_len) break;
                if (hdr_end > 0 && !has_cl && total >= 5 &&
                    https_buf[total - 5] == '0' && https_buf[total - 4] == '\r' &&
                    https_buf[total - 3] == '\n' && https_buf[total - 2] == '\r' &&
                    https_buf[total - 1] == '\n') break;
                continue;
            }
            if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE ||
                ret == MBEDTLS_ERR_SSL_TIMEOUT ||
                ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                if ((int64_t)(clock_ms() - rd_deadline) >= 0) { ret = -101; break; }
                continue;
            }
            break; /* 0, close notify veya hata */
        }
    }
    if (total == 0 || (has_cl && hdr_end > 0 && total < (uint32_t)hdr_end + content_len) ||
        total >= 65536u) {
        serial_printf("[https] done total=%u cl=%d ret=%d cap=%u\n",
                      total, has_cl ? (int)content_len : -1, ret, https_buf_cap);
    }

    {
        uint32_t hle = total;
        for (uint32_t i = 0; i + 3 < total; i++) {
            if (https_buf[i] == '\r' && https_buf[i + 1] == '\n' &&
                https_buf[i + 2] == '\r' && https_buf[i + 3] == '\n') {
                hle = i;
                break;
            }
        }
        if (hle > 0) ck_absorb(https_buf, hle, host, 1);
    }

    s_last_err = ret;
    mbedtls_ssl_close_notify(&ssl);
    mbedtls_ssl_free(&ssl);
    tcp_close(conn);

    if (total == 0 || ret == -5) return 0;
    https_buf[total] = 0;
    if (len_out) *len_out = total;
    return https_buf;
}

const char *https_get(const char *host, uint16_t port, const char *path,
                      uint32_t *len_out) {
    return https_send_raw("GET", host, port, path, 0, 0, 0, 0, len_out);
}

static const char *https_send_url(const char *method, const char *url,
                                  const char *content_type, const char *extra_headers,
                                  const void *body, uint32_t body_len, uint32_t *len_out) {
    if (!url) return 0;
    const char *p = url;
    if (!(p[0]=='h'&&p[1]=='t'&&p[2]=='t'&&p[3]=='p'&&p[4]=='s')) return 0;
    p += 5;
    if (p[0]==':'&&p[1]=='/'&&p[2]=='/') p += 3;

    char host[128];
    int hl = 0;
    while (*p && *p != '/' && *p != ':' && hl < 127) host[hl++] = *p++;
    host[hl] = 0;
    if (hl == 0) return 0;

    uint16_t port = 443;
    if (*p == ':') {
        p++;
        uint32_t pv = 0;
        while (*p >= '0' && *p <= '9') { pv = pv*10u + (uint32_t)(*p-'0'); p++; }
        if (pv > 0 && pv < 65536u) port = (uint16_t)pv;
    }
    const char *path = (*p == '/') ? p : "/";
    return https_send_raw(method, host, port, path, content_type, extra_headers,
                          body, body_len, len_out);
}

const char *https_get_url(const char *url, uint32_t *len_out) {
    return https_send_url("GET", url, 0, 0, 0, 0, len_out);
}

/* ================================================================== */
/* Yonlendirme takibi + chunked cozumu + yalnizca govde getirisi       */
/* ================================================================== */

static int ci_starts_with(const char *s, const char *p) {
    for (; *p; s++, p++) {
        char ca = *s, cb = *p;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb || ca == 0) return 0;
    }
    return 1;
}

static int ci_contains_n(const char *hay, uint32_t n, const char *needle) {
    if (!needle || !needle[0]) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = i;
        const char *b = needle;
        while (k < n && *b) {
            char ca = hay[k], cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
            if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
            if (ca != cb) break;
            k++; b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

static int ci_contains(const char *hay, const char *needle) {
    if (!hay) return 0;
    uint32_t n = 0; while (hay[n]) n++;
    return ci_contains_n(hay, n, needle);
}

/* Ham yanit baslik blogunda "name: value" arar. */
static int raw_header_value(const char *hdr, uint32_t hlen, const char *name,
                            char *out, int cap) {
    uint32_t i = 0;
    while (i < hlen) {
        uint32_t ls = i;
        while (i < hlen && hdr[i] != '\n') i++;
        uint32_t le = i;
        if (i < hlen) i++;
        if (le > ls && hdr[le - 1] == '\r') le--;

        uint32_t c = ls;
        while (c < le && hdr[c] != ':') c++;
        if (c < le) {
            uint32_t nl = c - ls;
            int match = 1;
            int j = 0;
            for (; name[j]; j++) {
                if (j >= (int)nl) { match = 0; break; }
                char a = hdr[ls + (uint32_t)j], b = name[j];
                if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
                if (a != b) { match = 0; break; }
            }
            if (match && j == (int)nl) {
                uint32_t v = c + 1;
                while (v < le && (hdr[v] == ' ' || hdr[v] == '\t')) v++;
                int o = 0;
                while (v < le && o < cap - 1) out[o++] = hdr[v++];
                out[o] = 0;
                return 1;
            }
        }
    }
    return 0;
}

/* "Transfer-Encoding: chunked" govdesini cozer. */
static uint32_t decode_chunked(const char *in, uint32_t in_len,
                               char *out, uint32_t out_cap) {
    uint32_t ip = 0, op = 0;
    while (ip < in_len) {
        uint32_t sz = 0;
        int digits = 0;
        while (ip < in_len) {
            char c = in[ip];
            int v = -1;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            if (v < 0) break;
            sz = (sz << 4) | (uint32_t)v;
            ip++; digits++;
            if (digits > 8) break;
        }
        if (digits == 0) break;
        while (ip < in_len && in[ip] != '\n') ip++;   /* uzanti/CRLF atla */
        if (ip < in_len) ip++;
        if (sz == 0) break;                            /* son chunk */
        if (ip + sz > in_len) sz = in_len - ip;
        for (uint32_t k = 0; k < sz && op < out_cap - 1; k++)
            out[op++] = in[ip + k];
        ip += sz;
        while (ip < in_len && (in[ip] == '\r' || in[ip] == '\n')) ip++;
    }
    out[op] = 0;
    return op;
}

/* URL'den sema + yetki ayirir; path baslangicini dondurur. */
static const char *split_authority(const char *url, char *scheme, int scap,
                                   char *auth, int acap) {
    const char *p = url;
    const char *s = p;
    while (*p && *p != ':') p++;
    int sl = (int)(p - s);
    if (sl >= scap) sl = scap - 1;
    for (int i = 0; i < sl; i++) scheme[i] = s[i];
    scheme[sl] = 0;
    if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
    else p = s;
    const char *a = p;
    while (*p && *p != '/') p++;
    int al = (int)(p - a);
    if (al >= acap) al = acap - 1;
    for (int i = 0; i < al; i++) auth[i] = a[i];
    auth[al] = 0;
    return p;
}

static void str_copy_n(char *dst, const char *src, int cap) {
    int i = 0;
    for (; src[i] && i < cap - 1; i++) dst[i] = src[i];
    dst[i] = 0;
}

/* Location'i mutlak URL'ye cevirir. */
static void resolve_location(const char *base, const char *loc, char *out, int cap) {
    char scheme[8], auth[160];
    split_authority(base, scheme, sizeof(scheme), auth, sizeof(auth));
    int o = 0;
    if (ci_starts_with(loc, "http://") || ci_starts_with(loc, "https://")) {
        for (int i = 0; loc[i] && o < cap - 1; i++) out[o++] = loc[i];
    } else if (loc[0] == '/' && loc[1] == '/') {
        for (int i = 0; scheme[i] && o < cap - 1; i++) out[o++] = scheme[i];
        if (o < cap - 1) out[o++] = ':';
        for (int i = 0; loc[i] && o < cap - 1; i++) out[o++] = loc[i];
    } else if (loc[0] == '/') {
        for (int i = 0; scheme[i] && o < cap - 1; i++) out[o++] = scheme[i];
        for (int i = 0; "://"[i] && o < cap - 1; i++) out[o++] = "://"[i];
        for (int i = 0; auth[i] && o < cap - 1; i++) out[o++] = auth[i];
        for (int i = 0; loc[i] && o < cap - 1; i++) out[o++] = loc[i];
    } else {
        for (int i = 0; scheme[i] && o < cap - 1; i++) out[o++] = scheme[i];
        for (int i = 0; "://"[i] && o < cap - 1; i++) out[o++] = "://"[i];
        for (int i = 0; auth[i] && o < cap - 1; i++) out[o++] = auth[i];
        if (o < cap - 1) out[o++] = '/';
        for (int i = 0; loc[i] && o < cap - 1; i++) out[o++] = loc[i];
    }
    out[o] = 0;
}

static char *https_maybe_decompress(const char *hdr, uint32_t hlen,
                                    char *body, uint32_t blen, uint32_t *out_len) {
    *out_len = blen;
    if (!body || blen < 2) return body;
    char ce[48];
    ce[0] = 0;
    raw_header_value(hdr, hlen, "Content-Encoding", ce, sizeof(ce));
    int is_gzip = ci_contains(ce, "gzip") ||
                  (blen >= 18 && (uint8_t)body[0] == 0x1F && (uint8_t)body[1] == 0x8B && (uint8_t)body[2] == 8);
    int is_deflate = (!is_gzip && ci_contains(ce, "deflate"));
    if (!is_gzip && !is_deflate) return body;

    uint8_t *dec = 0;
    uint32_t declen = 0;
    uint32_t max_out = 8u * 1024u * 1024u;
    int rc = is_gzip
        ? inflate_gzip((const uint8_t *)body, blen, https_inf_alloc, https_inf_free, &dec, &declen, max_out)
        : inflate_deflate_auto((const uint8_t *)body, blen, https_inf_alloc, https_inf_free, &dec, &declen, max_out);
    if (rc == 0 && dec) {
        if (s_gunzip_buf) kfree(s_gunzip_buf);
        s_gunzip_buf = dec;
        *out_len = declen;
        return (char *)dec;
    }
    return body;
}

/* Tam HTTP/HTTPS istek motoru: GET/POST/PUT/PATCH/DELETE + ozel basliklar +
 * govde + 301/302/303/307/308 yonlendirme + chunked + gzip/deflate acma. */
const char *https_request(const char *method, const char *url,
                          const char *content_type, const char *extra_headers,
                          const void *req_body, uint32_t req_body_len,
                          int *status_out, uint32_t *len_out) {
    if (status_out) *status_out = 0;
    if (len_out) *len_out = 0;
    if (!url || !url[0]) return 0;

    char cur[1024];
    str_copy_n(cur, url, sizeof(cur));
    char cur_meth[16];
    str_copy_n(cur_meth, (method && method[0]) ? method : "GET", sizeof(cur_meth));
    const void *cur_body = req_body;
    uint32_t cur_blen = req_body_len;
    const char *cur_ct = content_type;

    for (int hop = 0; hop < 6; hop++) {
        if (ci_starts_with(cur, "https://")) {
            uint32_t rl = 0;
            const char *raw_c = https_send_url(cur_meth, cur, cur_ct, extra_headers,
                                               cur_body, cur_blen, &rl);
            if (!raw_c || rl == 0) return 0;
            char *raw = (char *)raw_c;

            uint32_t hlen = rl, boff = rl;
            for (uint32_t i = 0; i + 3 < rl; i++) {
                if (raw[i] == '\r' && raw[i + 1] == '\n' &&
                    raw[i + 2] == '\r' && raw[i + 3] == '\n') {
                    hlen = i; boff = i + 4; break;
                }
            }
            int status = 0;
            if (rl >= 12) status = (raw[9] - '0') * 100 + (raw[10] - '0') * 10 + (raw[11] - '0');

            char *body = raw + boff;
            uint32_t body_len = rl - boff;
            uint32_t blen = body_len;
            if (body_len > 0 && ci_contains_n(raw, hlen, "Transfer-Encoding") &&
                ci_contains_n(raw, hlen, "chunked")) {
                blen = decode_chunked(body, body_len, body, body_len + 1);
            } else {
                body[body_len] = 0;
            }

            if (status >= 300 && status < 400) {
                char loc[1024];
                if (raw_header_value(raw, hlen, "Location", loc, sizeof(loc)) && loc[0]) {
                    char nxt[1024];
                    resolve_location(cur, loc, nxt, sizeof(nxt));
                    str_copy_n(cur, nxt, sizeof(cur));
                    /* RFC 9110: 301/302/303 -> GET'e don; 307/308 -> method/govdeyi koru */
                    if (status != 307 && status != 308) {
                        str_copy_n(cur_meth, "GET", sizeof(cur_meth));
                        cur_body = 0; cur_blen = 0; cur_ct = 0;
                    }
                    continue;
                }
            }
            uint32_t fin_len = blen;
            char *fin_body = https_maybe_decompress(raw, hlen, body, blen, &fin_len);
            if (status_out) *status_out = status;
            if (len_out) *len_out = fin_len;
            str_copy_n(s_last_url, cur, sizeof(s_last_url));
            return fin_body;
        } else {
            http_response_t resp;
            if (!http_get(cur, &resp)) return 0;
            const char *te = http_header_get(&resp, "Transfer-Encoding");
            char *body = resp.body ? resp.body : (char *)"";
            uint32_t body_len = resp.body ? resp.body_length : 0;
            uint32_t blen = body_len;
            if (body_len > 0 && te && ci_contains(te, "chunked")) {
                blen = decode_chunked(body, body_len, body, body_len + 1);
            }
            if (resp.status_code >= 300 && resp.status_code < 400) {
                const char *loc = http_header_get(&resp, "Location");
                if (loc && loc[0]) {
                    char nxt[512];
                    resolve_location(cur, loc, nxt, sizeof(nxt));
                    str_copy_n(cur, nxt, sizeof(cur));
                    if (resp.status_code != 307 && resp.status_code != 308) {
                        str_copy_n(cur_meth, "GET", sizeof(cur_meth));
                        cur_body = 0; cur_blen = 0; cur_ct = 0;
                    }
                    continue;
                }
            }
            if (status_out) *status_out = resp.status_code;
            if (len_out) *len_out = blen;
            str_copy_n(s_last_url, cur, sizeof(s_last_url));
            return body;
        }
    }
    return 0;
}

/* http/https ortak getirme: yonlendirmeleri (max 6) takip eder, chunked +
 * gzip/deflate cozer ve YALNIZCA govdeyi dondurur. */
const char *https_fetch_body(const char *url, uint32_t *len_out) {
    return https_request("GET", url, 0, 0, 0, 0, 0, len_out);
}

const char *https_fetch_last_url(void) {
    return s_last_url;
}

void https_last_error(char *buf, int cap) {
    if (!buf || cap <= 0) return;
    mbedtls_strerror(s_last_err, buf, (size_t)cap);
}

/* ================================================================== */
/* 0.8.2: Akisli govde indirme (cekirdek guncellemesi)                 */
/*                                                                    */
/* Govde tamponu dinamik buyur; bu yol yanit geldikce parcalari cagriya */
/* devreder: disk sektorlerine dogrudan yazilabilir. chunked govde     */
/* desteklenmez (GitHub cikis varliklari Content-Length gonderir).     */
/* Yonlendirmeler takip edilir.                                        */
/* ================================================================== */

#define STREAM_HIWATER (32u * 1024u)

int https_stream(const char *url, https_sink_fn sink, void *ctx) {
    if (!s_inited) https_init();
    if (!s_inited || !url || !url[0] || !sink) return -1;
    if (!s_disk_ca_loaded) https_try_load_disk_ca();

    char cur[1024];
    str_copy_n(cur, url, sizeof(cur));

    for (int hop = 0; hop < 6; hop++) {
        if (!ci_starts_with(cur, "https://")) return -1;  /* ham yazim yalniz TLS */
        const char *p = cur + 8;
        char host[128];
        int hl = 0;
        while (*p && *p != '/' && *p != ':' && hl < 127) host[hl++] = *p++;
        host[hl] = 0;
        if (hl == 0) return -1;
        uint16_t port = 443;
        if (*p == ':') {
            p++;
            uint32_t pv = 0;
            while (*p >= '0' && *p <= '9') { pv = pv * 10u + (uint32_t)(*p - '0'); p++; }
            if (pv > 0 && pv < 65536u) port = (uint16_t)pv;
        }
        const char *path = (*p == '/') ? p : "/";

        uint8_t ip[4];
        dns_result_t res[DNS_RESULT_MAX];
        int dn = 0;
        if (!dns_resolve(host, res, &dn) || dn <= 0) {
            serial_printf("[hs] dns FAIL host=%s\n", host);
            s_last_err = -2; return -1;
        }
        for (int i = 0; i < 4; i++) ip[i] = res[0].ip[i];
        serial_printf("[hs] hop%d host=%s\n", hop, host);

        int conn = tcp_connect(ip, port);
        if (conn < 0) { serial_printf("[hs] tcp FAIL\n"); s_last_err = -3; return -1; }

        mbedtls_ssl_context ssl;
        mbedtls_ssl_init(&ssl);
        int ret = mbedtls_ssl_setup(&ssl, &s_conf);
        if (ret == 0) {
            mbedtls_ssl_set_hostname(&ssl, host);
            mbedtls_ssl_set_bio(&ssl, &conn, tls_bio_send, tls_bio_recv, NULL);
            uint64_t hs_deadline = clock_ms() + 30000;
            for (;;) {
                ret = mbedtls_ssl_handshake(&ssl);
                if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
                    ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                    if ((int64_t)(clock_ms() - hs_deadline) >= 0) {
                        ret = MBEDTLS_ERR_SSL_TIMEOUT;
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        if (ret != 0) serial_printf("[hs] tls handshake ret=%d\n", ret);

        if (ret == 0) {
            char req[3072];
            uint32_t r = 0;
            const char *pre = "GET ";
            while (*pre) req[r++] = *pre++;
            for (int i = 0; path[i] && r < 1400; i++) req[r++] = path[i];
            const char *v = " HTTP/1.1\r\nHost: ";
            while (*v) req[r++] = *v++;
            for (int i = 0; host[i] && r < 1500; i++) req[r++] = host[i];
            char ck[6144];
            if (ck_build(host, 1, ck, sizeof(ck)) > 0) {
                const char *ch = "\r\nCookie: ";
                while (*ch) req[r++] = *ch++;
                for (int i = 0; ck[i] && r < 2700; i++) req[r++] = ck[i];
            }
            const char *tail =
                "\r\nUser-Agent: ArctianOS-Update/1.0"
                "\r\nAccept: application/octet-stream"
                "\r\nAccept-Encoding: identity"
                "\r\nConnection: close\r\n\r\n";
            while (*tail && r < sizeof(req) - 1) req[r++] = *tail++;

            uint64_t wr_deadline = clock_ms() + 20000;
            size_t off = 0;
            while (off < r) {
                ret = mbedtls_ssl_write(&ssl, (const unsigned char *)req + off, r - off);
                if (ret > 0) { off += (size_t)ret; continue; }
                if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                    if ((int64_t)(clock_ms() - wr_deadline) >= 0) { ret = -100; break; }
                    continue;
                }
                break;
            }
            if (off >= r) ret = 0;   /* istek tam gitti: yukari sayilari
                                      * basari sayma; govde okumaya gec */
        }

        int status = 0, hdr_end = -1, hdr_len = 0;
        int has_cl = 0, chunked = 0, body_live = 0;
        uint32_t content_len = 0, body_at = 0, total = 0;
        uint64_t delivered = 0;
        char loc[1024];
        loc[0] = 0;
        int err = 0, done = 0;

        if (ret == 0) {
            uint64_t rd_deadline = clock_ms() + 30000;
            for (;;) {
                uint32_t rd_want = HTTPS_READ_CHUNK;
                if (body_live && has_cl) {
                    uint64_t rem_cl = (uint64_t)content_len - delivered - (uint64_t)(total - body_at);
                    if (rem_cl > 0 && rem_cl < rd_want) rd_want = (uint32_t)rem_cl;
                }
                if (total + rd_want + 1u > https_buf_cap &&
                    https_grow(total + rd_want + 1u) != 0) { err = -5; break; }
                ret = mbedtls_ssl_read(&ssl, (unsigned char *)https_buf + total, rd_want);
                if (ret > 0) {
                    rd_deadline = clock_ms() + 30000;
                    total += (uint32_t)ret;

                    if (hdr_end < 0) {
                        for (uint32_t i = 0; i + 3 < total; i++) {
                            if (https_buf[i] == '\r' && https_buf[i + 1] == '\n' &&
                                https_buf[i + 2] == '\r' && https_buf[i + 3] == '\n') {
                                hdr_end = (int)(i + 4); hdr_len = (int)i;
                                break;
                            }
                        }
                        if (hdr_end > 0) {
                            if (total >= 12 && https_buf[8] == ' ')
                                status = (https_buf[9] - '0') * 100 +
                                         (https_buf[10] - '0') * 10 + (https_buf[11] - '0');
                            char hv[24];
                            if (raw_header_value(https_buf, (uint32_t)hdr_len,
                                                 "Content-Length", hv, sizeof(hv))) {
                                uint32_t v = 0;
                                for (int i = 0; hv[i] >= '0' && hv[i] <= '9'; i++)
                                    v = v * 10u + (uint32_t)(hv[i] - '0');
                                has_cl = 1; content_len = v;
                            }
                            chunked = ci_contains_n(https_buf, (uint32_t)hdr_len, "chunked");
                            serial_printf("[hs] status=%d clen=%d chunked=%d\n",
                                          status, has_cl ? (int)content_len : -1, chunked);
                            if (status >= 300 && status < 400) {
                                raw_header_value(https_buf, (uint32_t)hdr_len,
                                                 "Location", loc, sizeof(loc));
                                break;             /* govde gerekmez */
                            }
                            ck_absorb(https_buf, (uint32_t)hdr_len, host, 1);
                            if (chunked || status < 200 || status >= 300) { err = -3; break; }
                            body_at = (uint32_t)hdr_end;
                            body_live = 1;
                        }
                    }
                    if (body_live) {
                        uint32_t avail = total - body_at;
                        uint32_t want = 0;
                        if (has_cl) {
                            uint64_t remain = (uint64_t)content_len - delivered;
                            if (avail > remain) avail = (uint32_t)remain;
                            if (avail && (avail >= STREAM_HIWATER ||
                                          (uint64_t)avail >= remain))
                                want = avail;      /* bitise yakinse hemen bosalt */
                        } else if (avail >= STREAM_HIWATER) {
                            want = avail;
                        }
                        if (want) {
                            if (sink(ctx, (const uint8_t *)https_buf + body_at, want) != 0) {
                                err = -4; break;
                            }
                            delivered += want;
                            uint32_t rest = total - body_at - want;
                            for (uint32_t i = 0; i < rest; i++)
                                https_buf[i] = https_buf[body_at + want + i];
                            total = rest; body_at = 0;
                        }
                        if (has_cl && delivered >= content_len) { done = 1; break; }
                    }
                    continue;
                }
                if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE ||
                    ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                    if ((int64_t)(clock_ms() - rd_deadline) >= 0) { ret = -101; break; }
                    continue;
                }
                if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
                    /* BIO'nun 6 sn'lik ic beklemesi: hizli akista anlik
                     * duraklama baglanti kopuk demek degil; dis bekleme
                     * siniri (30 sn) dolana kadar dinlenmeye devam et. */
                    if ((int64_t)(clock_ms() - rd_deadline) >= 0) { ret = -101; break; }
                    continue;
                }
                serial_printf("[hs] read son ret=%d total=%u deliv=%u\n",
                              ret, total, (unsigned)delivered);
                break;                              /* EOF / close */
            }
            if (!done && !err && status >= 200 && status < 300) {
                if (body_live && total > body_at) {  /* sonsuz akis: baglanti kapandi */
                    uint32_t avail = total - body_at;
                    if (has_cl && (uint64_t)(delivered + avail) > content_len)
                        avail = (uint32_t)((uint64_t)content_len - delivered);
                    if (avail) {
                        if (sink(ctx, (const uint8_t *)https_buf + body_at, avail) != 0)
                            err = -4;
                        else
                            delivered += avail;
                    }
                }
                if (!err && has_cl && delivered < content_len) err = -6;
            }
        } else if (!err) err = -1;

        int redirected = (status >= 300 && status < 400 && loc[0]);
        mbedtls_ssl_close_notify(&ssl);
        mbedtls_ssl_free(&ssl);
        tcp_close(conn);

        if (err) { s_last_err = err; serial_printf("[hs] err=%d deliv=%u\n", err, (unsigned)delivered); return err; }
        if (redirected) {
            char nxt[1024];
            resolve_location(cur, loc, nxt, sizeof(nxt));
            str_copy_n(cur, nxt, sizeof(cur));
            continue;
        }
        str_copy_n(s_last_url, cur, sizeof(s_last_url));
        serial_printf("[hs] tamam deliv=%u\n", (unsigned)delivered);
        return (int)delivered;
    }
    return -7;                                      /* yonlendirme limiti */
}

/* ================================================================== */
/* RFC 6455 WebSocket istemcisi (ws:// ve wss://)                     */
/* ================================================================== */
#define WS_MAX_SLOTS 4
typedef struct {
    int used;
    int tls;
    int conn;
    int state;      /* 0=kapali, 1=acik */
    mbedtls_ssl_context ssl;
    uint32_t rng;
} ws_slot_t;

static ws_slot_t s_ws[WS_MAX_SLOTS];

static int ws_bio_recv_nb(void *ctx, unsigned char *buf, size_t len) {
    int conn = *(int *)ctx;
    if (len == 0) return 0;
    if (len > 4096) len = 4096;
    int n = tcp_receive(conn, (uint8_t *)buf, (uint16_t)len);
    if (n > 0) return n;
    int st = tcp_state(conn);
    if (n < 0 || st == TCP_STATE_CLOSED || st == TCP_STATE_TIME_WAIT || st == TCP_STATE_CLOSE_WAIT)
        return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    return MBEDTLS_ERR_SSL_WANT_READ;
}

static int ws_write_all(ws_slot_t *ws, const uint8_t *buf, uint32_t len) {
    uint32_t off = 0;
    uint64_t dl = clock_ms() + 10000;
    while (off < len) {
        int r = ws->tls
            ? mbedtls_ssl_write(&ws->ssl, buf + off, len - off)
            : tcp_send(ws->conn, buf + off, (uint16_t)((len - off) > 1400 ? 1400 : (len - off)));
        if (r > 0) { off += (uint32_t)r; continue; }
        if (r == 0 || r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if ((int64_t)(clock_ms() - dl) >= 0) return -1;
            sched_sleep_ms(1);
            continue;
        }
        return -1;
    }
    return 0;
}

static int ws_read_raw(ws_slot_t *ws, uint8_t *buf, uint32_t len, int blocking_ms) {
    uint64_t dl = clock_ms() + (uint64_t)(blocking_ms > 0 ? blocking_ms : 0);
    for (;;) {
        int r = ws->tls
            ? mbedtls_ssl_read(&ws->ssl, buf, len)
            : tcp_receive(ws->conn, buf, (uint16_t)(len > 4096 ? 4096 : len));
        if (r > 0) return r;
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || (!ws->tls && r == 0)) {
            if (blocking_ms <= 0 || (int64_t)(clock_ms() - dl) >= 0) return 0;
            sched_sleep_ms(1);
            continue;
        }
        ws->state = 0;
        return -1;
    }
}

int https_ws_open(const char *url) {
    if (!url || !url[0]) return -1;
    int tls = 0;
    const char *p = url;
    if (ci_starts_with(p, "wss://")) { tls = 1; p += 6; }
    else if (ci_starts_with(p, "ws://")) { tls = 0; p += 5; }
    else return -1;

    char host[128]; int hl = 0;
    while (*p && *p != '/' && *p != ':' && hl < 127) host[hl++] = *p++;
    host[hl] = 0;
    if (hl == 0) return -1;
    uint16_t port = tls ? 443 : 80;
    if (*p == ':') {
        p++;
        uint32_t pv = 0;
        while (*p >= '0' && *p <= '9') { pv = pv * 10u + (uint32_t)(*p - '0'); p++; }
        if (pv > 0 && pv < 65536u) port = (uint16_t)pv;
    }
    const char *path = (*p == '/') ? p : "/";

    if (tls && !s_inited) https_init();
    if (tls && !s_inited) return -1;
    if (tls && !s_disk_ca_loaded) https_try_load_disk_ca();

    int id = -1;
    for (int i = 0; i < WS_MAX_SLOTS; i++) if (!s_ws[i].used) { id = i; break; }
    if (id < 0) return -1;

    uint8_t ip[4]; dns_result_t res[DNS_RESULT_MAX]; int dn = 0;
    if (!dns_resolve(host, res, &dn) || dn <= 0) return -1;
    for (int i = 0; i < 4; i++) ip[i] = res[0].ip[i];

    int conn = tcp_connect(ip, port);
    if (conn < 0) return -1;

    ws_slot_t *ws = &s_ws[id];
    ws->used = 1; ws->tls = tls; ws->conn = conn; ws->state = 0;
    ws->rng = (uint32_t)(clock_ms() ^ 0xA5C3917Du);

    if (tls) {
        mbedtls_ssl_init(&ws->ssl);
        if (mbedtls_ssl_setup(&ws->ssl, &s_conf) != 0) {
            mbedtls_ssl_free(&ws->ssl); tcp_close(conn); ws->used = 0; return -1;
        }
        mbedtls_ssl_set_hostname(&ws->ssl, host);
        mbedtls_ssl_set_bio(&ws->ssl, &ws->conn, tls_bio_send, tls_bio_recv, NULL);
        uint64_t hs_dl = clock_ms() + 15000;
        int ret = 0;
        for (;;) {
            ret = mbedtls_ssl_handshake(&ws->ssl);
            if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                if ((int64_t)(clock_ms() - hs_dl) >= 0) { ret = -1; break; }
                continue;
            }
            break;
        }
        if (ret != 0) { mbedtls_ssl_free(&ws->ssl); tcp_close(conn); ws->used = 0; return -1; }
    }

    char req[1536]; uint32_t r = 0;
    const char *s1 = "GET "; while (*s1) req[r++] = *s1++;
    for (int i = 0; path[i] && r < 512; i++) req[r++] = path[i];
    const char *s2 = " HTTP/1.1\r\nHost: "; while (*s2) req[r++] = *s2++;
    for (int i = 0; host[i] && r < 680; i++) req[r++] = host[i];
    char ck[512];
    if (ck_build(host, tls, ck, sizeof(ck)) > 0) {
        const char *ch = "\r\nCookie: "; while (*ch) req[r++] = *ch++;
        for (int i = 0; ck[i] && r < 1150; i++) req[r++] = ck[i];
    }
    const char *s3 =
        "\r\nUpgrade: websocket"
        "\r\nConnection: Upgrade"
        "\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ=="
        "\r\nSec-WebSocket-Version: 13\r\n\r\n";
    while (*s3 && r < sizeof(req) - 1) req[r++] = *s3++;

    if (ws_write_all(ws, (const uint8_t *)req, r) != 0) { https_ws_close(id); return -1; }

    /* Switch TLS BIO to non-blocking for frame polling after handshake */
    if (tls) mbedtls_ssl_set_bio(&ws->ssl, &ws->conn, tls_bio_send, ws_bio_recv_nb, NULL);

    char hbuf[1024]; uint32_t hn = 0;
    uint64_t hdl = clock_ms() + 8000;
    int got_hdr = 0;
    while (hn + 1 < sizeof(hbuf) && (int64_t)(clock_ms() - hdl) < 0) {
        int n = ws_read_raw(ws, (uint8_t *)hbuf + hn, 1, 50);
        if (n < 0) break;
        if (n == 0) continue;
        hn += (uint32_t)n;
        if (hn >= 4 && hbuf[hn - 4] == '\r' && hbuf[hn - 3] == '\n' &&
            hbuf[hn - 2] == '\r' && hbuf[hn - 1] == '\n') { got_hdr = 1; break; }
    }
    hbuf[hn] = 0;
    if (!got_hdr || !ci_contains_n(hbuf, hn, "101")) { https_ws_close(id); return -1; }
    ws->state = 1;
    return id;
}

int https_ws_send(int id, const void *data, uint32_t len, int is_binary) {
    if (id < 0 || id >= WS_MAX_SLOTS || !s_ws[id].used || s_ws[id].state != 1) return -1;
    ws_slot_t *ws = &s_ws[id];
    uint8_t hdr[14]; uint32_t hl = 0;
    hdr[hl++] = (uint8_t)(0x80u | (is_binary ? 0x02u : 0x01u));
    if (len < 126u) {
        hdr[hl++] = (uint8_t)(0x80u | len);
    } else if (len < 65536u) {
        hdr[hl++] = (uint8_t)(0x80u | 126u);
        hdr[hl++] = (uint8_t)((len >> 8) & 0xFFu);
        hdr[hl++] = (uint8_t)(len & 0xFFu);
    } else {
        hdr[hl++] = (uint8_t)(0x80u | 127u);
        for (int i = 7; i >= 0; i--) hdr[hl++] = (i < 4) ? (uint8_t)((len >> (i * 8)) & 0xFFu) : 0;
    }
    ws->rng = ws->rng * 1664525u + 1013904223u;
    uint8_t mask[4] = {
        (uint8_t)(ws->rng >> 24), (uint8_t)(ws->rng >> 16),
        (uint8_t)(ws->rng >> 8),  (uint8_t)(ws->rng)
    };
    for (int i = 0; i < 4; i++) hdr[hl++] = mask[i];
    if (ws_write_all(ws, hdr, hl) != 0) { ws->state = 0; return -1; }

    if (len > 0 && data) {
        const uint8_t *src = (const uint8_t *)data;
        uint8_t chunk[512];
        uint32_t off = 0;
        while (off < len) {
            uint32_t n = (len - off) > sizeof(chunk) ? (uint32_t)sizeof(chunk) : (len - off);
            for (uint32_t i = 0; i < n; i++) chunk[i] = src[off + i] ^ mask[(off + i) & 3u];
            if (ws_write_all(ws, chunk, n) != 0) { ws->state = 0; return -1; }
            off += n;
        }
    }
    return 0;
}

int https_ws_recv(int id, void *buf, uint32_t cap, int *is_binary_out) {
    if (id < 0 || id >= WS_MAX_SLOTS || !s_ws[id].used || s_ws[id].state != 1) return -1;
    ws_slot_t *ws = &s_ws[id];
    uint8_t h2[2];
    int r = ws_read_raw(ws, h2, 1, 0);
    if (r <= 0) return r; /* 0 = no frame waiting, -1 = closed */
    if (ws_read_raw(ws, h2 + 1, 1, 200) <= 0) { ws->state = 0; return -1; }

    uint8_t op = h2[0] & 0x0Fu;
    int masked = (h2[1] & 0x80u) ? 1 : 0;
    uint64_t plen = h2[1] & 0x7Fu;
    if (plen == 126u) {
        uint8_t b[2];
        if (ws_read_raw(ws, b, 2, 200) < 2) { ws->state = 0; return -1; }
        plen = ((uint64_t)b[0] << 8) | b[1];
    } else if (plen == 127u) {
        uint8_t b[8];
        if (ws_read_raw(ws, b, 8, 200) < 8) { ws->state = 0; return -1; }
        plen = 0;
        for (int i = 0; i < 8; i++) plen = (plen << 8) | b[i];
    }
    uint8_t mask[4] = {0,0,0,0};
    if (masked && ws_read_raw(ws, mask, 4, 200) < 4) { ws->state = 0; return -1; }

    uint8_t *dst = (uint8_t *)buf;
    uint32_t got = 0;
    uint64_t rem = plen;
    while (rem > 0) {
        uint8_t tmp[512];
        uint32_t want = rem > sizeof(tmp) ? (uint32_t)sizeof(tmp) : (uint32_t)rem;
        int n = ws_read_raw(ws, tmp, want, 1000);
        if (n <= 0) { ws->state = 0; return -1; }
        for (int i = 0; i < n; i++) {
            uint8_t b = masked ? (uint8_t)(tmp[i] ^ mask[(plen - rem + (uint64_t)i) & 3u]) : tmp[i];
            if (dst && got < cap) dst[got++] = b;
        }
        rem -= (uint64_t)n;
    }

    if (op == 0x08u) { ws->state = 0; return -1; } /* CLOSE */
    if (op == 0x09u) {
        /* PING -> reply PONG (0x0A) */
        uint8_t ph[6] = { 0x8Au, 0x80u, 0, 0, 0, 0 };
        ws_write_all(ws, ph, 6);
        return 0;
    }
    if (op == 0x0Au) return 0; /* PONG */
    if (is_binary_out) *is_binary_out = (op == 0x02u) ? 1 : 0;
    return (int)got;
}

int https_ws_state(int id) {
    if (id < 0 || id >= WS_MAX_SLOTS || !s_ws[id].used) return 0;
    return s_ws[id].state;
}

void https_ws_close(int id) {
    if (id < 0 || id >= WS_MAX_SLOTS || !s_ws[id].used) return;
    ws_slot_t *ws = &s_ws[id];
    if (ws->state == 1) {
        uint8_t cf[6] = { 0x88u, 0x80u, 0, 0, 0, 0 };
        ws_write_all(ws, cf, 6);
    }
    if (ws->tls) {
        mbedtls_ssl_close_notify(&ws->ssl);
        mbedtls_ssl_free(&ws->ssl);
    }
    tcp_close(ws->conn);
    ws->used = 0; ws->state = 0; ws->conn = -1;
}
