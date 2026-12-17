/* Tiny static ARMv7 Stage-1 PID 1 bootloader for Arctian OS Mobile (MT6580).
 * Keeps initramfs < 100 KB so MT6580 LK always unpacks rootfs cleanly.
 * Mounts /system (mmcblk0p21) and /userdata (mmcblk0p23), creates /dev nodes,
 * and execs /system/arctian_init (or /userdata/local/tmp/arctian_init for RAM test).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

/* Pre-libc PID 1 bootstrap (--wrap=__libc_init) so Bionic never aborts
 * before main() if /dev/null is missing on early kernel devtmpfs. */
#if defined(__arm__)
#define RAW_NR_getpid 20
#define RAW_NR_mkdir  39
#define RAW_NR_mount  21
#define RAW_NR_mknod  14
#define RAW_NR_open   5
#define RAW_NR_close  6

__attribute__((noinline))
static long raw_sys0(long nr) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0");
    __asm__ volatile("svc #0" : "=r"(r0) : "r"(r7) : "memory");
    return r0;
}

__attribute__((noinline))
static long raw_sys2(long nr, long a0, long a1) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a0;
    register long r1 __asm__("r1") = a1;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
    return r0;
}

__attribute__((noinline))
static long raw_sys3(long nr, long a0, long a1, long a2) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a0;
    register long r1 __asm__("r1") = a1;
    register long r2 __asm__("r2") = a2;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

__attribute__((noinline))
static long raw_sys5(long nr, long a0, long a1, long a2, long a3, long a4) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a0;
    register long r1 __asm__("r1") = a1;
    register long r2 __asm__("r2") = a2;
    register long r3 __asm__("r3") = a3;
    register long r4 __asm__("r4") = a4;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r7)
                     : "memory");
    return r0;
}

extern void __real___libc_init(void *raw_args, void (*onexit)(void),
                               int (*slingshot)(int, char **, char **),
                               const void *structors);

void __wrap___libc_init(void *raw_args, void (*onexit)(void),
                        int (*slingshot)(int, char **, char **),
                        const void *structors) {
    if (raw_sys0(RAW_NR_getpid) == 1) {
        raw_sys2(RAW_NR_mkdir, (long)"/dev", 0755);
        long rc = raw_sys5(RAW_NR_mount, (long)"devtmpfs", (long)"/dev",
                           (long)"devtmpfs", 0, 0);
        if (rc < 0) {
            raw_sys3(RAW_NR_mknod, (long)"/dev/null", S_IFCHR | 0666, (1L << 8) | 3L);
            raw_sys3(RAW_NR_mknod, (long)"/dev/console", S_IFCHR | 0600, (5L << 8) | 1L);
            raw_sys3(RAW_NR_mknod, (long)"/dev/kmsg", S_IFCHR | 0644, (1L << 8) | 11L);
        }
        long nfd = raw_sys3(RAW_NR_open, (long)"/dev/null", O_RDWR, 0);
        if (nfd >= 0 && nfd > 2) {
            raw_sys2(RAW_NR_close, nfd, 0);
        }
    }
    __real___libc_init(raw_args, onexit, slingshot, structors);
}
#endif

static int s_kmsg = -1;

static void klog(const char *s) {
    if (s_kmsg >= 0) {
        ssize_t r = write(s_kmsg, s, strlen(s));
        (void)r;
    }
}

static void mk_dev_nodes(void) {
    mkdir("/proc", 0755);
    mount("proc", "/proc", "proc", 0, NULL);
    mkdir("/sys", 0755);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mkdir("/dev", 0755);
    if (mount("devtmpfs", "/dev", "devtmpfs", 0, NULL) != 0) {
        mount("tmpfs", "/dev", "tmpfs", 0, "mode=0755");
    }

    mknod("/dev/null",    S_IFCHR | 0666, (dev_t)((1U << 8) | 3U));
    mknod("/dev/zero",    S_IFCHR | 0666, (dev_t)((1U << 8) | 5U));
    mknod("/dev/urandom", S_IFCHR | 0666, (dev_t)((1U << 8) | 9U));
    mknod("/dev/kmsg",    S_IFCHR | 0660, (dev_t)((1U << 8) | 11U));
    mknod("/dev/console", S_IFCHR | 0600, (dev_t)((5U << 8) | 1U));

    mkdir("/dev/graphics", 0755);
    mknod("/dev/graphics/fb0", S_IFCHR | 0666, (dev_t)((29U << 8) | 0U));
    mknod("/dev/fb0",          S_IFCHR | 0666, (dev_t)((29U << 8) | 0U));

    mkdir("/dev/input", 0755);
    for (unsigned i = 0; i < 8; i++) {
        char p[32];
        snprintf(p, sizeof(p), "/dev/input/event%u", i);
        mknod(p, S_IFCHR | 0666, (dev_t)((13U << 8) | (64U + i)));
    }

    mkdir("/dev/block", 0755);
    mknod("/dev/block/mmcblk0",    S_IFBLK | 0660, (dev_t)((179U << 8) | 0U));
    mknod("/dev/block/mmcblk0p21", S_IFBLK | 0660, (dev_t)((179U << 8) | 21U)); /* system */
    mknod("/dev/block/mmcblk0p22", S_IFBLK | 0660, (dev_t)((179U << 8) | 22U)); /* cache */
    mknod("/dev/block/mmcblk0p23", S_IFBLK | 0660, (dev_t)((179U << 8) | 23U)); /* userdata */
    mknod("/dev/block/mmcblk0p14", S_IFBLK | 0660, (dev_t)((179U << 8) | 14U)); /* vendor */

    s_kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    klog("<6>[arctian-stage1] PID 1 alive, dev nodes created\n");
}

