/**
 * Dinamik uygulama sicili (WLF)
 *
 *   .wlf : Wolf uygulamasi (native makine kodu ya da Wolf bytecode)
 *
 * Sicil kayitlari baslat menusu, gorev cubugu, masaustu simgeleri ve
 * `apps`/`wf list` komutlari tarafindan kullanilir.
 */
#include "dsk.h"

/* ------------------------------------------------------------------ */
/* Sicil                                                              */
/* ------------------------------------------------------------------ */

int dyn_find(const char *id) {
    for (int i = 0; i < g_dyn_count; i++)
        if (s_eq(g_dyn[i].id, id)) return i;
    return -1;
}

dyn_app_t *dyn_register(const char *id) {
    int e = dyn_find(id);
    if (e >= 0) return &g_dyn[e];
    if (g_dyn_count >= MAX_DYN_APPS) return 0;
    dyn_app_t *d = &g_dyn[g_dyn_count++];
    for (unsigned k = 0; k < sizeof(*d); k++) ((char *)d)[k] = 0;
    bin_copy(d->id, sizeof(d->id), id);
    bin_copy(d->fname, sizeof(d->fname), "C:/apps/");
    int l = slen2(d->fname);
    for (int j = 0; id[j] && l < (int)sizeof(d->fname) - 6; j++) d->fname[l++] = id[j];
    d->fname[l] = '.'; d->fname[l + 1] = 'w'; d->fname[l + 2] = 'l';
    d->fname[l + 3] = 'f'; d->fname[l + 4] = 0;
    d->kind = 0;
    d->role = WLF_ROLE_UI;
    d->perms = 0;
    return d;
}

/* ------------------------------------------------------------------ */
/* Dosya erisimi                                                       */
/* ------------------------------------------------------------------ */

int afs_read_at(const char *path, void *buf, uint32_t cap, uint32_t *out_len) {
    if (!g_asi || !g_asi->fs || !path) return -1;
    uint32_t n = 0;

    /* 0.6 duzeltmesi: once YOL tabanli okuyucu. Eski surum yalnizca
     * find(0, path) kullaniyordu; bu, alt klasordeki dosyalari
     * ("C:/apps/x.wlf") bulamiyor, kurulum sessizce basarisiz oluyordu. */
    if (g_asi->fs->read_path) {
        n = g_asi->fs->read_path(path, buf, cap);
    }
    if (n == 0 && g_asi->fs->find && g_asi->fs->read) {
        void *h = g_asi->fs->find(0, path);
        if (!h && g_asi->fs->find_in) {
            /* "C:/apps/x.wlf" -> find_in("C:/apps", "x.wlf") */
            char dir[200], name[80];
            bin_copy(dir, sizeof(dir), path);
            int last = -1;
            for (int i = 0; dir[i]; i++) if (dir[i] == '/') last = i;
            if (last > 0) {
                bin_copy(name, sizeof(name), path + last + 1);
                dir[last] = 0;
                h = g_asi->fs->find_in(dir, name);
            }
        }
        if (h) n = g_asi->fs->read(h, buf, cap);
    }
    if (out_len) *out_len = n;
    return n > 0 ? 0 : -1;
}

int afs_read_file(const char *name, void *buf, uint32_t cap, uint32_t *out_len) {
    return afs_read_at(name, buf, cap, out_len);
}

/* Kullanici diski C:/apps altina paket yazar (yalniz .wlf). */
int afs_write_app_pkg(const char *id, const void *buf, uint32_t len) {
    if (!g_asi || !g_asi->fs || !g_asi->fs->create_in || !g_asi->fs->write) return -1;
    if (g_asi->fs->mkdir) g_asi->fs->mkdir("C:/apps");
    char base[40];
    int l = 0;
    for (int i = 0; id[i] && l < (int)sizeof(base) - 5; i++) base[l++] = id[i];
    base[l] = '.'; base[l + 1] = 'w'; base[l + 2] = 'l'; base[l + 3] = 'f'; base[l + 4] = 0;
    void *h = g_asi->fs->create_in("C:/apps", base, 0);
    if (!h) return -1;
    return g_asi->fs->write(h, buf, len);
}

char *icon_dup(const uint8_t *p, uint32_t n) {
    if (!p || n == 0) return 0;
    char *s = (char *)g_asi->mem->alloc(n + 1);
    if (!s) return 0;
    for (uint32_t i = 0; i < n; i++) s[i] = (char)p[i];
    s[n] = 0;
    return s;
}

unsigned char *icon_dup_bin(const uint8_t *p, uint32_t n) {
    if (!p || n == 0) return 0;
    unsigned char *s = (unsigned char *)g_asi->mem->alloc(n + 1);
    if (!s) return 0;
    for (uint32_t i = 0; i < n; i++) s[i] = p[i];
    s[n] = 0;
    return s;
}

/* ------------------------------------------------------------------ */
/* Tarama                                                             */
/* ------------------------------------------------------------------ */

static int dyn_is_builtin_r3_wlf(const char *name) {
    if (!name) return 0;
    const char *base = name;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    static const char *const k_builtin_r3[8] = {
        "terminal.wlf", "dosya.wlf", "metin.wlf", "sistem.wlf",
        "foto.wlf", "medya.wlf", "takvim.wlf", "hesap.wlf"
    };
    for (int i = 0; i < 8; i++) {
        if (title_eq(base, k_builtin_r3[i])) return 1;
    }
    return 0;
}

