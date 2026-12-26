/*
 * OTA download service (background APP1 <-> APP2 ping-pong upgrade).
 *
 * Uses HPM hpm_ota middleware: package layout is
 *   [0x1000-byte hpm_app_header_t][application body]
 * The running app downloads the package into the inactive slot via HTTP.
 * On completion the package hash is verified, the chip is reset and the
 * second-stage bootloader (BOOTUSER) boots the valid slot with the higher version
 * (APP2 is mapped to the APP1 virtual address by XPI REMAP).
 */
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "hpm_common.h"
#include "hpm_dflashmap.h"
#include "hpm_flash.h"
#include "hpm_ota.h"
#include "hpm_timer.h"
#include "ota_service.h"

#define OTA_CHUNK_SIZE 4096U

ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4) static uint8_t s_chunk[OTA_CHUNK_SIZE];

static bool s_flash_ready;
static bool s_active;
static ota_state_t s_state = OTA_STATE_IDLE;
static uint32_t s_total;
static uint32_t s_received;
static uint32_t s_chunk_len;
static int s_last_error;
static uint8_t s_running_app;
static uint32_t s_current_version;

static bool s_reboot_pending;
static uint32_t s_reboot_at_ms;

void ota_service_init(void)
{
    hpm_app_header_t hdr;

    hpm_timer_init();
    s_flash_ready = (hpm_flash_init() == 0);

    s_running_app = (uint8_t) hpm_ota_get_nowrunning_app();
    s_current_version = 0;
    if (s_flash_ready) {
        memset(&hdr, 0, sizeof(hdr));
        if (hpm_ota_get_header_info_of_app(s_running_app, &hdr) >= 0) {
            if (hdr.magic == HPM_APP_FILE_FLAG_MAGIC) {
                s_current_version = hdr.version;
            }
        }
    }
    printf("[ota] flash=%s, running APP%u, version=%lu\n",
           s_flash_ready ? "ok" : "fail",
           (unsigned) (s_running_app + 1U),
           (unsigned long) s_current_version);
}

bool ota_service_begin(uint32_t content_len)
{
    if (!s_flash_ready) {
        s_flash_ready = (hpm_flash_init() == 0);
        if (!s_flash_ready) {
            s_last_error = -100;
            s_state = OTA_STATE_ERROR;
            return false;
        }
    }
    if ((content_len < sizeof(hpm_app_header_t)) || (content_len > FLASH_USER_APP1_SIZE)) {
        s_last_error = -101;
        s_state = OTA_STATE_ERROR;
        return false;
    }

    s_total = content_len;
    s_received = 0;
    s_chunk_len = 0;
    s_last_error = 0;
    s_active = true;
    s_state = OTA_STATE_RECEIVING;
    return true;
}

int ota_service_feed(const uint8_t *data, uint32_t len)
{
    if (!s_active || (s_state != OTA_STATE_RECEIVING)) {
        return -1;
    }
    if ((data == NULL) || ((s_received + len) > s_total)) {
        s_last_error = -102;
        s_state = OTA_STATE_ERROR;
        s_active = false;
        return -2;
    }

    while (len > 0U) {
        uint32_t space = OTA_CHUNK_SIZE - s_chunk_len;
        uint32_t n = (len < space) ? len : space;

        memcpy(&s_chunk[s_chunk_len], data, n);
        s_chunk_len += n;
        s_received += n;
        data += n;
        len -= n;

        if ((s_chunk_len == OTA_CHUNK_SIZE) || (s_received == s_total)) {
            int ret = hpm_ota_auto_write(s_chunk, s_chunk_len, false);
            s_chunk_len = 0;
            if (ret < 0) {
                s_last_error = ret;
                s_state = OTA_STATE_ERROR;
                s_active = false;
                return -3;
            }
            if (ret == 1) {
                /* hpm_ota_auto_write returned 1 only when pack_offset reached full package length */
                if ((s_received != s_total) || (len != 0U)) {
                    s_last_error = -103;
                    s_state = OTA_STATE_ERROR;
                    s_active = false;
                    return -4;
                }
                s_state = OTA_STATE_DONE;
                s_active = false;
                return 1;
            }
        }
    }
    return 0;
}

int ota_service_finish(void)
{
    if (s_state == OTA_STATE_DONE) {
        return 0;
    }
    if (!s_active) {
        return (s_state == OTA_STATE_DONE) ? 0 : -1;
    }
    /* All Content-Length bytes arrived but hpm_ota did not see a full package */
    s_last_error = -104;
    s_state = OTA_STATE_ERROR;
    s_active = false;
    return -2;
}

void ota_service_abort(void)
{
    if (s_state == OTA_STATE_RECEIVING) {
        s_last_error = -105;
        s_state = OTA_STATE_ERROR;
    }
    s_active = false;
    s_chunk_len = 0;
}

void ota_service_poll(void)
{
    if (s_reboot_pending) {
        uint32_t now = hpm_timer_get_ms();
        if ((int32_t) (now - s_reboot_at_ms) >= 0) {
            s_reboot_pending = false;
            printf("[ota] rebooting to bootloader...\n");
            hpm_ota_soc_reset();
        }
    }
}

ota_state_t ota_service_state(void)
{
    return s_state;
}

uint32_t ota_service_received(void)
{
    return s_received;
}

uint32_t ota_service_total(void)
{
    return s_total;
}

int ota_service_last_error(void)
{
    return s_last_error;
}

uint8_t ota_service_running_app(void)
{
    return s_running_app;
}

uint32_t ota_service_current_version(void)
{
    return s_current_version;
}

void ota_service_request_reboot(uint32_t delay_ms)
{
    s_reboot_at_ms = hpm_timer_get_ms() + delay_ms;
    s_reboot_pending = true;
}