static void fb_splash_color(uint32_t xrgb) {
    /* Turn on backlight */
    int bfd = open("/sys/class/leds/lcd-backlight/brightness", O_WRONLY);
    if (bfd >= 0) {
        ssize_t r = write(bfd, "200", 3);
        (void)r;
        close(bfd);
    }
    int fd = open("/dev/graphics/fb0", O_RDWR);
    if (fd < 0) fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) {
        klog("<3>[arctian-stage1] fb0 open failed\n");
        return;
    }
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) == 0 && ioctl(fd, FBIOGET_FSCREENINFO, &fi) == 0) {
        ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK);
        vi.xoffset = 0;
        vi.yoffset = 0;
        ioctl(fd, FBIOPAN_DISPLAY, &vi);
        size_t mlen = fi.smem_len ? fi.smem_len : (size_t)fi.line_length * vi.yres;
        uint8_t *m = mmap(NULL, mlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m != MAP_FAILED && vi.bits_per_pixel == 32) {
            uint32_t px = xrgb | 0xFF000000u;
            for (uint32_t y = 0; y < vi.yres; y++) {
                uint32_t *row = (uint32_t *)(m + (size_t)y * fi.line_length);
                for (uint32_t x = 0; x < vi.xres; x++) row[x] = px;
            }
            ioctl(fd, FBIOPAN_DISPLAY, &vi);
            munmap(m, mlen);
        }
    }
    close(fd);
}

static int try_mount(const char *dev, const char *mnt, unsigned long flags) {
    mkdir(mnt, 0755);
    static const char *const fs[] = { "ext4", "f2fs" };
    for (int retry = 0; retry < 30; retry++) {
        for (int i = 0; i < 2; i++) {
            if (mount(dev, mnt, fs[i], flags, NULL) == 0) return 0;
        }
        usleep(100000);
    }
    return -1;
}

int main(void) {
    mk_dev_nodes();
    fb_splash_color(0x0B0F19); /* Dark Arctian splash */

    int sys_ok = try_mount("/dev/block/mmcblk0p21", "/system", 0);
    if (sys_ok == 0) klog("<6>[arctian-stage1] /system mounted\n");
    else             klog("<4>[arctian-stage1] /system mount failed\n");

    int ud_ok = try_mount("/dev/block/mmcblk0p23", "/userdata", 0);
    if (ud_ok == 0) klog("<6>[arctian-stage1] /userdata mounted\n");
    else            klog("<4>[arctian-stage1] /userdata mount failed\n");

    static const char *const k_targets[] = {
        "/system/arctian_init",
        "/userdata/local/tmp/arctian_init",
        "/userdata/arctian_init",
    };

    for (int i = 0; i < 3; i++) {
        if (access(k_targets[i], X_OK) == 0) {
            char msg[160];
            snprintf(msg, sizeof(msg), "<6>[arctian-stage1] execve %s\n", k_targets[i]);
            klog(msg);
            char *argv[] = { (char *)k_targets[i], NULL };
            char *envp[] = { "PATH=/system/bin:/sbin:/bin", "HOME=/userdata/arctian", NULL };
            execve(k_targets[i], argv, envp);
            snprintf(msg, sizeof(msg), "<3>[arctian-stage1] execve failed errno=%d\n", errno);
            klog(msg);
        }
    }

    klog("<3>[arctian-stage1] NO arctian_init found -> rebooting to fastboot!\n");
    fb_splash_color(0x3B82F6);
    sleep(1);
    sync();
    syscall(SYS_reboot, 0xfee1dead, 672274793, 0xa1b2c3d4, "bootloader");
    for (;;) sleep(60);
    return 0;
}
