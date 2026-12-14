/**
 * .wlf (libWolf) uygulama yukleyicisi ve dosya islemleri — 0.7
 *
 * Iki tur desteklenir:
 *   WLF_KIND_NATIVE : x86-64 makine kodu; libWolf'a linklenmistir ve isletim
 *                     sistemi sembolune ihtiyac duymaz. `wolf_main(api)`
 *                     cagrilir.
 *   WLF_KIND_SCRIPT : (isim tarihsel) gomulu Wolf bytecode. Isletim sistemi
 *                     icindeki `wf build` bu turu uretir; VM calistirir.
 *                     API ayni libWolf'tur, uygulama yine C ile yazilir.
 *
 * Kayit: .wlf dosyalari C:/apps altindan taranir ve DPK'larla ayni uygulama
 * siciline (dyn_app_t) eklenir; boylece baslat menusu, gorev cubugu, masaustu
 * simgeleri ve `apps` komutu otomatik olarak gorur.
 */
#include "dsk.h"


/* ---- Seri tanilama (COM1 / console) ----
 * .wlf kurulum/calistirma sonuclari seri porta yazilir; boylece sorun
 * gorsel okumaya gerek kalmadan teshis edilebilir. Kisa ve seyrektir. */
#ifdef __x86_64__
static inline void wlf_outb(uint16_t port, uint8_t v) {
    __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(port));
}
static inline uint8_t wlf_inb(uint16_t port) {
    uint8_t v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(port)); return v;
}
static void wlf_puts(const char *s) {
    for (; s && *s; s++) {
        while (!(wlf_inb(0x3FD) & 0x20)) { }
        wlf_outb(0x3F8, (uint8_t)*s);
    }
}
#else
static void wlf_puts(const char *s) {
    if (g_asi && g_asi->console && g_asi->console->puts && s)
        g_asi->console->puts(s);
}
#endif
static void wlf_puti(int v) {
    char b[12]; int n = 0;
    if (v < 0) { wlf_puts("-"); v = -v; }
    if (!v) b[n++] = '0';
    while (v && n < 12) { b[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) {
        char ch[2] = { b[--n], 0 };
        wlf_puts(ch);
    }
}
/* Terminalden gelen ham komutu seri porta yazar (teshis). */
void wlf_diag(const char *tag, const char *s) {
    wlf_puts("[wlf] ");
    wlf_puts(tag ? tag : "?");
    wlf_puts(" '");
    wlf_puts(s ? s : "");
    wlf_puts("'\n");
}

#define WLF_DBG(tag, name, rc) do { \
    wlf_puts("[wlf] " tag " "); wlf_puts(name ? name : "?"); \
    wlf_puts(" rc="); wlf_puti(rc); wlf_puts("\n"); } while (0)

/* Paket okuma tamponu: 0.8'de sabit boyutlu dev tampon kalkti; paketler
 * dosya boyutu kadar dinamik okunur (wlf_pkg_read). Buradaki 256 KB'lik
 * alan yalniz stat/alism düserse kullanilan yedek; .bss'i tavan boyutuyla
 * sismiyor. */
static uint8_t s_wlf_buf[256u * 1024u];

/* Paketi tamamina okur: dosya boyutu kadar yer ayirir. own=1 ise tamponu
 * cagiran birakir. Stat alinamazsa ya da yer yoksa yedek tampona duser;
 * buyuk paket bu durumda kisitli okunur ve dogrulamadan doner. */
static int wlf_pkg_read(const char *path, uint8_t **out, uint32_t *out_len,
                        int *own) {
    uint32_t sz = 0;
    if (g_asi && g_asi->fs && g_asi->fs->stat) {
        asi_stat_t st;
        if (g_asi->fs->stat(path, &st) == 0) sz = st.size;
    }
    if (sz > WLF_MAX_PACKAGE) return -2;   /* uint32 offset tavani asiliyor */
    if (sz && g_asi->mem && g_asi->mem->alloc) {
        uint8_t *buf = (uint8_t *)g_asi->mem->alloc(sz);
        if (buf) {
            uint32_t len = 0;
            if (afs_read_at(path, buf, sz, &len) != 0 || len == 0) {
                g_asi->mem->free(buf);
                return -1;
            }
            *out = buf; *out_len = len; *own = 1;
            return 0;
        }
    }
    uint32_t len = 0;
    if (afs_read_at(path, s_wlf_buf, (uint32_t)sizeof(s_wlf_buf), &len) != 0)
        return -1;
    *out = s_wlf_buf; *out_len = len; *own = 0;
    return 0;
}

/* VM giris noktasi (wlf_vm.c) */
int wlf_vm_run(const uint8_t *code, uint32_t len, lv_obj_t *body, asi_t *asi);

/* ------------------------------------------------------------------ */
/* Meta blogu ("WLFM")                                                 */
/* ------------------------------------------------------------------ */

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Meta blogunun uzunlugunu dondurur (blok yoksa 0). Bozuksa -1.
 * Blok = "WLFM" + u16 len + len bayt key=value. */
static int32_t wlf_meta_len(const uint8_t *buf, uint32_t size) {
    if (!buf || size < WLF_HEADER_SIZE + WLF_META_HDR) return 0;
    if (rd32(buf + WLF_HEADER_SIZE) != WLF_META_MAGIC) return 0;
    uint32_t n = rd16(buf + WLF_HEADER_SIZE + 4);
    if ((uint64_t)WLF_HEADER_SIZE + WLF_META_HDR + n > size) return -1;
    return (int32_t)n;
}

/* Ikonun dosya icindeki offseti (meta blogu varsa atlanir). */
static uint32_t wlf_icon_off(const uint8_t *buf, uint32_t size) {
    int32_t m = wlf_meta_len(buf, size);
    if (m <= 0) return WLF_HEADER_SIZE;
    return WLF_HEADER_SIZE + WLF_META_HDR + (uint32_t)m;
}

static int wlf_meta_uint(const char *s, int n, unsigned dflt, unsigned *out) {
    unsigned v = 0;
    int any = 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') { v = v * 10 + (unsigned)(c - '0'); any = 1; }
        else if (c != ' ') break;
    }
    *out = any ? v : dflt;
    return any;
}

