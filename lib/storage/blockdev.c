/* Birlesik blok cihaz cekirdegi + PCI yardimcilari. */
#include "blockdev.h"
#include "mmio.h"
#include "kernel.h"
#include "memory_map.h"
#include "klog.h"

static bdev_ops_t s_ops[BLOCKDEV_MAX];
static int s_count = 0;
static void (*s_scan_hook)(void) = 0;

/* ---- Blok onbellek (write-back, 7-yollu set-associative, 448 KiB) ----
 * Yalnizca kernel_plus acar; main_kernel/install kapali kalir, boylece
 * moduller arasi onbellek tutarsizligi olusmaz. Sifreleme durumu
 * degistiginde storage_set_crypt onbellegi bosaltip gecersiz kilar.
 * ATA DMA tamponu BLK_SCRATCH_BASE + 0x80000 adresinde oldugu icin
 * 512 KiB altinda tutulur. */
#define BC_SETS     128
#define BC_WAYS     7
#define BC_SECTORS  (BC_SETS * BC_WAYS)
#define BC_BYPASS   512u
#define BC_RA_SECS  32u

typedef struct {
    uint8_t  data[512];
    uint64_t lba;
    int      dev;
    uint8_t  valid;
    uint8_t  dirty;
    uint32_t age;
} bc_line_t;

_Static_assert((size_t)BC_SECTORS * sizeof(bc_line_t) <= 0x80000u,
               "blockdev cache must not overlap ATA DMA scratch buffer");

static bc_line_t *const s_bc = (bc_line_t *)(uintptr_t)BLK_SCRATCH_BASE;
static uint32_t  s_bc_clock = 1;
static int       s_bc_on = 0;
static uint32_t  s_bc_hits = 0;
static uint32_t  s_bc_misses = 0;
static uint64_t  s_ra_next_lba[BLOCKDEV_MAX];
static uint8_t   s_ra_buf[BC_RA_SECS * 512u];

/* ---- Islemci kilidi ----
 * AHCI/ATA/NVMe suruculerinin hepsinde tek ortak DMA tamponu ve tek
 * komut slotu var; blok onbellegi de tek tablo. Zamanlayici calisirken
 * iki is ayni anda diske dokunursa veriler ayni tamponda/slotta karisir,
 * onbellegi iki is birden gunceller. Tum halka acik girisler bu kilitte
 * siraya girer.
 * Kilit IRQ-guvenlidir (pushfq; cli / popfq): kesme isleyicisi ayni
 * CPU'da kilidi yeniden almaya calisip kilitlenemez. */
static volatile uint32_t s_bk;

