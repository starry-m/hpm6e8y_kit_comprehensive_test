#ifndef APP_API_H
#define APP_API_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t uptime_ms;

    /* Core1 CherryECAT master status */
    bool core1_alive;
    bool master_link;
    bool master_scan_done;
    bool master_started;
    uint32_t master_slave_count;
    uint32_t master_phase;
    uint32_t master_wc_actual;
    uint32_t master_wc_expected;
    uint32_t master_pdo_in;
    uint32_t master_pdo_out;
    uint32_t master_pdo_out_cmd;
    uint32_t master_slave_state;
    uint32_t master_slave_vendor;
    uint32_t master_slave_product;
    uint32_t master_timeouts;
    uint32_t master_corrupted;
    int32_t  master_init_result;
    int32_t  master_start_result;

    /* ESC slave (on-chip ESC + SSC) */
    uint8_t  esc_al_state;
    uint16_t esc_input_size;
    uint16_t esc_output_size;
    uint32_t esc_input_value;
    uint32_t esc_output_value;
    bool     esc_first_outputs;

    /* SDRAM test */
    bool     sdram_valid;
    bool     sdram_pass;
    uint32_t sdram_first_error_addr;
    uint32_t sdram_expected;
    uint32_t sdram_actual;
    uint32_t sdram_ms;
    uint32_t sdram_kbps;
    uint32_t sdram_runs;
    bool     sdram_busy;

    /* On-chip temperature sensor */
    bool     temp_valid;
    int32_t  temp_c_x10;

    /* CAN pair test */
    bool     can_valid;
    bool     can_pass;
    uint8_t  can_a;
    uint8_t  can_b;
    uint32_t can_passed;
    uint32_t can_total;
    bool     can_busy;
} app_status_t;

void app_status_get(app_status_t *st);
void app_request_sdram_test(void);
void app_request_can_test(uint8_t a, uint8_t b);
void app_request_master_cmd(uint32_t cmd);
void app_set_pdo_out(uint32_t value);

#endif /* APP_API_H */