void dyn_scan_one(const char *full_path) {
    /* 0.7: uygulama = yalnizca .wlf. Baska uzanti taranmaz. */
    if (!wlf_is_package_name(full_path)) return;
    wlf_scan_one(full_path);
}

void dyn_scan_afs(void) {
    if (!g_asi || !g_asi->fs || !g_asi->fs->count) return;

    /* Kullanici diski: C:/apps altindaki .wlf uygulamalari */
    if (g_asi->fs->count_dir && g_asi->fs->list_dir) {
        int n = g_asi->fs->count_dir("C:/apps");
        for (int i = 0; i < n && g_dyn_count < MAX_DYN_APPS; i++) {
            char child[64]; int isdir = 0;
            if (g_asi->fs->list_dir("C:/apps", i, child, sizeof(child), &isdir) != 0) continue;
            if (isdir) continue;
            if (!wlf_is_package_name(child)) continue;
            if (dyn_is_builtin_r3_wlf(child)) continue;
            char full[96];
            int l = 0;
            const char *root = "C:/apps/";
            for (int k = 0; root[k] && l < (int)sizeof(full) - 1; k++) full[l++] = root[k];
            for (int k = 0; child[k] && l < (int)sizeof(full) - 1; k++) full[l++] = child[k];
            full[l] = 0;
            dyn_scan_one(full);
        }
    }

    /* Geriye donuk uyumluluk: ham kokteki .wlf dosyalari */
    int n = g_asi->fs->count();
    for (int i = 0; i < n && g_dyn_count < MAX_DYN_APPS; i++) {
        const char *nm = g_asi->fs->name(i);
        if (!nm || !nm[0]) continue;
        if (!wlf_is_package_name(nm)) continue;
        int slash = 0;
        for (int k = 0; nm[k]; k++) if (nm[k] == '/') { slash = 1; break; }
        if (slash) continue;
        if (dyn_is_builtin_r3_wlf(nm)) continue;
        dyn_scan_one(nm);
    }
}

/* ------------------------------------------------------------------ */
/* Uygulama sicili gorunumu (arctian_app_t)                            */
/* ------------------------------------------------------------------ */

const arctian_app_t *app_get(int i) {
    if (i >= 0 && i < arctian_app_count) return &arctian_apps[i];
    int d = i - arctian_app_count;
    if (d < 0 || d >= g_dyn_count) return 0;
    dyn_app_t *a = &g_dyn[d];
    static arctian_app_t v;
    for (unsigned k = 0; k < sizeof(v); k++) ((char *)&v)[k] = 0;
    bin_copy(v.name, sizeof(v.name), a->id);
    bin_copy(v.title, sizeof(v.title), a->title[0] ? a->title : a->id);
    bin_copy(v.category, sizeof(v.category), a->category[0] ? a->category : "Genel");
    /* 0.7: handles artik gercek deger (runtime/cli uygulamalari). */
    v.handles = a->handles;
    v.icon_svg = a->icon_svg ? a->icon_svg : "";
    v.icon_png = a->icon_png;
    v.icon_png_len = a->icon_png_len;
    v.entry = dyn_app_entry;
    v.win_w = a->win_w;
    v.win_h = a->win_h;
    /* 0.8: pencere davranisi bayraklari launch'a buradan gecer. */
    if (a->flags & WLF_FLAG_FULLSCREEN) v.flags |= ARCTIAN_APP_FULLSCREEN;
    /* Ring-3 CLI araclari (busybox.wlf, tcc.wlf) GUI baslat menusunu kalabaliklastirmaz;
     * terminal=1 tasiyanlar (orn. rpi_diag) baslat menusunde gorunur. */
    if (a->role == WLF_ROLE_CLI && (a->flags & WLF_FLAG_RING3_ELF) && !a->terminal)
        v.flags |= ARCTIAN_APP_NO_DESKTOP;
    return &v;
}

int app_total(void) { return arctian_app_count + g_dyn_count; }

uint32_t dyn_perms_for(int idx) {
    if (idx < arctian_app_count) return CAP_ALL;   /* gomulu arac guvenilir */
    int d = idx - arctian_app_count;
    if (d < 0 || d >= g_dyn_count) return 0;
    return g_dyn[d].perms;
}

void dyn_app_entry(lv_obj_t *win, asi_t *asi) {
    if (g_launch_dyn < 0 || g_launch_dyn >= g_dyn_count) return;
    dyn_app_t *d = &g_dyn[g_launch_dyn];
    if (d->flags & WLF_FLAG_RING3_ELF) {
        if (g_asi && g_asi->posix && g_asi->posix->spawn_elf_path && d->fname[0]) {
            char *argv[2] = { d->fname, 0 };
            g_asi->posix->spawn_elf_path(d->fname, argv, 1);
        }
        return;
    }
    d->open = 1;
    if (d->kind != 0) {
        wlf_run_entry(d, win, asi);
    }
}

void arctian_dyn_begin_launch(int idx) { g_launch_dyn = idx; }

void arctian_dyn_mark_closed(int idx) {
    if (idx >= 0 && idx < g_dyn_count) g_dyn[idx].open = 0;
}

int arctian_dyn_preload(int d, char *err, int cap) {
    if (d < 0 || d >= g_dyn_count) { bin_copy(err, cap, "Gecersiz uygulama."); return -1; }
    dyn_app_t *a = &g_dyn[d];
    if (a->kind == 0) {
        bin_copy(err, cap, "Desteklenmeyen paket bicimi.");
        return -1;
    }
    /* .wlf: yukleme calisma aninda yapilir (bytecode VM ya da native
     * kopyalama). On yukleme gerekmez. */
    return 0;
}
