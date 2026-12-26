/*
 * CH1115 OLED (I2C2, PF02=SCL, PF03=SDA, 0x3C) status screen.
 */
#include "oled_app.h"
#include "ch1115.h"
#include "board.h"
#include "hpm_i2c.h"
#include <stdio.h>
#include <string.h>

#define OLED_TX_BUF_SIZE 128U

ATTR_PLACE_AT_NONCACHEABLE static uint8_t s_tx_buf[OLED_TX_BUF_SIZE];
static struct ch1115 *s_oled;
static struct i2c_device s_i2c_dev;
static hpm_i2c_context_t s_i2c_ctx;
static bool s_oled_ok = true;

static void oled_i2c_write(uint8_t data, uint8_t cmd)
{
    if (!s_oled_ok) {
        return;
    }
    s_tx_buf[0] = data;
    if (hpm_i2c_master_addr_write_blocking(&s_i2c_ctx, OLED_I2C_ADDRESS, cmd, 1,
                                           s_tx_buf, 1, 0xFFFFFFFFUL) != status_success) {
        s_oled_ok = false;
    }
}

static void oled_i2c_long_write(uint8_t *data, uint8_t length, uint8_t cmd)
{
    if (!s_oled_ok) {
        return;
    }
    memcpy(s_tx_buf, data, length);
    if (hpm_i2c_master_addr_write_blocking(&s_i2c_ctx, OLED_I2C_ADDRESS, cmd, 1,
                                           s_tx_buf, length, 0xFFFFFFFFUL) != status_success) {
        s_oled_ok = false;
    }
}

static uint8_t oled_i2c_read(uint8_t reg)
{
    (void) reg;
    return 0U;
}

void oled_app_init(void)
{
    s_i2c_dev.address = OLED_I2C_ADDRESS;
    s_i2c_dev.write = oled_i2c_write;
    s_i2c_dev.long_write = oled_i2c_long_write;
    s_i2c_dev.read = oled_i2c_read;

    board_init_i2c_clock(HPM_I2C2);
    init_i2c_pins(HPM_I2C2);

    hpm_i2c_get_default_init_context(&s_i2c_ctx);
    s_i2c_ctx.init_config.speed = i2c_speed_400khz;
    s_i2c_ctx.base = HPM_I2C2;
    if (hpm_i2c_initialize(&s_i2c_ctx) != status_success) {
        s_oled_ok = false;
        printf("[oled] I2C init failed\n");
        return;
    }

    s_oled = ch1115_create(&s_i2c_dev);
    s_oled->init();
    if (s_oled_ok) {
        s_oled->clear();
    }
    printf("[oled] %s\n", s_oled_ok ? "init ok" : "I2C write failed");
}

static void oled_line(uint8_t page, const char *text)
{
    s_oled->display_string(0, page * 8U, (uint8_t *) text, 8, 1);
}

void oled_app_show(const oled_status_t *st)
{
    char line[22];

    if (!s_oled_ok || (s_oled == NULL)) {
        return;
    }
    memset(s_oled->buffer, 0, (size_t) OLED_WIDTH * (OLED_HEIGHT / 8));

    oled_line(0, "HPM6E8Y KIT TEST");
    snprintf(line, sizeof(line), "Web:192.168.7.1");
    oled_line(1, line);
    snprintf(line, sizeof(line), "SDRAM:%s", !st->sdram_valid ? "WAIT" : (st->sdram_pass ? "PASS" : "FAIL"));
    oled_line(2, line);
    snprintf(line, sizeof(line), "CORE1:%s LINK:%s", st->core1_alive ? "ON" : "OFF", st->master_link ? "UP" : "DN");
    oled_line(3, line);
    snprintf(line, sizeof(line), "MASTER:%s SLV:%lu", st->master_started ? "RUN" : "STOP", (unsigned long) st->slave_count);
    oled_line(4, line);
    snprintf(line, sizeof(line), "WC:%lu/%lu", (unsigned long) st->wc_actual, (unsigned long) st->wc_expected);
    oled_line(5, line);
    snprintf(line, sizeof(line), "ESC:AL%u CAN:%s", (unsigned) st->slave_al_state,
             !st->can_valid ? "WAIT" : (st->can_pass ? "PASS" : "FAIL"));
    oled_line(6, line);
    if (st->temp_valid) {
        snprintf(line, sizeof(line), "TEMP:%ld.%ldC", (long) (st->temp_x10 / 10), (long) ((st->temp_x10 < 0 ? -(st->temp_x10 % 10) : (st->temp_x10 % 10))));
    } else {
        snprintf(line, sizeof(line), "TEMP:--.-C");
    }
    oled_line(7, line);
    s_oled->refresh();
}
