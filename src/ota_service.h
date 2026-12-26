#ifndef OTA_SERVICE_H
#define OTA_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    OTA_STATE_IDLE = 0,
    OTA_STATE_RECEIVING,
    OTA_STATE_DONE,
    OTA_STATE_ERROR,
} ota_state_t;

void ota_service_init(void);
void ota_service_poll(void);

/* Start an OTA package upload of content_len bytes (package = 4KB header + body). */
bool ota_service_begin(uint32_t content_len);

/* Feed received package bytes. Returns 1 on complete success, 0 in progress, <0 on error. */
int ota_service_feed(const uint8_t *data, uint32_t len);

/* Call when all Content-Length bytes were received. Returns 0 if a complete package was accepted. */
int ota_service_finish(void);

void ota_service_abort(void);

ota_state_t ota_service_state(void);
uint32_t ota_service_received(void);
uint32_t ota_service_total(void);
int ota_service_last_error(void);
uint8_t ota_service_running_app(void);
uint32_t ota_service_current_version(void);

/* Reset the chip after delay_ms (allows the HTTP response to be transmitted first). */
void ota_service_request_reboot(uint32_t delay_ms);

#endif /* OTA_SERVICE_H */