static inline uint64_t blk_irq_save(void) {
    uint64_t flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static inline void blk_irq_restore(uint64_t flags) {
    __asm__ volatile ("pushq %0; popfq" :: "r"(flags) : "memory", "cc");
}

static uint64_t blk_enter(void) {
    for (;;) {
        uint64_t fl = blk_irq_save();
        uint32_t busy;
        __asm__ volatile ("lock xchgl %0, %1"
                          : "=r"(busy), "+m"(s_bk) : "0"(1u) : "memory");
        if (!busy) return fl;
        blk_irq_restore(fl);
        __asm__ volatile ("pause");
    }
}

static void blk_leave(uint64_t fl) {
    __atomic_store_n(&s_bk, 0u, __ATOMIC_RELEASE);
    blk_irq_restore(fl);
}

static int bd_raw_read(int idx, uint64_t lba, uint32_t count, void *buf) {
    return s_ops[idx].read(s_ops[idx].ctx, lba, count, buf);
}
static int bd_raw_write(int idx, uint64_t lba, uint32_t count, const void *buf) {
    return s_ops[idx].write(s_ops[idx].ctx, lba, count, buf);
}

static uint32_t bc_set(int dev, uint64_t lba) {
    return (uint32_t)((lba + (uint64_t)dev * 131u) & (BC_SETS - 1));
}

static bc_line_t *bc_find(int dev, uint64_t lba) {
    bc_line_t *base = &s_bc[bc_set(dev, lba) * BC_WAYS];
    for (int w = 0; w < BC_WAYS; w++)
        if (base[w].valid && base[w].dev == dev && base[w].lba == lba)
            return &base[w];
    return 0;
}

static int bc_slot(int dev, uint64_t lba, bc_line_t **out) {
    bc_line_t *base = &s_bc[bc_set(dev, lba) * BC_WAYS];
    bc_line_t *v = 0;
    for (int w = 0; w < BC_WAYS; w++)
        if (!base[w].valid) { v = &base[w]; break; }
    if (!v) {
        v = &base[0];
        for (int w = 1; w < BC_WAYS; w++)
            if (base[w].age < v->age) v = &base[w];
    }
    if (v->valid && v->dirty) {
        if (bd_raw_write(v->dev, v->lba, 1, v->data) != 0) {
            klog_write(KLOG_ERR, "blockdev", "cache tahliye yazisi basarisiz");
            return -1;
        }
        v->dirty = 0;
    }
    v->dev = dev;
    v->lba = lba;
    v->valid = 1;
    v->dirty = 0;
    v->age = s_bc_clock++;
    *out = v;
    return 0;
}

static int bc_read(int idx, uint64_t lba, uint32_t count, void *buf) {
    uint8_t *p = (uint8_t *)buf;
    uint32_t i = 0;
    int had_miss = 0;
    while (i < count) {
        bc_line_t *l = bc_find(idx, lba + i);
        if (l) {
            memcpy(p + (size_t)i * 512u, l->data, 512);
            l->age = s_bc_clock++;
            s_bc_hits++;
            i++;
            continue;
        }
        had_miss = 1;
        uint32_t j = i + 1;
        while (j < count && !bc_find(idx, lba + j)) j++;
        if (bd_raw_read(idx, lba + i, j - i, p + (size_t)i * 512u) != 0) return -1;
        for (uint32_t k = i; k < j; k++) {
            bc_line_t *v = 0;
            if (bc_slot(idx, lba + k, &v) != 0) return -1;
            memcpy(v->data, p + (size_t)k * 512u, 512);
            s_bc_misses++;
        }
        i = j;
    }
    /* Ardisik kucuk okumalarda sonraki BC_RA_SECS sektoru onceden yukle */
    if (had_miss && count <= BC_RA_SECS && s_ra_next_lba[idx] == lba &&
        s_ops[idx].sectors > 0 && lba + count < s_ops[idx].sectors) {
        uint64_t ra_lba = lba + count;
        uint64_t rem = s_ops[idx].sectors - ra_lba;
        uint32_t ra_cnt = (rem < BC_RA_SECS) ? (uint32_t)rem : BC_RA_SECS;
        if (ra_cnt > 0 && !bc_find(idx, ra_lba) &&
            bd_raw_read(idx, ra_lba, ra_cnt, s_ra_buf) == 0) {
            for (uint32_t k = 0; k < ra_cnt; k++) {
                if (!bc_find(idx, ra_lba + k)) {
                    bc_line_t *v = 0;
                    if (bc_slot(idx, ra_lba + k, &v) != 0) return -1;
                    memcpy(v->data, s_ra_buf + (size_t)k * 512u, 512);
                }
            }
        }
    }
    s_ra_next_lba[idx] = lba + count;
    return 0;
}

static int bc_write(int idx, uint64_t lba, uint32_t count, const void *buf) {
    const uint8_t *p = (const uint8_t *)buf;
    for (uint32_t i = 0; i < count; i++) {
        bc_line_t *l = bc_find(idx, lba + i);
        if (!l && bc_slot(idx, lba + i, &l) != 0) return -1;
        memcpy(l->data, p + (size_t)i * 512u, 512);
        l->dirty = 1;
        l->age = s_bc_clock++;
    }
    return 0;
}

void blockdev_cache_enable(int on) { s_bc_on = on ? 1 : 0; }
int  blockdev_cache_enabled(void) { return s_bc_on; }

static int bc_flush_all_locked(void) {
    int err = 0;
    for (int i = 0; i < BC_SECTORS; i++) {
        if (s_bc[i].valid && s_bc[i].dirty) {
            /* Yazma basarisizsa dirty=1 kalir: sonraki flush yeniden
             * dener; disk yazamadan "temiz" gostermek kayip demekti. */
            if (bd_raw_write(s_bc[i].dev, s_bc[i].lba, 1, s_bc[i].data) == 0)
                s_bc[i].dirty = 0;
            else
                err = -1;
        }
    }
    return err;
}

int blockdev_cache_flush_all(void) {
    uint64_t fl = blk_enter();
    int err = bc_flush_all_locked();
    blk_leave(fl);
    return err;
}

void blockdev_cache_invalidate(void) {
    uint64_t fl = blk_enter();
    for (int i = 0; i < BC_SECTORS; i++) {
        s_bc[i].valid = 0;
        s_bc[i].dirty = 0;
    }
    for (int i = 0; i < BLOCKDEV_MAX; i++) s_ra_next_lba[i] = 0;
    blk_leave(fl);
}

/* Sifreleme anahtari degisirken onbellegi tek atomik hareketle bosalt:
 * flush ile gecersiz kilma arasina baska isin yazimi sikismasin. */
void blockdev_cache_reset(void) {
    uint64_t fl = blk_enter();
    bc_flush_all_locked();
    for (int i = 0; i < BC_SECTORS; i++) {
        s_bc[i].valid = 0;
        s_bc[i].dirty = 0;
    }
    for (int i = 0; i < BLOCKDEV_MAX; i++) s_ra_next_lba[i] = 0;
    blk_leave(fl);
}

void blockdev_cache_stats(uint32_t *hits, uint32_t *misses) {
    if (hits) *hits = s_bc_hits;
    if (misses) *misses = s_bc_misses;
}

void blockdev_set_scan_hook(void (*fn)(void)) { s_scan_hook = fn; }

int blockdev_register(const bdev_ops_t *ops) {
    if (!ops || s_count >= BLOCKDEV_MAX) return -1;
    s_ops[s_count] = *ops;
    s_count++;
    return 0;
}

int blockdev_init(void) {
    s_count = 0;
    blockdev_cache_invalidate();
    mmio_reset();
    blk_ata_scan();
    blk_ahci_scan();
    blk_nvme_scan();
    if (s_scan_hook) s_scan_hook();
    return s_count;
}

int blockdev_count(void) { return s_count; }

int blockdev_info(int idx, blockdev_info_t *out) {
    if (idx < 0 || idx >= s_count || !out) return -1;
    for (int i = 0; i < 24; i++) out->name[i] = s_ops[idx].name[i];
    out->kind = s_ops[idx].kind;
    out->sectors = s_ops[idx].sectors;
    out->removable = s_ops[idx].removable;
    return 0;
}

int blockdev_read(int idx, uint64_t lba, uint32_t count, void *buf) {
    if (idx < 0 || idx >= s_count || !s_ops[idx].read) return -1;
    uint64_t fl = blk_enter();
    if (!s_bc_on || count == 0 || count > BC_BYPASS) {
        int r = bd_raw_read(idx, lba, count, buf);
        /* Bypass okumasi diska dogrudan gider; ama onbellekte bu araliga
         * ait KIRLI satirlar diskteki hallerinden yenidir. Oldugu gibi
         * dondurursen read-after-write bayat veri gorur (yazma tarafi
         * b17df5c'de duzeltilmisti, okuma tarafi duruyordu). Taze
         * kopyalari tamponun uzerine bindiriyoruz. */
        if (r == 0 && s_bc_on) {
            uint8_t *p = (uint8_t *)buf;
            for (uint32_t i = 0; i < count; i++) {
                bc_line_t *l = bc_find(idx, lba + i);
                if (l) memcpy(p + (size_t)i * 512u, l->data, 512);
            }
        }
        blk_leave(fl);
        return r;
    }
    int r = bc_read(idx, lba, count, buf);
    blk_leave(fl);
    return r;
}

int blockdev_write(int idx, uint64_t lba, uint32_t count, const void *buf) {
    if (idx < 0 || idx >= s_count || !s_ops[idx].write) return -1;
    uint64_t fl = blk_enter();
    if (!s_bc_on || count == 0 || count > BC_BYPASS) {
        int r = bd_raw_write(idx, lba, count, buf);
        /* Bypass yazimi diska dogrudan gider. Onbellekte bu araliga ait
         * satir kalirsa (temiz ya da kirli) eski icerik ya sonraki flush'ta
         * yeni verinin uzerine yazar ya da sonraki okumaya eski veri doner:
         * sessiz veri bozulmasi. Etkilenen satirlari dusuruyoruz; kirli
         * satirlar yazilmadan atilir cunku zaten yeni veriyle ezildiler. */
        if (r == 0 && s_bc_on)
            for (uint32_t i = 0; i < count; i++) {
                bc_line_t *l = bc_find(idx, lba + i);
                if (l) { l->valid = 0; l->dirty = 0; }
            }
        blk_leave(fl);
        return r;
    }
    int r = bc_write(idx, lba, count, buf);
    blk_leave(fl);
    return r;
}

int blockdev_flush(int idx) {
    if (idx < 0 || idx >= s_count) return -1;
    uint64_t fl = blk_enter();
    int r = 0;
    if (s_bc_on) r = bc_flush_all_locked();
    if (!s_ops[idx].flush) { blk_leave(fl); return r; }
    if (s_ops[idx].flush(s_ops[idx].ctx) != 0) r = -1;
    blk_leave(fl);
    return r;
}

/* ---- Blok suruculere ozel basit MMIO mapper ----
 * mmio.c'deki paylasimli havuzlar bazi baglamlarda bozulabildigi icin,
 * her modulun kendi statik PD tablosuyla bagimsiz calisir. */
static uint64_t blk_pd_pool[4][512] __attribute__((aligned(4096)));
static int blk_pd_used = 0;

void blk_mmio_map(uint64_t phys, uint64_t size) {
    if (size == 0) size = 0x1000;
    if (phys + size <= 0x40000000ULL) return;   /* <1GB zaten mapli */

    uint64_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(cr3 & ~0xFFFULL);
    int i4 = (int)((phys >> 39) & 0x1FF);
    if (!(pml4[i4] & 1)) return;                /* ust seviye yok: atla */
    uint64_t *pdpt = (uint64_t *)(uintptr_t)(pml4[i4] & ~0xFFFULL);

    uint64_t start = phys & ~0x1FFFFFULL;
    uint64_t end = (phys + size + 0x1FFFFFULL) & ~0x1FFFFFULL;

    for (uint64_t a = start; a < end; a += 0x40000000ULL) {
        int i3 = (int)((a >> 30) & 0x1FF);
        if (pdpt[i3] & 0x80) continue;          /* 1GB sayfa: zaten mapli */
        uint64_t *pd;
        if (pdpt[i3] & 1) {
            pd = (uint64_t *)(uintptr_t)(pdpt[i3] & ~0xFFFULL);
        } else {
            if (blk_pd_used >= 4) return;
            pd = blk_pd_pool[blk_pd_used++];
            for (int k = 0; k < 512; k++) pd[k] = 0;
            pdpt[i3] = (uint64_t)(uintptr_t)pd | 0x3;
        }
        uint64_t seg_end = a + 0x40000000ULL;
        if (seg_end > end) seg_end = end;
        for (uint64_t b = a; b < seg_end; b += 0x200000ULL)
            /* PCD (bit 4) = cache'lenmez. Aygit kapi zilleri (NVMe/AHCI)
             * cache'lenebilir birim olarak eslenirse islemci yazmayi
             * tamponda tutup aygita gec iletebilir; gercek donanimda
             * komut kuyrugu ile tampon kayisir. 0x83 + 0x10 (PCD). */
            pd[(b >> 21) & 0x1FF] = b | 0x93ULL;
    }
    __asm__ volatile ("mov %0, %%cr3" :: "r"(cr3));
}

/* Sayfa tablosunu yuruyerek sanal adresi 64-bit fiziksel adrese cevirir.
 * DMA motorlari (AHCI PRDT / NVMe PRP) kimlik-eslemesiz tamponlarda da
 * gercek fiziksel adresleri kullanabilsin diye paylasilir. */
uint64_t blk_virt_to_phys(const void *ptr) {
    uint64_t va = (uint64_t)(uintptr_t)ptr;
    uint64_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(cr3 & 0x000FFFFFFFFFF000ull);
    uint64_t e = pml4[(va >> 39) & 0x1FFu];
    if (!(e & 1u)) return 0;
    if (e & 0x80u) return (e & 0x000FFFFFC0000000ull) | (va & 0x3FFFFFFFull);
    uint64_t *pdpt = (uint64_t *)(uintptr_t)(e & 0x000FFFFFFFFFF000ull);
    e = pdpt[(va >> 30) & 0x1FFu];
    if (!(e & 1u)) return 0;
    if (e & 0x80u) return (e & 0x000FFFFFC0000000ull) | (va & 0x3FFFFFFFull);
    uint64_t *pd = (uint64_t *)(uintptr_t)(e & 0x000FFFFFFFFFF000ull);
    e = pd[(va >> 21) & 0x1FFu];
    if (!(e & 1u)) return 0;
    if (e & 0x80u) return (e & 0x000FFFFFFFE00000ull) | (va & 0x1FFFFFull);
    uint64_t *pt = (uint64_t *)(uintptr_t)(e & 0x000FFFFFFFFFF000ull);
    e = pt[(va >> 12) & 0x1FFu];
    if (!(e & 1u)) return 0;
    return (e & 0x000FFFFFFFFFF000ull) | (va & 0xFFFull);
}

/* ---- PCI config uzayi (lib tarafi; kernel_plus'tan bagimsiz) ---- */
uint32_t blk_pci_readl(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off) {
    uint32_t addr = 0x80000000u | ((uint32_t)bus << 16) |
                    ((uint32_t)slot << 11) | ((uint32_t)func << 8) | (off & 0xFC);
    outl(0xCF8, addr);
    return inl(0xCFC);
}

void blk_pci_writel(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off, uint32_t val) {
    uint32_t addr = 0x80000000u | ((uint32_t)bus << 16) |
                    ((uint32_t)slot << 11) | ((uint32_t)func << 8) | (off & 0xFC);
    outl(0xCF8, addr);
    outl(0xCFC, val);
}

uint64_t blk_pci_bar(uint8_t bus, uint8_t slot, uint8_t func, int bar) {
    uint32_t lo = blk_pci_readl(bus, slot, func, (uint8_t)(0x10 + bar * 4));
    if (lo & 1) return (uint64_t)(lo & ~0x3u);           /* IO */
    uint64_t addr = (uint64_t)(lo & ~0xFu);
    if (((lo >> 1) & 3) == 2) {
        uint32_t hi = blk_pci_readl(bus, slot, func, (uint8_t)(0x10 + bar * 4 + 4));
        addr |= (uint64_t)hi << 32;
    }
    return addr;
}

void blk_pci_enable(uint8_t bus, uint8_t slot, uint8_t func) {
    uint32_t cmd = blk_pci_readl(bus, slot, func, 0x04);
    cmd |= 0x0006; /* memory space + bus master */
    blk_pci_writel(bus, slot, func, 0x04, cmd);
}
