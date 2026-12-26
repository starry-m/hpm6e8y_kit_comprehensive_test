//
// Created by starry on 26-4-27.
//

#ifndef INC_5E3Y_TINY_COMPREHENSIVE_TEST_CH1115_H
#define INC_5E3Y_TINY_COMPREHENSIVE_TEST_CH1115_H

#include <stdint.h>
#include <stdio.h>

#define OLED_CMD 0x00  // 写命令
#define OLED_DATA 0x40 // 写数据
#define OLED_I2C_ADDRESS 0x3C // OLED显示屏的I2C地址
#define OLED_WIDTH 128
#define OLED_HEIGHT 64

/*初始化命令列表结构体定义*/
struct ch1115_init_cmd {
    uint8_t data;
    uint8_t cmd;
};

struct i2c_device {
    uint8_t address;
    void (*write)(uint8_t data, uint8_t cmd);
    void (*long_write)(uint8_t *data, uint8_t length, uint8_t cmd);
    uint8_t (*read)(uint8_t reg);
};

struct ch1115 {
    uint8_t height;
    uint8_t width;
    struct i2c_device *i2c;
    uint8_t (*buffer)[OLED_WIDTH]; // 显存缓冲区: 每页 OLED_WIDTH 字节
    void (*init)(void);
    void (*refresh)(void);
    void (*clear)(void);
    void (*display_string)(uint8_t x, uint8_t y, uint8_t *chr, uint8_t size1, uint8_t mode);
    void (*display_picture)(uint8_t x, uint8_t y, uint8_t sizex, uint8_t sizey, uint8_t BMP[], uint8_t mode);
    void (*set_brightness)(uint8_t brightness);
};
struct ch1115 *ch1115_create(struct i2c_device *i2c);
const uint8_t *ch1115_get_glyph_0806(char c);

#endif // INC_5E3Y_TINY_COMPREHENSIVE_TEST_CH1115_H
