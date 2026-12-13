#include "dsk.h"
#include "memory_map.h"

static inline void dst_outb(uint16_t p, uint8_t v) {
    __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p));
}

static inline uint8_t dst_inb(uint16_t p) {
    uint8_t v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v;
}

void dst_puts(const char *s) {
    for (; s && *s; s++) {
        while (!(dst_inb(0x3FD) & 0x20)) { }
        dst_outb(0x3F8, (uint8_t)*s);
    }
}

void dst_putx(uint32_t v) {
    static const char h[] = "0123456789abcdef";
    char b[9]; int i = 0;
    if (v == 0) { dst_puts("0"); return; }
    while (v && i < 8) { b[i++] = h[v & 0xF]; v >>= 4; }
    while (i) { char c = b[--i]; while (!(dst_inb(0x3FD) & 0x20)) { } dst_outb(0x3F8, (uint8_t)c); }
}


void duckstore_selftest(void) {
    dst_puts("[ds] selftest start\n");
    if (!g_asi || !g_asi->net || !g_asi->net->http_get) { dst_puts("[ds] no net\n"); return; }
    if (!arctian_store || !arctian_store->install) { dst_puts("[ds] no api\n"); return; }

    /* --- Masaustu arka plani testi (buyuk dosya, akisli indirme) --- */
    {
        dst_puts("[ds] wall start\n");
        uint32_t cap = 6u * 1024u * 1024u + 8u * 1024u;
        uint8_t *wb = (uint8_t *)g_asi->mem->alloc(cap);
        uint32_t wl = 0;
        int dr = (wb && g_asi->net->download)
                 ? g_asi->net->download("http://10.0.2.2:8091/wallpapers/detay.png",
                                        wb, cap, &wl)
                 : -100;
        dst_puts("[ds] wall dl rc="); dst_putx((uint32_t)dr);
        dst_puts(" bytes="); dst_putx(wl); dst_puts("\n");
        if (dr == 0 && wl > 0) {
            void *h = g_asi->fs->create(0, "detay.wp", 0);
            int wr = h ? g_asi->fs->write(h, wb, wl) : -1;
            dst_puts("[ds] wall save rc="); dst_putx((uint32_t)wr); dst_puts("\n");
            int sr = arctian_store->set_wallpaper("detay.wp");
            dst_puts("[ds] wall set rc="); dst_putx((uint32_t)sr);
            dst_puts(" active="); dst_putx((uint32_t)arctian_store->wallpaper_active());
            dst_puts(" name="); dst_puts(arctian_store->wallpaper_name()); dst_puts("\n");
        }
    }

    dst_puts("[ds] selftest end\n");
}

void update_selftest(void) {
    dst_puts("[upd] selftest start\n");
    dst_puts("[upd] base="); dst_puts(update_base_url()); dst_puts("\n");
    dst_puts("[upd] current="); dst_puts(update_current_version()); dst_puts("\n");

    int rc = update_check();
    const update_status_t *st = update_status();
    dst_puts("[upd] check rc="); dst_putx((uint32_t)rc);
    dst_puts(" state="); dst_putx((uint32_t)st->state);
    dst_puts(" target="); dst_puts(st->version);
    dst_puts(" msg="); dst_puts(st->message); dst_puts("\n");

    if (rc > 0) {
        int ra = update_apply();
        dst_puts("[upd] apply rc="); dst_putx((uint32_t)ra);
        dst_puts(" state="); dst_putx((uint32_t)update_status()->state);
        dst_puts(" msg="); dst_puts(update_status()->message); dst_puts("\n");
        dst_puts("[upd] applied="); dst_puts(update_applied_version());
        dst_puts(" installed="); dst_putx((uint32_t)arctian_store->count_installed());
        dst_puts("\n");
        /* Dogrulama: kurulan modul gercekten yuklenebiliyor mu? */
        int di = dyn_find("hesapmakinesi");
        dst_puts("[upd] module idx="); dst_putx((uint32_t)di); dst_puts("\n");
    }
    dst_puts("[upd] selftest end\n");

    /* Test: Ayarlar > Sistem sayfasini ac (guncelleme karti gorunur). */
    arctian_shell_launch("Ayarlar");
}

