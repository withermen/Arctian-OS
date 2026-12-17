#ifndef ARCTIAN_AARCH64_FDT_H
#define ARCTIAN_AARCH64_FDT_H

#include <stdint.h>
#include <stddef.h>

#define FDT_MAGIC          0xD00DFEEDU
#define FDT_VERSION_MIN    17U
#define FDT_MAX_TOTALSIZE  (2U * 1024U * 1024U)

typedef enum {
    BOARD_RPI4 = 0,
    BOARD_RPI3 = 1,
    BOARD_RPI5 = 2,
    BOARD_QEMU_VIRT = 3,
    BOARD_GENERIC_ARM64 = 4,
    BOARD_MOBILE_ARM64 = 5
} arm64_board_id_t;

typedef struct {
    arm64_board_id_t board;
    const char      *board_name;
    const char      *display_name;
    uint64_t         periph_base;
    uint64_t         uart0_base;
    uint64_t         gicd_base;
    uint64_t         gicc_base;
    uint64_t         mbox_base;
} arm64_board_defaults_t;

typedef struct {
    int              valid;
    uint64_t         dtb_addr;
    uint32_t         totalsize;
    uint32_t         version;

    arm64_board_id_t board;
    char             board_name[32];
    char             compatible[128];
    char             model[128];
    char             bootargs[256];

    int              has_mem;
    uint64_t         mem_base;
    uint64_t         mem_size;

    int              has_uart0;
    uint64_t         uart0_base;

    int              has_gic;
    uint64_t         gicd_base;
    uint64_t         gicc_base;

    uint64_t         periph_base;
    uint64_t         mbox_base;

    int              has_simplefb;
    uint64_t         fb_base;
    uint64_t         fb_size;
    uint32_t         fb_width;
    uint32_t         fb_height;
    uint32_t         fb_stride;
    char             fb_format[16];
} fdt_info_t;

int fdt_init(uint64_t dtb_ptr);
const fdt_info_t *fdt_get_info(void);
const arm64_board_defaults_t *fdt_board_defaults(arm64_board_id_t board);
const char *fdt_board_name(arm64_board_id_t board);
const char *fdt_board_display_name(arm64_board_id_t board);
arm64_board_id_t fdt_classify_board(const char *compat, size_t len);

uint64_t fdt_get_periph_base(void);
uint64_t fdt_get_uart0_base(void);
uint64_t fdt_get_gicd_base(void);
uint64_t fdt_get_gicc_base(void);
uint64_t fdt_get_mbox_base(void);

#endif /* ARCTIAN_AARCH64_FDT_H */