int wlf_meta_read(const uint8_t *buf, uint32_t size, wlf_meta_t *out) {
    if (!out) return -1;
    for (unsigned i = 0; i < sizeof(*out); i++) ((uint8_t *)out)[i] = 0;
    out->role = WLF_ROLE_UI;
    if (!buf || size < WLF_HEADER_SIZE) return -1;

    int32_t mlen = wlf_meta_len(buf, size);
    if (mlen < 0) return -1;
    if (mlen == 0) return 0;

    const uint8_t *m = buf + WLF_HEADER_SIZE + WLF_META_HDR;
    uint32_t i = 0;
    while (i < (uint32_t)mlen) {
        uint32_t ls = i;
        while (i < (uint32_t)mlen && m[i] != '\n' && m[i] != '\r') i++;
        uint32_t le = i;
        while (i < (uint32_t)mlen && (m[i] == '\n' || m[i] == '\r')) i++;
        if (le <= ls) continue;
        uint32_t eq = ls;
        while (eq < le && m[eq] != '=') eq++;
        if (eq >= le) continue;
        const char *k = (const char *)m + ls;
        int klen = (int)(eq - ls);
        const char *v = (const char *)m + eq + 1;
        int vlen = (int)(le - eq - 1);

        if (klen == 4 && k[0] == 'r' && k[1] == 'o' && k[2] == 'l' && k[3] == 'e') {
            unsigned r = 0;
            if (wlf_meta_uint(v, vlen, WLF_ROLE_UI, &r)) {
                if (r > WLF_ROLE_RUNTIME) r = WLF_ROLE_UI;
                out->role = (uint16_t)r;
            } else if (vlen == 3 && v[0] == 'c' && v[1] == 'l' && v[2] == 'i') {
                out->role = WLF_ROLE_CLI;
            } else if (vlen == 2 && v[0] == 'u' && v[1] == 'i') {
                out->role = WLF_ROLE_UI;
            } else if (vlen >= 3 && v[0] == 'r' && v[1] == 'u' && v[2] == 'n') {
                out->role = WLF_ROLE_RUNTIME;
            }
        } else if (klen == 7 && k[0] == 'h' && k[1] == 'a' && k[2] == 'n' &&
                   k[3] == 'd' && k[4] == 'l' && k[5] == 'e' && k[6] == 's') {
            int n = vlen < (int)sizeof(out->handles) - 1 ? vlen : (int)sizeof(out->handles) - 1;
            for (int j = 0; j < n; j++) out->handles[j] = v[j];
            out->handles[n] = 0;
        } else if (klen == 5 && k[0] == 'e' && k[1] == 'n' && k[2] == 't' &&
                   k[3] == 'r' && k[4] == 'y') {
            int n = vlen < (int)sizeof(out->entry) - 1 ? vlen : (int)sizeof(out->entry) - 1;
            for (int j = 0; j < n; j++) out->entry[j] = v[j];
            out->entry[n] = 0;
        } else if (klen == 8 && k[0] == 't' && k[1] == 'e' && k[2] == 'r' &&
                   k[3] == 'm' && k[4] == 'i' && k[5] == 'n' && k[6] == 'a' && k[7] == 'l') {
            unsigned t = 0;
            if (wlf_meta_uint(v, vlen, 0, &t) && t) out->flags |= WLF_META_TERMINAL;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Ad / dogrulama                                                      */
/* ------------------------------------------------------------------ */

int wlf_is_package_name(const char *nm) {
    int n = slen2(nm);
    if (n < 5) return 0;
    return nm[n - 4] == '.' && nm[n - 3] == 'w' && nm[n - 2] == 'l' &&
           nm[n - 1] == 'f';
}

static int wlf_name_ok(const char *s, int max) {
    int n = 0;
    for (; s[n]; n++) {
        char c = s[n];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) return 0;
    }
    return n > 0 && n < max;
}

int wlf_validate(const uint8_t *buf, uint32_t size, const wlf_header_t **out) {
    if (!buf || size < WLF_HEADER_SIZE) return -1;
    /* 0.7: imza zorunlu.      */
    if (sig_verify_pkg(buf, size) != 0) return -13;
    uint32_t body = sig_body_len(buf, size);
    const wlf_header_t *h = (const wlf_header_t *)buf;
    if (h->magic != WLF_MAGIC) return -1;
    if (h->version != WLF_VERSION) return -2;
    if (h->kind != WLF_KIND_NATIVE && h->kind != WLF_KIND_SCRIPT) return -3;
    if (h->role > WLF_ROLE_RUNTIME) return -3;
    if (!wlf_name_ok(h->name, WLF_NAME_LEN)) return -4;
    if (h->payload_len == 0) return -5;
    if (h->payload_off < WLF_HEADER_SIZE) return -6;
    if ((uint64_t)h->payload_off + h->payload_len > body) return -7;
    /* 0.7: meta blogu bozuksa ya da ikon/payload ust uste binerse reddet. */
    if (wlf_meta_len(buf, size) < 0) return -14;
    uint32_t icon_off = wlf_icon_off(buf, size);
    if ((uint64_t)icon_off + h->icon_len > body) return -8;
    if (h->payload_off < icon_off + h->icon_len) return -8;
    if (h->flags & WLF_FLAG_RING3_ELF) {
        if (h->payload_len < 64u) return -5;
        const uint8_t *pl_hdr = buf + h->payload_off;
        if (pl_hdr[0] != 0x7Fu || pl_hdr[1] != 'E' ||
            pl_hdr[2] != 'L'  || pl_hdr[3] != 'F' || pl_hdr[4] != 2u) return -11;
        uint16_t e_machine = rd16(pl_hdr + 18);
        if (e_machine != ARCTIAN_ELF_MACHINE) {
            WLF_DBG("arch-uyumsuz", h->name, (int)e_machine);
            return -15;
        }
    } else if (h->kind == WLF_KIND_NATIVE) {
        if (h->load_addr < WLF_BASE) return -9;
        if ((uint64_t)h->load_addr + h->image_size + h->bss_size >
            (uint64_t)WLF_BASE + WLF_MAX) return -10;
        if (h->entry_off >= h->image_size) return -11;
    }
    /* checksum: ikon + payload */
    const uint8_t *ikon = buf + icon_off;
    uint32_t s = 0x12345678u;
    for (uint32_t i = 0; i < h->icon_len; i++) s = (s << 1) ^ (s >> 31) ^ ikon[i];
    const uint8_t *pl = buf + h->payload_off;
    for (uint32_t i = 0; i < h->payload_len; i++) s = (s << 1) ^ (s >> 31) ^ pl[i];
    if (s != h->checksum) return -12;
    if (out) *out = h;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Sicile aktarma                                                      */
/* ------------------------------------------------------------------ */

void wlf_apply_package(dyn_app_t *d, const uint8_t *buf, uint32_t size,
                       const wlf_header_t *h) {
    (void)size;
    d->kind = (h->flags & WLF_FLAG_RING3_ELF) ? 3
              : ((h->kind == WLF_KIND_NATIVE) ? 1 : 2);
    d->load_addr = h->load_addr;
    d->image_size = h->image_size;
    d->bss_size = h->bss_size;
    d->entry_off = h->entry_off;
    d->flags = h->flags;
    d->win_w = h->win_w > 0 ? h->win_w : 560;
    d->win_h = h->win_h > 0 ? h->win_h : 400;

    /* 0.7: rol + meta. Meta yoksa header.role gecerli (eski paket = UI). */
    wlf_meta_t m;
    int has_meta = 0;
    if (wlf_meta_len(buf, size) > 0) {
        has_meta = (wlf_meta_read(buf, size, &m) == 0);
    }
    if (!has_meta) {
        for (unsigned i = 0; i < sizeof(m); i++) ((uint8_t *)&m)[i] = 0;
    }
    d->role = has_meta ? m.role : h->role;
    if (d->role > WLF_ROLE_RUNTIME) d->role = WLF_ROLE_UI;
    bin_copy(d->handles, sizeof(d->handles), m.handles);
    bin_copy(d->entry_name, sizeof(d->entry_name), m.entry);
    d->terminal = (m.flags & WLF_META_TERMINAL) ? 1 : 0;

    /* Izinler: .wlf bayraklari -> CAP_*. Fail-closed: yetki her zaman
     * bayraklardan turertilir; manifest'in caps alani yalniz UI susudur.
     * Eskiden flags==0 paket CAP_ALL aliyordu, yani "bayragsiz" demek
     * "tum yetkiler" demekti; paket sahibinin unutmasi buyuk yetki veriyordu.
     * flags==0 artik en gerilemeli varsayilanla (yalniz kendi verisi) calisir. */
    uint32_t p = 0;
    if (h->flags & WLF_FLAG_FS)   p |= CAP_FS;
    if (h->flags & WLF_FLAG_NET)  p |= CAP_NET;
    if (h->flags & WLF_FLAG_EXEC) p |= CAP_DEV;   /* calistirma/uygulama acma */
    if (p == 0) p = CAP_FS;   /* en azindan kendi verisi */
    d->perms = p;
    if (h->icon_len) {
        const uint8_t *icon = buf + wlf_icon_off(buf, size);
        if (h->icon_len >= 8 && icon[0] == 0x89 && icon[1] == 'P' &&
            icon[2] == 'N' && icon[3] == 'G') {
            unsigned char *ic = icon_dup_bin(icon, h->icon_len);
            if (ic) { d->icon_png = ic; d->icon_png_len = h->icon_len; d->icon_svg = 0; }
        } else {
            char *ic = icon_dup(icon, h->icon_len);
            if (ic) { d->icon_svg = ic; d->icon_png = 0; d->icon_png_len = 0; }
        }
    }
}

int wlf_scan_one(const char *full_path) {
    uint8_t *buf = 0;
    uint32_t len = 0;
    int own = 0;
    if (wlf_pkg_read(full_path, &buf, &len, &own) != 0) return -1;
    const wlf_header_t *h = 0;
    int vv = wlf_validate(buf, len, &h);
    if (vv != 0) {
        WLF_DBG("scan-dogrula", full_path, vv);
        if (own) g_asi->mem->free(buf);
        return -1;
    }
    char id[WLF_NAME_LEN];
    bin_copy(id, sizeof(id), h->name);
    dyn_app_t *d = dyn_register(id);
    if (!d) { if (own) g_asi->mem->free(buf); return -1; }
    bin_copy(d->fname, sizeof(d->fname), full_path);
    if (h->title[0]) bin_copy(d->title, sizeof(d->title), h->title);
    if (h->category[0]) bin_copy(d->category, sizeof(d->category), h->category);
    if (h->ver[0]) bin_copy(d->version, sizeof(d->version), h->ver);
    if (h->author[0]) bin_copy(d->publisher, sizeof(d->publisher), h->author);
    wlf_apply_package(d, buf, len, h);
    WLF_DBG("scan-ok", id, 0);
    if (own) g_asi->mem->free(buf);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Calistirma                                                          */
/* ------------------------------------------------------------------ */

/* Native calistirma.
 * B2: masaustu bir .wlf imajini artik cekirdegin izole yurutucusune verir
 * (ayri CR3 + ring 3). Geriye uyum: g_asi->wlf bagli degilse (eski cekirdek)
 * eski, ayni adres alaninda calisan yol kullanilir. */
static int wlf_run_native(dyn_app_t *d, const uint8_t *image, uint32_t size,
                          lv_obj_t *body, asi_t *asi) {
    (void)asi;
    if (g_asi && g_asi->wlf && g_asi->wlf->run_image_body)
        return g_asi->wlf->run_image_body(image, size, body);
    if (g_asi && g_asi->wlf && g_asi->wlf->run_image)
        return g_asi->wlf->run_image(image, size);

    const wlf_header_t *h = (const wlf_header_t *)image;
    const uint8_t *payload = image + h->payload_off;
    uint32_t plen = h->payload_len;
    if (plen < d->image_size) return -1;
    uint8_t *dst = (uint8_t *)(uintptr_t)d->load_addr;
    for (uint32_t i = 0; i < d->image_size; i++) dst[i] = payload[i];
    if (d->bss_size) for (uint32_t i = 0; i < d->bss_size; i++) dst[d->image_size + i] = 0;

    wolf_api_t *api = wlf_api_get(body);
    if (!api) return -1;

    typedef int (*wolf_main_fn)(const wolf_api_t *);
    wolf_main_fn fn = (wolf_main_fn)(uintptr_t)(d->load_addr + d->entry_off);
    int rc = fn(api);
    return rc;
}

void wlf_run_entry(dyn_app_t *d, lv_obj_t *body, asi_t *asi) {
    if (!d) return;
    if (d->flags & WLF_FLAG_RING3_ELF) {
        if (g_asi && g_asi->posix && g_asi->posix->spawn_elf_path && d->fname[0]) {
            char *argv[2] = { d->fname, 0 };
            if (g_asi->posix->spawn_elf_path(d->fname, argv, 1) >= 0) return;
        }
        wlf_host_reset(body);
        wlf_host_error("Ring-3 ELF64 baslatilamadi");
        return;
    }
    wlf_host_reset(body);
    /* Madde 36: paket ortak s_wlf_buf'e degil kendi tamponuna okunur;
     * boylece calisma sirasinda baska bir tara/kur o tamponu ezemez.
     * VM kodu kendi kopyasini ayrica alir (wlf_vm.c); native icin
     * payload load_addr'e kopyalanir, tampon hemen birakilir. */
    uint8_t *buf = 0;
    uint32_t len = 0;
    int own = 0;
    if (wlf_pkg_read(d->fname, &buf, &len, &own) != 0) {
        wlf_host_error("Paket diskten okunamadi");
        return;
    }
    const wlf_header_t *h = 0;
    if (wlf_validate(buf, len, &h) != 0) {
        if (own) g_asi->mem->free(buf);
        wlf_host_error("Paket bozuk (dogrulama hatasi)");
        return;
    }
    const uint8_t *payload = buf + h->payload_off;
    if (h->kind == WLF_KIND_NATIVE) {
        int rc = wlf_run_native(d, buf, len, body, asi);
        if (own) g_asi->mem->free(buf);
        if (rc != 0) wlf_host_error("Uygulama hata kodu dondurdu");
    } else {
        int rc = wlf_vm_run(payload, h->payload_len, body, asi);
        if (own) g_asi->mem->free(buf);
        if (rc != 0) wlf_host_error("Wolf program hatasi");
    }
}

/* ------------------------------------------------------------------ */
/* Terminalde calistirma (rol = cli / runtime)                          */
/* ------------------------------------------------------------------ */

#ifdef __aarch64__
extern uint32_t arm64_el0_log_pos(void);
extern uint32_t arm64_el0_log_read_since(uint32_t start_pos, char *out, uint32_t cap);

static void wlf_emit_el0_log(uint32_t pos0, void (*puts)(const char *s)) {
    if (!puts) return;
    static char raw[4096];
    static char clean[4096];
    uint32_t n = arm64_el0_log_read_since(pos0, raw, (uint32_t)sizeof(raw));
    uint32_t o = 0;
    for (uint32_t i = 0; i < n && o + 1 < (uint32_t)sizeof(clean); i++) {
        if (raw[i] == '\033' && i + 1 < n && raw[i + 1] == '[') {
            i += 2;
            while (i < n && !(raw[i] >= '@' && raw[i] <= '~')) i++;
            continue;
        }
        clean[o++] = raw[i];
    }
    clean[o] = '\0';
    if (o > 0) puts(clean);
}
#endif

int wlf_run_cli(dyn_app_t *d, const char *arg, void (*puts)(const char *s)) {
    if (!d) return -1;
    if (d->flags & WLF_FLAG_RING3_ELF) {
        if (g_asi && g_asi->posix && g_asi->posix->spawn_elf_path && d->fname[0]) {
            char *argv[3] = { d->fname, (arg && arg[0]) ? (char *)arg : 0, 0 };
            int argc = (arg && arg[0]) ? 2 : 1;
#ifdef __aarch64__
            uint32_t pos0 = arm64_el0_log_pos();
#endif
            int rc = g_asi->posix->spawn_elf_path(d->fname, argv, argc);
#ifdef __aarch64__
            wlf_emit_el0_log(pos0, puts);
#endif
            return rc >= 0 ? 0 : -1;
        }
        if (puts) puts("Ring-3 ELF64 baslatici yok\n");
        return -1;
    }
    /* Madde 36: paylasilan s_wlf_buf yerine kendi tamponu (bkz.
     * wlf_run_entry aciklamasi). */
    uint8_t *buf = 0;
    uint32_t len = 0;
    int own = 0;
    if (wlf_pkg_read(d->fname, &buf, &len, &own) != 0) {
        if (puts) puts("Paket diskten okunamadi\n");
        return -1;
    }
    const wlf_header_t *h = 0;
    if (wlf_validate(buf, len, &h) != 0) {
        if (puts) puts("Paket bozuk (dogrulama hatasi)\n");
        if (own) g_asi->mem->free(buf);
        return -1;
    }
    /* Pencere yok: .wlf kendi kabi gorunmez bir kapsayiciya cizilir; metin
     * ciktisi terminale gider. Boylece UI cizmeyen backend uygulamalari da
     * ayni ikili bicimle calisir. */
    lv_obj_t *body = lv_obj_create(lv_screen_active());
    if (!body) { if (own) g_asi->mem->free(buf); return -1; }
    lv_obj_add_flag(body, LV_OBJ_FLAG_HIDDEN);
    wlf_host_set_sink(puts);
    wlf_host_set_arg(arg);
    wlf_host_reset(body);
    const uint8_t *payload = buf + h->payload_off;
    int rc;
    if (h->kind == WLF_KIND_NATIVE)
        rc = wlf_run_native(d, buf, len, body, g_asi);
    else
        rc = wlf_vm_run(payload, h->payload_len, body, g_asi);
    wlf_host_set_sink(0);
    wlf_host_set_arg(0);
    lv_obj_delete(body);        /* VM govde silinince kendi kopyasini birakir */
    if (own) g_asi->mem->free(buf);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Dosya islemleri                                                     */
/* ------------------------------------------------------------------ */

static int wlf_write_app(const char *name, const void *buf, uint32_t len) {
    if (!g_asi || !g_asi->fs || !g_asi->fs->create_in || !g_asi->fs->write) return -1;
    if (g_asi->fs->mkdir) g_asi->fs->mkdir("C:/apps");
    char fn[WLF_NAME_LEN + 8];
    int l = 0;
    for (int i = 0; name[i] && l < (int)sizeof(fn) - 5; i++) fn[l++] = name[i];
    fn[l] = '.'; fn[l + 1] = 'w'; fn[l + 2] = 'l'; fn[l + 3] = 'f'; fn[l + 4] = 0;
    void *h = g_asi->fs->create_in("C:/apps", fn, 0);
    if (!h) return -1;
    return g_asi->fs->write(h, buf, len);
}

/* Kurulan paketin sicildeki tam yolu: "C:/apps/<ad>.wlf". Madde 67:
 * wlf_install_file'daki eski kod uzantiyi eklemeyi unutuyordu, tarama o
 * yuzden hicbir sey bulamadan donuyordu; kurulu bir uygulamasi yeniden
 * kuruldugunda surum/icon bilgisi bayat kaliyordu. */
static void wlf_app_path(const char *name, char *out, int cap) {
    int l = 0;
    const char *pre = "C:/apps/";
    for (int i = 0; pre[i] && l < cap - 5; i++) out[l++] = pre[i];
    for (int i = 0; name[i] && l < cap - 5; i++) out[l++] = name[i];
    out[l++] = '.'; out[l++] = 'w'; out[l++] = 'l'; out[l++] = 'f'; out[l] = 0;
}

int wlf_install_file(const char *path, char *err, int cap) {
    if (!g_asi || !g_asi->fs) { bin_copy(err, cap, "Dosya sistemi yok"); return -1; }
    uint8_t *buf = 0;
    uint32_t len = 0;
    int own = 0;
    if (wlf_pkg_read(path, &buf, &len, &own) != 0) {
        bin_copy(err, cap, "Dosya okunamadi");
        return -1;
    }
    const wlf_header_t *h = 0;
    int v = wlf_validate(buf, len, &h);
    if (v != 0) {
        if (own) g_asi->mem->free(buf);
        bin_copy(err, cap, v == -15 ? "Paket mimarisi uyumsuz" : "Gecersiz .wlf (kod -1)");
        return -1;
    }
    if (wlf_write_app(h->name, buf, len) != 0) {
        if (own) g_asi->mem->free(buf);
        WLF_DBG("dosya-yaz", h->name, -1);
        bin_copy(err, cap, "C:/apps'a yazilamadi");
        return -1;
    }
    if (own) g_asi->mem->free(buf);
    WLF_DBG("dosya-kuruldu", h->name, 0);
    /* Sicile hemen ekle (yeniden baslatmadan gorunur). */
    dyn_app_t *ex = 0;
    int idx = dyn_find(h->name);
    if (idx >= 0) ex = &g_dyn[idx];
    if (!ex) wlf_scan_one(path);
    else {
        char full[96];
        wlf_app_path(h->name, full, (int)sizeof(full));
        wlf_scan_one(full);
    }
    return 0;
}

int wlf_install_url(const char *url, char *err, int cap) {
    if (!g_asi || !g_asi->net || !g_asi->net->download) {
        bin_copy(err, cap, "Ag servisi yok");
        return -1;
    }
    /* Boyutu once HEAD ile sor: buyuk paketlerde tamponu bastan dogru
     * boyutta ayirmak gerekiyor (sinir artik ~2GB; sabit tampon yok).
     * Sunucu boy vermezse eski davranis gibi 1 MB'lik tamponla denenir. */
    uint32_t want = 0;
    int probed = 0;
    if (g_asi->net->dl_size && g_asi->net->dl_size(url, &want) == 0 &&
        want > WLF_HEADER_SIZE && want <= WLF_MAX_PACKAGE)
        probed = 1;
    /* Pay: http_download basliklari da ayni tampona birikir, govde sonra
     * basa kaydirilir; slack baslik boyunu (ve fazlasini) kapsamisali. */
    uint32_t cap_buf = probed ? want + 2048u : 1024u * 1024u;
    if (cap_buf > WLF_MAX_PACKAGE) cap_buf = WLF_MAX_PACKAGE;
    uint8_t *buf = (uint8_t *)g_asi->mem->alloc(cap_buf);
    if (!buf) { bin_copy(err, cap, "Bellek yetersiz"); return -1; }

    uint32_t len = 0;
    int drc = g_asi->net->download(url, buf, cap_buf, &len);
    if (drc != 0 || len < WLF_HEADER_SIZE) {
        g_asi->mem->free(buf);
        bin_copy(err, cap, "Indirme basarisiz");
        return -1;
    }
    const wlf_header_t *h = 0;
    int v = wlf_validate(buf, len, &h);
    if (v != 0) {
        g_asi->mem->free(buf);
        WLF_DBG("url-dogrula", url, v);
        bin_copy(err, cap, v == -15 ? "Paket mimarisi uyumsuz" : "Indirilen dosya gecerli .wlf degil");
        return -1;
    }
    if (wlf_write_app(h->name, buf, len) != 0) {
        g_asi->mem->free(buf);
        WLF_DBG("url-yaz", h->name, -1);
        bin_copy(err, cap, "C:/apps'a yazilamadi");
        return -1;
    }
    g_asi->mem->free(buf);
    WLF_DBG("url-kuruldu", h->name, 0);
    char full[96];
    wlf_app_path(h->name, full, (int)sizeof(full));
    wlf_scan_one(full);
    return 0;
}

/* ---- 0.8: ad ile kurulum ("wf install safak") ----
 * Katalog, GitHub release'inde duran satir bazli bir beslemedir:
 *   # aciklama
 *   ad=url
 * (Veya DSF #duckstore-feed 1 bicimi: @app / id= / package=).
 * Yeni uygulama eklemek icin OS'te degisiklik gerekmez: kataloga satir ve
 * release'e asset eklemek yeter. Farkli sunucu/ayna isteyen C:/etc/store.cfg
 * (veya eski C:/etc/wfstore.txt) dosyasina URL'yi yazar. */
#define WLF_CATALOG_URL \
    "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/catalog.txt"

static int wlf_cfg_line(const char *path, char *out, int cap) {
    static char ov[320];
    uint32_t ol = 0;
    if (afs_read_at(path, ov, (int)sizeof(ov) - 1, &ol) != 0 || ol == 0) return -1;
    ov[ol] = 0;
    uint32_t i = 0;
    while (i < ol) {
        uint32_t s = i;
        while (i < ol && ov[i] != '\n' && ov[i] != '\r') i++;
        uint32_t e = i;
        while (i < ol && (ov[i] == '\n' || ov[i] == '\r')) i++;
        while (s < e && (ov[s] == ' ' || ov[s] == '\t')) s++;
        while (e > s && (ov[e - 1] == ' ' || ov[e - 1] == '\t')) e--;
        if (e <= s || ov[s] == '#') continue;
        ov[e] = 0;
        const char *val = ov + s;
        /* "catalog=..." veya "url=..." anahtari desteklenir */
        if (val[0] == 'c' && val[1] == 'a' && val[2] == 't' && val[3] == 'a' &&
            val[4] == 'l' && val[5] == 'o' && val[6] == 'g' && val[7] == '=')
            val += 8;
        else if (val[0] == 'u' && val[1] == 'r' && val[2] == 'l' && val[3] == '=')
            val += 4;
        while (*val == ' ' || *val == '\t') val++;
        if (val[0]) {
            bin_copy(out, cap, val);
            return 0;
        }
    }
    return -1;
}

static char wlf_ch_low(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int wlf_str_eq_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    int i = 0;
    for (; a[i] && b[i]; i++) {
        if (wlf_ch_low(a[i]) != wlf_ch_low(b[i])) return 0;
    }
    return a[i] == b[i];
}

static int wlf_key_is(const char *k, int klen, const char *want) {
    int i = 0;
    for (; want[i]; i++) {
        if (i >= klen) return 0;
        if (wlf_ch_low(k[i]) != want[i]) return 0;
    }
    return i == klen;
}

static int wlf_has_ci(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return 1;
    if (!hay) return 0;
    for (; *hay; hay++) {
        const char *h = hay, *n = needle;
        while (*h && *n && wlf_ch_low(*h) == wlf_ch_low(*n)) { h++; n++; }
        if (!*n) return 1;
    }
    return 0;
}

#if defined(__aarch64__)
static int wlf_ends_ci(const char *s, const char *sfx) {
    int sl = slen2(s), xl = slen2(sfx);
    if (sl < xl) return 0;
    return wlf_str_eq_ci(s + (sl - xl), sfx);
}
#endif

static int wlf_hex_nib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void wlf_pct_dec(char *dst, int cap, const char *src, int len) {
    int o = 0;
    for (int i = 0; i < len && o < cap - 1; i++) {
        char c = src[i];
        if (c == '%' && i + 2 < len) {
            int hi = wlf_hex_nib(src[i + 1]), lo = wlf_hex_nib(src[i + 2]);
            if (hi >= 0 && lo >= 0) { dst[o++] = (char)((hi << 4) | lo); i += 2; continue; }
        }
        dst[o++] = c;
    }
    dst[o] = 0;
}

static void wlf_str_cat(char *dst, int cap, const char *src) {
    int i = slen2(dst), j = 0;
    if (cap <= 0 || !src) return;
    for (; src[j] && i < cap - 1; i++, j++) dst[i] = src[j];
    dst[i] = 0;
}

static int wlf_arch_ok(const char *arch) {
    if (!arch || !arch[0]) return 1;
    if (wlf_str_eq_ci(arch, "any")) return 1;
    if (wlf_str_eq_ci(arch, ARCTIAN_ARCH_NAME)) return 1;
#if defined(__aarch64__)
    if (wlf_str_eq_ci(arch, "arm64")) return 1;
#else
    if (wlf_str_eq_ci(arch, "amd64")) return 1;
#endif
    return 0;
}

static void wlf_cat_base_dir(const char *cat_url, char *out, int cap) {
    bin_copy(out, cap, cat_url);
    int last_sl = -1;
    for (int i = 0; out[i]; i++) {
        if (out[i] == '/' && i > 8) last_sl = i;
    }
    if (last_sl > 8) {
        out[last_sl + 1] = 0;
    } else {
        int n = slen2(out);
        if (n > 0 && out[n - 1] != '/') wlf_str_cat(out, cap, "/");
    }
}

static void wlf_cat_origin(const char *cat_url, char *out, int cap) {
    bin_copy(out, cap, cat_url);
    int sl = 0;
    for (int i = 0; out[i]; i++) {
        if (out[i] == '/') {
            sl++;
            if (sl == 3) { out[i] = 0; return; }
        }
    }
}

static void wlf_make_full_url(const char *cat_url, const char *raw, char *out, int cap) {
    if (!raw || !raw[0]) { out[0] = 0; return; }
    int is_abs = 0;
    if (slen2(raw) > 7 &&
        wlf_ch_low(raw[0]) == 'h' && wlf_ch_low(raw[1]) == 't' &&
        wlf_ch_low(raw[2]) == 't' && wlf_ch_low(raw[3]) == 'p') {
        if (raw[4] == ':' && raw[5] == '/' && raw[6] == '/') is_abs = 1;
        else if (wlf_ch_low(raw[4]) == 's' && raw[5] == ':' && raw[6] == '/' && raw[7] == '/') is_abs = 1;
    }
    if (is_abs) {
        bin_copy(out, cap, raw);
        return;
    }
    if (raw[0] == '/') wlf_cat_origin(cat_url, out, cap);
    else wlf_cat_base_dir(cat_url, out, cap);
    wlf_str_cat(out, cap, raw);
}

#if defined(__aarch64__)
static void wlf_rewrite_aarch64_url(const char *url, char *out, int cap) {
    if (!url || !url[0]) { out[0] = 0; return; }
    if (wlf_ends_ci(url, "-aarch64.wlf") || wlf_ends_ci(url, "-arm64.wlf")) {
        bin_copy(out, cap, url);
        return;
    }
    if (wlf_ends_ci(url, ".wlf")) {
        int n = slen2(url) - 4;
        if (n >= cap) n = cap - 1;
        for (int i = 0; i < n; i++) out[i] = url[i];
        out[n] = 0;
        wlf_str_cat(out, cap, "-aarch64.wlf");
        return;
    }
    bin_copy(out, cap, url);
}
#endif

static void wlf_resolve_entry_url(const char *id, const char *arch,
                                  const char *pkg, const char *pkg_x64,
                                  const char *pkg_arm64, const char *cat_url,
                                  char *out, int cap) {
#if defined(__aarch64__)
    (void)pkg_x64;
    if (pkg_arm64 && pkg_arm64[0]) {
        wlf_make_full_url(cat_url, pkg_arm64, out, cap);
        return;
    }
    if (pkg && pkg[0]) {
        if (wlf_str_eq_ci(arch, "any")) {
            wlf_make_full_url(cat_url, pkg, out, cap);
            return;
        }
        char full[288];
        wlf_make_full_url(cat_url, pkg, full, (int)sizeof(full));
        wlf_rewrite_aarch64_url(full, out, cap);
        return;
    }
    wlf_cat_base_dir(cat_url, out, cap);
    wlf_str_cat(out, cap, id);
    wlf_str_cat(out, cap, "-aarch64.wlf");
#else
    (void)arch;
    (void)pkg_arm64;
    if (pkg_x64 && pkg_x64[0]) {
        wlf_make_full_url(cat_url, pkg_x64, out, cap);
        return;
    }
    if (pkg && pkg[0]) {
        wlf_make_full_url(cat_url, pkg, out, cap);
        return;
    }
    wlf_cat_base_dir(cat_url, out, cap);
    wlf_str_cat(out, cap, id);
    wlf_str_cat(out, cap, ".wlf");
#endif
}

typedef struct {
    char id[WLF_NAME_LEN];
    char title[WLF_TITLE_LEN];
    char version[WLF_VER_LEN];
    char category[WLF_CATEGORY_LEN];
    char arch[16];
    char pkg[288];
    char pkg_x64[288];
    char pkg_arm64[288];
} wlf_cat_entry_t;

static void wlf_zero(void *p, unsigned sz) {
    uint8_t *b = (uint8_t *)p;
    for (unsigned i = 0; i < sz; i++) b[i] = 0;
}

static void wlf_cat_set_field(wlf_cat_entry_t *e, const char *k, int klen,
                              const char *val) {
    if (wlf_key_is(k, klen, "id")) bin_copy(e->id, sizeof(e->id), val);
    else if (wlf_key_is(k, klen, "title")) bin_copy(e->title, sizeof(e->title), val);
    else if (wlf_key_is(k, klen, "version")) bin_copy(e->version, sizeof(e->version), val);
    else if (wlf_key_is(k, klen, "category")) bin_copy(e->category, sizeof(e->category), val);
    else if (wlf_key_is(k, klen, "arch")) bin_copy(e->arch, sizeof(e->arch), val);
    else if (wlf_key_is(k, klen, "package")) bin_copy(e->pkg, sizeof(e->pkg), val);
    else if (wlf_key_is(k, klen, "pkg_x86_64")) bin_copy(e->pkg_x64, sizeof(e->pkg_x64), val);
    else if (wlf_key_is(k, klen, "pkg_aarch64") || wlf_key_is(k, klen, "pkg_arm64"))
        bin_copy(e->pkg_arm64, sizeof(e->pkg_arm64), val);
}

static void wlf_cat_scan(const char *cat, uint32_t len,
                         int (*on_entry)(const wlf_cat_entry_t *e, int is_dsf, void *ctx),
                         void *ctx) {
    int is_dsf = 0;
    for (uint32_t i = 0; i + 4 <= len; i++) {
        if ((i == 0 || cat[i - 1] == '\n' || cat[i - 1] == '\r') &&
            cat[i] == '@' && cat[i + 1] == 'a' && cat[i + 2] == 'p' && cat[i + 3] == 'p') {
            is_dsf = 1;
            break;
        }
    }

    wlf_cat_entry_t cur;
    wlf_zero(&cur, sizeof(cur));
    int has_cur = 0;
    uint32_t i = 0;
    while (i < len) {
        uint32_t s = i;
        while (i < len && cat[i] != '\n' && cat[i] != '\r') i++;
        uint32_t e = i;
        while (i < len && (cat[i] == '\n' || cat[i] == '\r')) i++;
        while (s < e && (cat[s] == ' ' || cat[s] == '\t')) s++;
        while (e > s && (cat[e - 1] == ' ' || cat[e - 1] == '\t')) e--;
        if (e <= s || cat[s] == '#') continue;

        if (is_dsf) {
            if (e - s == 4 && cat[s] == '@' && cat[s + 1] == 'a' &&
                cat[s + 2] == 'p' && cat[s + 3] == 'p') {
                if (has_cur && cur.id[0]) {
                    if (on_entry(&cur, 1, ctx) != 0) return;
                }
                wlf_zero(&cur, sizeof(cur));
                has_cur = 1;
                continue;
            }
            if (!has_cur) continue;
            uint32_t q = s;
            while (q < e && cat[q] != '=') q++;
            if (q >= e) continue;
            char val[288];
            wlf_pct_dec(val, (int)sizeof(val), cat + q + 1, (int)(e - q - 1));
            wlf_cat_set_field(&cur, cat + s, (int)(q - s), val);
        } else {
            uint32_t q = s;
            while (q < e && cat[q] != '=') q++;
            if (q <= s || q >= e) continue;
            wlf_zero(&cur, sizeof(cur));

            uint32_t dot = s;
            while (dot < q && cat[dot] != '.') dot++;
            int idlen = (int)(dot - s);
            if (idlen <= 0) continue;
            if (idlen >= (int)sizeof(cur.id)) idlen = (int)sizeof(cur.id) - 1;
            for (int k = 0; k < idlen; k++) cur.id[k] = cat[s + (uint32_t)k];
            cur.id[idlen] = 0;

            char val[288];
            int vlen = (int)(e - q - 1);
            if (vlen >= (int)sizeof(val)) vlen = (int)sizeof(val) - 1;
            for (int k = 0; k < vlen; k++) val[k] = cat[q + 1 + (uint32_t)k];
            val[vlen] = 0;

            if (dot < q) {
                wlf_cat_set_field(&cur, cat + dot + 1, (int)(q - dot - 1), val);
            } else {
                bin_copy(cur.pkg, sizeof(cur.pkg), val);
            }
            if (on_entry(&cur, 0, ctx) != 0) return;
        }
    }
    if (is_dsf && has_cur && cur.id[0]) (void)on_entry(&cur, 1, ctx);
}

static int wlf_fetch_catalog(char *cat_url, int url_cap, char **out_buf,
                             uint32_t *out_len) {
    bin_copy(cat_url, url_cap, WLF_CATALOG_URL);
    if (wlf_cfg_line("C:/etc/store.cfg", cat_url, url_cap) != 0)
        wlf_cfg_line("C:/etc/wfstore.txt", cat_url, url_cap);

    static char *cat;                    /* kucuk dosya; tampon bir kez alinir */
    const uint32_t CCAP = 32u * 1024u;
    if (!cat) cat = (char *)g_asi->mem->alloc(CCAP);
    if (!cat) return -2;

    uint32_t len = 0;
    if (g_asi->net->download(cat_url, cat, CCAP, &len) != 0 || len == 0) {
        WLF_DBG("katalog-indir-fail", cat_url, 0);
        return -1;
    }
    *out_buf = cat;
    *out_len = len;
    return 0;
}

typedef struct {
    const char *name;
    wlf_cat_entry_t best;
    int found_compat;
    int found_line;
    int saw_incompat;
} wlf_find_ctx_t;

static int wlf_find_cb(const wlf_cat_entry_t *e, int is_dsf, void *ctx) {
    wlf_find_ctx_t *f = (wlf_find_ctx_t *)ctx;
    if (!wlf_str_eq_ci(e->id, f->name)) return 0;
    if (is_dsf) {
        if (wlf_arch_ok(e->arch)) {
            f->best = *e;
            f->found_compat = 1;
            return 1;
        }
        f->saw_incompat = 1;
        return 0;
    }
    f->found_line = 1;
    if (e->arch[0]) bin_copy(f->best.arch, sizeof(f->best.arch), e->arch);
    if (e->pkg[0]) bin_copy(f->best.pkg, sizeof(f->best.pkg), e->pkg);
    if (e->pkg_x64[0]) bin_copy(f->best.pkg_x64, sizeof(f->best.pkg_x64), e->pkg_x64);
    if (e->pkg_arm64[0]) bin_copy(f->best.pkg_arm64, sizeof(f->best.pkg_arm64), e->pkg_arm64);
    return 0;
}

int wlf_install_name(const char *name, char *err, int cap) {
    if (!g_asi || !g_asi->net || !g_asi->net->download) {
        bin_copy(err, cap, "Ag servisi yok"); return -1;
    }
    if (!name || !name[0]) { bin_copy(err, cap, "Ad bos"); return -1; }

    char cat_url[288];
    char *cat = 0;
    uint32_t len = 0;
    int frc = wlf_fetch_catalog(cat_url, (int)sizeof(cat_url), &cat, &len);
    if (frc == -2) { bin_copy(err, cap, "Bellek yetersiz"); return -1; }

    char url[288];
    url[0] = 0;
    if (frc == 0) {
        wlf_find_ctx_t f;
        wlf_zero(&f, sizeof(f));
        f.name = name;
        wlf_cat_scan(cat, len, wlf_find_cb, &f);
        if (f.found_line) {
            if (wlf_arch_ok(f.best.arch)) f.found_compat = 1;
            else f.saw_incompat = 1;
        }
        if (!f.found_compat && f.saw_incompat) {
            WLF_DBG("katalog-arch-uyumsuz", name, 0);
            bin_copy(err, cap, "Paket mimarisi uyumsuz");
            return -1;
        }
        if (f.found_compat) {
            wlf_resolve_entry_url(name, f.best.arch, f.best.pkg,
                                  f.best.pkg_x64, f.best.pkg_arm64,
                                  cat_url, url, (int)sizeof(url));
        }
    } else if (g_asi->net->link_type && g_asi->net->link_type() == ASI_LINK_NONE) {
        bin_copy(err, cap, "Katalog indirilemedi");
        return -1;
    }

    if (!url[0]) {
        /* Katalogda yoksa dogrudan release varlik adresine dus:
         * x86_64 -> apps-v1/<id>.wlf, aarch64 -> apps-v1/<id>-aarch64.wlf */
        wlf_resolve_entry_url(name, "", "", "", "", cat_url, url, (int)sizeof(url));
    }

    WLF_DBG("katalog-bulundu", url, 0);
    return wlf_install_url(url, err, cap);
}

#define WLF_CAT_LIST_MAX 48
typedef struct {
    char id[WLF_NAME_LEN];
    char title[WLF_TITLE_LEN];
    char version[WLF_VER_LEN];
    char category[WLF_CATEGORY_LEN];
    char arch[16];
    uint8_t from_dsf;
} wlf_cat_item_t;

typedef struct {
    wlf_cat_item_t *items;
    int count;
    int cap;
} wlf_cat_list_t;

static int wlf_collect_cb(const wlf_cat_entry_t *e, int is_dsf, void *ctx) {
    wlf_cat_list_t *l = (wlf_cat_list_t *)ctx;
    int idx = -1;
    for (int i = 0; i < l->count; i++) {
        if (wlf_str_eq_ci(l->items[i].id, e->id)) { idx = i; break; }
    }
    if (idx < 0) {
        if (l->count >= l->cap) return 0;
        idx = l->count++;
        wlf_zero(&l->items[idx], sizeof(l->items[idx]));
        bin_copy(l->items[idx].id, sizeof(l->items[idx].id), e->id);
    } else if (is_dsf && l->items[idx].from_dsf &&
               wlf_arch_ok(l->items[idx].arch) && !wlf_arch_ok(e->arch)) {
        return 0;
    }
    wlf_cat_item_t *it = &l->items[idx];
    if (is_dsf) it->from_dsf = 1;
    if (e->title[0]) bin_copy(it->title, sizeof(it->title), e->title);
    if (e->version[0]) bin_copy(it->version, sizeof(it->version), e->version);
    if (e->category[0]) bin_copy(it->category, sizeof(it->category), e->category);
    if (e->arch[0]) bin_copy(it->arch, sizeof(it->arch), e->arch);
    return 0;
}

int wlf_catalog_query(const char *query, void (*puts)(const char *s)) {
    if (!puts) return -1;
    if (!g_asi || !g_asi->net || !g_asi->net->download || !g_asi->mem || !g_asi->mem->alloc) {
        puts("Ag servisi yok\n");
        return -1;
    }
    char cat_url[288];
    char *cat = 0;
    uint32_t len = 0;
    if (wlf_fetch_catalog(cat_url, (int)sizeof(cat_url), &cat, &len) != 0) {
        puts("Katalog indirilemedi\n");
        return -1;
    }
    wlf_cat_item_t *items = (wlf_cat_item_t *)g_asi->mem->alloc(
        (uint32_t)(WLF_CAT_LIST_MAX * sizeof(wlf_cat_item_t)));
    if (!items) {
        puts("Bellek yetersiz\n");
        return -1;
    }
    wlf_cat_list_t list = { items, 0, WLF_CAT_LIST_MAX };
    wlf_cat_scan(cat, len, wlf_collect_cb, &list);

    if (query && query[0]) {
        puts("Arama (" ARCTIAN_ARCH_NAME "): ");
        puts(query);
        puts("\n");
    } else {
        puts("Katalog (" ARCTIAN_ARCH_NAME "):\n");
    }

    int shown = 0;
    for (int i = 0; i < list.count; i++) {
        wlf_cat_item_t *it = &items[i];
        if (!wlf_arch_ok(it->arch)) continue;
        if (query && query[0]) {
            if (!wlf_has_ci(it->id, query) &&
                !wlf_has_ci(it->title, query) &&
                !wlf_has_ci(it->category, query))
                continue;
        }
        puts("  ");
        puts(it->id);
        if (it->title[0] && !wlf_str_eq_ci(it->title, it->id)) {
            puts("  ");
            puts(it->title);
        }
        puts("  [");
        if (it->version[0]) { puts("v"); puts(it->version); puts(" / "); }
        puts(it->arch[0] ? it->arch : ARCTIAN_ARCH_NAME);
        puts("]\n");
        shown++;
    }
    if (!shown) puts("  (eslesen paket yok)\n");

    if (g_asi->mem->free) g_asi->mem->free(items);
    return 0;
}

int wlf_remove(const char *id) {
    int idx = dyn_find(id);
    if (idx < 0) return -1;
    dyn_app_t *d = &g_dyn[idx];
    if (d->open) return -2;
    if (d->flags & WLF_FLAG_SYSTEM) return -3;
    if (g_asi && g_asi->fs && g_asi->fs->stat && d->fname[0]) {
        asi_stat_t st;
        if (g_asi->fs->stat(d->fname, &st) == 0 && (st.mode & AFS_MODE_PROTECTED))
            return -3;
    }
    if (g_asi && g_asi->fs && g_asi->fs->remove && d->fname[0]) {
        if (g_asi->fs->remove(d->fname) != 0) return -3;
    }
    for (int i = idx; i < g_dyn_count - 1; i++) g_dyn[i] = g_dyn[i + 1];
    if (g_dyn_count > idx) g_dyn_count--;
    return 0;
}
