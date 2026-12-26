//
// Created by starry on 26-4-27.
//
/*
OLED显示屏驱动程序，适用于CH1115芯片的OLED显示屏，提供基本的初始化、清屏、显示字符串等功能。
I2C通信协议实现，支持多种显示模式和亮度调节，适用于嵌入式系统中的显示需求。
使用面向对象的设计方法，封装OLED显示屏的操作接口，简化了开发过程，提高了代码的可维护性和可扩展性。

*/
#include "ch1115.h"
#include "oledfont.h"
//#include <_mingw_stat64.h>
#include <string.h>

static struct ch1115_init_cmd init_cmds[] = {
    {0xAE, OLED_CMD}, // 关闭显示
    {0x00, OLED_CMD}, // 设置低列地址
    {0x10, OLED_CMD}, // 设置高列地址
    {0x40, OLED_CMD}, // 设置显示开始行
    {0x81, OLED_CMD}, // 设置对比度控制
    {0xCF, OLED_CMD}, // 建议的对比度值
    {0xA1, OLED_CMD}, // 设置段映射，0xA0左右反置，0xA1正常
    {0xC8, OLED_CMD}, // 设置COM扫描方向，0xC0上下反置，0xC8正常
    {0xA6, OLED_CMD}, // 设置正常显示
    {0xA8, OLED_CMD}, // 设置多路复用比率
    {0x3F, OLED_CMD}, // 建议的多路复用比率值
    {0xD3, OLED_CMD}, // 设置显示偏移
    {0x00, OLED_CMD}, // 建议的显示偏移值
    {0xD5, OLED_CMD}, // 设置显示时钟分频比/振荡器频率
    {0x80, OLED_CMD}, // 建议的显示时钟分频比/振荡器频率值
    {0xD9, OLED_CMD}, // 设置预充电周期
    {0xF1, OLED_CMD}, // 建议的预充电周期值
    {0xDA, OLED_CMD}, // 设置COM引脚硬件配置
    {0x12, OLED_CMD}, // 建议的COM引脚配置值
    {0xDB, OLED_CMD}, // 设置VCOMH电压倍率
    {0x30, OLED_CMD}, // 建议的VCOMH电压倍率值
    {0x20, OLED_CMD}, // 设置内存地址模式
    {0x02, OLED_CMD}, // 页地址模式（CH1115 仅支持页地址模式）
    {0x8D, OLED_CMD}, // 设置充电泵使能
    {0x14, OLED_CMD}, // 开启充电泵
    {0xAF, OLED_CMD}  // 打开显示

};
static uint8_t GRAM_BUFFER[OLED_HEIGHT / 8][OLED_WIDTH] __attribute__((aligned(64))) = {0}; // 显存缓冲区，128列x8页，每页8行
static void init();
static void refresh();
static void clear();
static void display_string(uint8_t x, uint8_t y, uint8_t *chr, uint8_t size1, uint8_t mode);
static void set_brightness(uint8_t brightness);
static void draw_point(uint8_t x, uint8_t y, uint8_t mode);
static void draw_line(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t mode);
static void draw_circle(uint8_t x, uint8_t y, uint8_t r);   
static void display_picture(uint8_t x, uint8_t y, uint8_t sizex, uint8_t sizey, uint8_t BMP[], uint8_t mode);
static struct ch1115 _instance = {
    .width = OLED_WIDTH,
    .height = OLED_HEIGHT,
    .i2c = NULL, // 需要在创建实例时传入I2C设备
    .init = init,
    .refresh = refresh,
    .clear = clear,
    .display_string = display_string,
    .display_picture = display_picture,
    .set_brightness = set_brightness,
    .buffer = GRAM_BUFFER
};  
struct ch1115 *ch1115_create(struct i2c_device *i2c) {
    _instance.i2c = i2c;
    return &_instance;
}
const uint8_t *ch1115_get_glyph_0806(char c) {
    if ((c < ' ') || (c > '~')) {
        c = ' ';
    }
    return asc2_0806[(uint8_t) c - ' '];
}

