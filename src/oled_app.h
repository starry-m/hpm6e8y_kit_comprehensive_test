#ifndef OLED_APP_H
#define OLED_APP_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool core1_alive;
    bool master_link;
    bool master_started;
    uint32_t slave_count;
    uint32_t wc_actual;
    uint32_t wc_expected;
    uint8_t slave_al_state;
    bool sdram_valid;
    bool sdram_pass;
    bool can_valid;
    bool can_pass;
    bool temp_valid;
    int32_t temp_x10;
} oled_status_t;

void oled_app_init(void);
void oled_app_poll(void);
void oled_app_show(const oled_status_t *st);

#endif /* OLED_APP_H */
