/* Arctian Mobile Shell (One UI 9 Liquid Frosted Glass) - No-SIM, No-Camera profili.
 *
 * Telefon / tablet ekranlari icin tamamen uyarlanabilir (480x800, 720x1600,
 * 1080x2400, 1440x3200) portrait-varsayilan, landscape-uyumlu One UI 9 kabugu:
 *   - Yogunluk/genislik uyarlanabilir ms_dp(dp) + notch/safe-area destegi
 *   - Ust durum cubugu: canli saat, #38BDF8 mavi gizlilik noktasi, Wi-Fi, pil (SIM yok)
 *   - Hero widget karti: dinamik saat/tarih + Arctian Mobile sistem saglik rozeti
 *   - 4 sutun dikey / 6 sutun yatay One UI 9 squircle uygulama izgarasi
 *   - Yuzen cam arama hapi ("Uygulama veya .WLF ara...")
 *   - Modern alt hareket gezinme cubugu (dock yok; Ana Ekran / Son Uygulamalar / Geri)
 */
#ifndef ARCTIAN_MOBILE_SHELL_H
#define ARCTIAN_MOBILE_SHELL_H

#include "lvgl.h"

#define ARCTIAN_MOBILE_HAS_SIM    0
#define ARCTIAN_MOBILE_HAS_CAMERA 0

/* Varsayilan guvenli alan (punch-hole / gesture cubugu). Derleme zamani
 * -DARCTIAN_MOBILE_SAFE_TOP=... veya settings.cfg ("mobile_safe_top" /
 * "mobile_safe_bottom") ile calisma zamaninda gecersiz kilinabilir. */
#ifndef ARCTIAN_MOBILE_SAFE_TOP
#define ARCTIAN_MOBILE_SAFE_TOP    (-1)
#endif
#ifndef ARCTIAN_MOBILE_SAFE_BOTTOM
#define ARCTIAN_MOBILE_SAFE_BOTTOM (-1)
#endif

/* Aktif ekran min(w, h) / 390dp tabanli uyarlanabilir olcek (dp -> piksel). */
int  ms_dp(int dp);

/* Etkin ust (notch/durum) ve alt (hareket cubugu) guvenli alan (piksel). */
int  mobile_shell_safe_top(void);
int  mobile_shell_safe_bottom(void);

/* Verilen ekran cozunurlugu dikey (portrait) moddaysa 1, degilse 0 doner. */
int  mobile_shell_is_portrait(int w, int h);

/* Verilen ekran (NULL ise lv_screen_active()) uzerine One UI 9 Mobil
 * Kabuk katmanini kurar. */
void mobile_shell_init_overlay(lv_obj_t *scr);

/* Ekran boyutu veya yon (portrait <-> landscape) degistiginde canli uyarlar. */
void mobile_shell_on_resize(lv_obj_t *scr, int w, int h);

/* Mobil durum cubugu, hero kart metrikleri ve acik pencere yerlesimini gunceller. */
void mobile_shell_tick(void);

/* Mobil kabuk katmanini temizler. */
void mobile_shell_destroy(void);

/* Mobil kabuk su an kurulu ve etkinse 1 doner. */
int  mobile_shell_is_active(void);

/* Etkin ust durum cubugunun alt kenari (safe_top + bar_h); etkin degilse 0. */
int  mobile_shell_status_h(void);

/* Etkin alt hareket gezinme cubugu yuksekligi (nav_h + safe_bot); etkin degilse 0. */
int  mobile_shell_nav_h(void);

/* Acik pencereleri ve ust/alt sistem cubuklarini aninda yeniden esitler. */
void mobile_shell_adapt_now(void);

/* Kilit ekrani acikken ust/alt sistem cubuklarini ve ana kabugu gizler/gosterir. */
void mobile_shell_set_locked(int locked);

/* Donanim tus olaylari (1 = Power wake, 2 = Volume Up, 3 = Volume Down, 4 = Power Menu). */
void mobile_shell_hw_event(int ev);

/* USB hata ayiklama baglantisi guvenlik onay penceresi (thread-safe). */
void mobile_shell_usb_auth_request(const char *host_id, const char *host_name);

/* Global ekran klavyesi (Arctian OS Mobile). */
void mobile_shell_kb_attach(lv_obj_t *ta);
void mobile_shell_kb_hide(void);
void mobile_shell_on_obj_event(lv_obj_t *obj, lv_event_code_t code);

/* Verilen .wlf paketini (/apps dizininden) dogrudan mobil kabuktan baslatir. */
int  wlf_launch_path(const char *path);
int  launch_wlf(const char *path);

#endif /* ARCTIAN_MOBILE_SHELL_H */