static void init() {
    for (size_t i = 0; i < sizeof(init_cmds) / sizeof(struct ch1115_init_cmd); i++) {
        _instance.i2c->write(init_cmds[i].data, init_cmds[i].cmd);
    }
}
static void refresh() {
    for (uint8_t page = 0; page < _instance.height / 8; page++) {
        _instance.i2c->write(0xB0 + page, OLED_CMD); // 设置页地址
        _instance.i2c->write(0x00, OLED_CMD); // 设置低列地址
        _instance.i2c->write(0x10, OLED_CMD); // 设置高列地址
        _instance.i2c->long_write(_instance.buffer[page], _instance.width, OLED_DATA); // 写入数据，清屏
    }
}
static void clear() {
    memset(_instance.buffer, 0x00, sizeof(GRAM_BUFFER)); // 清空显存缓冲区
    refresh(); // 刷新显示
}
static void draw_char(uint8_t x, uint8_t y, uint8_t chr, uint8_t size1, uint8_t mode) {
    uint8_t i, m, temp, size2, chr1;
	uint8_t x0 = x, y0 = y;
	if (size1 == 8)
		size2 = 6;
	else
		size2 = (size1 / 8 + ((size1 % 8) ? 1 : 0)) * (size1 / 2); // 得到字体一个字符对应点阵集所占的字节数
	chr1 = chr - ' ';											   // 计算偏移后的值
	for (i = 0; i < size2; i++)
	{
		if (size1 == 8)
		{
			temp = asc2_0806[chr1][i];
		} // 调用0806字体
		else if (size1 == 12)
		{
			temp = asc2_1206[chr1][i];
		} // 调用1206字体
		else if (size1 == 16)
		{
			temp = asc2_1608[chr1][i];
		} // 调用1608字体
		else if (size1 == 24)
		{
			temp = asc2_2412[chr1][i];
		} // 调用2412字体
		else
			return;
		for (m = 0; m < 8; m++)
		{
			if (temp & 0x01)
				draw_point(x, y, mode);
			else
				draw_point(x, y, !mode);
			temp >>= 1;
			y++;
		}
		x++;
		if ((size1 != 8) && ((x - x0) == size1 / 2))
		{
			x = x0;
			y0 = y0 + 8;
		}
		y = y0;
	}

}   
static void display_string(uint8_t x, uint8_t y, uint8_t *chr, uint8_t size1, uint8_t mode) {
	while ((*chr >= ' ') && (*chr <= '~')) // 判断是不是非法字符!
	{
		draw_char(x, y, *chr, size1, mode);
		if (size1 == 8)
			x += 6;
		else
			x += size1 / 2;
		chr++;
	}
}
static void set_brightness(uint8_t brightness) {
    _instance.i2c->write(0x81, brightness); // 设置对比度
}
static void draw_point(uint8_t x, uint8_t y, uint8_t mode) {
    if (x >= _instance.width || y >= _instance.height) {
        return; // 超出显示范围
    }
    uint8_t page = y / 8;
    uint8_t bit_position = y % 8;
    if (mode) {
        _instance.buffer[page][x] |= (1 << bit_position); // 设置点
    } else {
        _instance.buffer[page][x] &= ~(1 << bit_position); // 清除点
    }
}
static void draw_line(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t mode) {
    // 这里需要实现画线的算法，可以使用Bresenham算法等
    // 这部分代码会比较复杂，需要根据具体的需求来实现
}
static void draw_circle(uint8_t x, uint8_t y, uint8_t r) {
    // 这里需要实现画圆的算法，可以使用Midpoint Circle Algorithm等
    // 这部分代码会比较复杂，需要根据具体的需求来实现
}
static void display_picture(uint8_t x, uint8_t y, uint8_t sizex, uint8_t sizey, uint8_t BMP[], uint8_t mode)
{
	uint16_t j = 0;
	uint8_t i, n, temp, m;
	uint8_t x0 = x, y0 = y;
	sizey = sizey / 8 + ((sizey % 8) ? 1 : 0);
	for (n = 0; n < sizey; n++)
	{
		for (i = 0; i < sizex; i++)
		{
			temp = BMP[j];
			j++;
			for (m = 0; m < 8; m++)
			{
				if (temp & 0x01)
					draw_point(x, y, mode);
				else
					draw_point(x, y, !mode);
				temp >>= 1;
				y++;
			}
			x++;
			if ((x - x0) == sizex)
			{
				x = x0;
				y0 = y0 + 8;
			}
			y = y0;
		}
	}
}