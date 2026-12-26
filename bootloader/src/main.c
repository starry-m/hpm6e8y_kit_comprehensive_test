/*
 * HPM6E8Y KIT OTA second-stage bootloader (BOOTUSER, 0x80003000).
 *
 * BootROM boots this image through its boot header. The bootloader checks the
 * application headers in APP1 (0x80044000) and APP2 (0x80122000), verifies the
 * selected image hash when enabled, and jumps to the valid slot with the higher
 * version. APP2 is mapped to the APP1 virtual address by XPI REMAP, so both
 * slots run the same linked binary (entry 0x80045000).
 */
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "hpm_appheader.h"
#include "hpm_dflashmap.h"
#include "hpm_flash.h"
#include "hpm_ota.h"

static bool app_image_valid(uint8_t index, uint32_t app_addr, hpm_app_header_t *hdr)
{
    uint32_t max_body = (index == HPM_APP1) ? FLASH_USER_APP1_SIZE : FLASH_USER_APP2_SIZE;

    memset(hdr, 0, sizeof(*hdr));
    if (hpm_ota_get_header_info_of_app(index, hdr) < 0) {
        return false;
    }
    if (hdr->magic != HPM_APP_FILE_FLAG_MAGIC) {
        return false;
    }
    if (OTA_TYPE_BODY_GET(hdr->type) != OTA_TYPE_NORMAL_FIRMWARE) {
        return false;
    }
    if ((hdr->version == 0U) || (hdr->version == 0xFFFFFFFFU)) {
        return false;
    }
    if (hdr->len > (max_body - sizeof(hpm_app_header_t))) {
        return false;
    }
    if (hdr->hash_enable && hdr->pwr_hash) {
        if (hdr->len == 0U) {
            return false;
        }
        uint32_t body_addr = FLASH_ADDR_BASE + app_addr + sizeof(hpm_app_header_t);
        if (!hpm_ota_package_verify(body_addr, hdr->len, hdr)) {
            return false;
        }
    }
    return true;
}

int main(void)
{
    hpm_app_header_t h1;
    hpm_app_header_t h2;
    bool ok1;
    bool ok2;
    int selected = -1;

    board_init();

    if (hpm_flash_init() != 0) {
        printf("[boot] flash init failed\n");
        while (1) {
        }
    }

    ok1 = app_image_valid(HPM_APP1, FLASH_USER_APP1_ADDR, &h1);
    ok2 = app_image_valid(HPM_APP2, FLASH_USER_APP2_ADDR, &h2);

    printf("[boot] APP1 %s ver=%lu len=%lu | APP2 %s ver=%lu len=%lu\n",
           ok1 ? "OK" : "--", (unsigned long) h1.version, (unsigned long) h1.len,
           ok2 ? "OK" : "--", (unsigned long) h2.version, (unsigned long) h2.len);

    if (ok1 && ok2) {
        selected = (h2.version > h1.version) ? HPM_APP2 : HPM_APP1;
    } else if (ok1) {
        selected = HPM_APP1;
    } else if (ok2) {
        selected = HPM_APP2;
    }

    if (selected >= 0) {
        printf("[boot] jump APP%d (ver=%lu)\n", selected + 1,
               (unsigned long) ((selected == HPM_APP1) ? h1.version : h2.version));
        hpm_appindex_jump((uint8_t) selected);
    }

    printf("[boot] no valid application, waiting...\n");
    while (1) {
    }
    return 0;
}
