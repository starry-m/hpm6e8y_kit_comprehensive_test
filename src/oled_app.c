/*
 * CH1115 OLED (I2C2, PF02=SCL, PF03=SDA, 0x3C) status dashboard.
 *
 * 刷新路径：页地址模式 + I2C2/HDMA 链式描述符异步刷新
 *   root(1B: 控制字节 0x40) -> desc[page](128B: GRAM 的一页)
 * 单次 I2C 事务 129B（≤255B），整屏 8 页由状态机在主循环中连续推进。
 */
#include "oled_app.h"
#include "ch1115.h"
#include "board.h"
#include "hpm_i2c.h"
#include "hpm_i2c_drv.h"
#include "hpm_dmav2_drv.h"
#include "hpm_dmamux_drv.h"
#include "hpm_l1c_drv.h"
#include "hpm_clock_drv.h"
#include "hpm_mchtmr_drv.h"
#include <stdio.h>
#include <string.h>

#define OLED_TX_BUF_SIZE 128U
#define OLED_PAGES       (OLED_HEIGHT / 8U)
#define OLED_GRAM_SIZE   ((uint32_t) OLED_WIDTH * OLED_PAGES)
#define OLED_DMA_TXN_LEN (1U + OLED_WIDTH) /* 控制字节 0x40 + 一页 128B = 129B */

#define OLED_I2C_DMA           HPM_HDMA
#define OLED_I2C_DMA_CH        (0U)
#define OLED_I2C_DMAMUX        HPM_DMAMUX
#define OLED_I2C_DMA_SRC       HPM_DMA_SRC_I2C2
#define OLED_I2C_DMAMUX_CH     DMA_SOC_CHN_TO_DMAMUX_CHN(OLED_I2C_DMA, OLED_I2C_DMA_CH)
#define OLED_DMA_TIMEOUT_US    (100000UL)

ATTR_PLACE_AT_NONCACHEABLE_BSS static uint8_t s_tx_buf[OLED_TX_BUF_SIZE];
static struct ch1115 *s_oled;
static struct i2c_device s_i2c_dev;
static hpm_i2c_context_t s_i2c_ctx;
static bool s_oled_ok = true;

ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(DMA_LINKED_DESCRIPTOR_ALIGN) static dma_linked_descriptor_t s_oled_desc[OLED_PAGES];
ATTR_PLACE_AT_NONCACHEABLE_INIT static uint8_t s_oled_ctrl_byte = OLED_DATA;
static dma_channel_config_t s_oled_root_cfg;
static bool s_oled_dma_ready;
static bool s_oled_refresh_active;
static bool s_oled_page_busy;
static uint8_t s_oled_next_page;
static uint32_t s_oled_tc_count;
static uint64_t s_oled_dma_deadline;

/* diagnostics (readable by debugger) */
ATTR_PLACE_AT_NONCACHEABLE_BSS volatile uint32_t g_oled_dma_done_count;
ATTR_PLACE_AT_NONCACHEABLE_BSS volatile uint32_t g_oled_dma_page_count;
ATTR_PLACE_AT_NONCACHEABLE_BSS volatile uint32_t g_oled_dma_err_count;

/* -------------------------------------------------------------------------- */
/* Low level I2C callbacks + DMA refresh state machine                        */
/* -------------------------------------------------------------------------- */

static void oled_i2c_write(uint8_t data, uint8_t cmd)
{
    if (!s_oled_ok) {
        return;
    }
    s_tx_buf[0] = data;
    if (hpm_i2c_master_addr_write_blocking(&s_i2c_ctx, OLED_I2C_ADDRESS, cmd, 1,
                                           s_tx_buf, 1, 100UL) != status_success) {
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
                                           s_tx_buf, length, 100UL) != status_success) {
        s_oled_ok = false;
    }
}

static uint8_t oled_i2c_read(uint8_t reg)
{
    (void) reg;
    return 0U;
}

static bool oled_dma_init(void)
{
    dma_channel_config_t cfg;

    s_oled_ctrl_byte = OLED_DATA;
    g_oled_dma_done_count = 0;
    g_oled_dma_page_count = 0;
    g_oled_dma_err_count = 0;

    dmamux_config(OLED_I2C_DMAMUX, OLED_I2C_DMAMUX_CH, OLED_I2C_DMA_SRC, true);

    dma_default_channel_config(OLED_I2C_DMA, &cfg);
    cfg.src_width = DMA_TRANSFER_WIDTH_BYTE;
    cfg.dst_width = DMA_TRANSFER_WIDTH_BYTE;
    cfg.src_burst_size = DMA_NUM_TRANSFER_PER_BURST_1T;
    cfg.src_addr_ctrl = DMA_ADDRESS_CONTROL_INCREMENT;
    cfg.dst_addr_ctrl = DMA_ADDRESS_CONTROL_FIXED;
    cfg.src_mode = DMA_HANDSHAKE_MODE_NORMAL;
    cfg.dst_mode = DMA_HANDSHAKE_MODE_HANDSHAKE;
    cfg.dst_addr = (uint32_t) &HPM_I2C2->DATA;

    /* chain entry: 1-byte control prefix 0x40, followed by one page descriptor */
    s_oled_root_cfg = cfg;
    s_oled_root_cfg.src_addr = core_local_mem_to_sys_address(HPM_CORE0, (uint32_t) &s_oled_ctrl_byte);
    s_oled_root_cfg.size_in_byte = 1U;
    s_oled_root_cfg.linked_ptr = 0U;

    for (uint32_t page = 0; page < OLED_PAGES; page++) {
        dma_channel_config_t page_cfg = cfg;
        page_cfg.src_addr = core_local_mem_to_sys_address(HPM_CORE0, (uint32_t) &s_oled->buffer[page][0]);
        page_cfg.size_in_byte = OLED_WIDTH;
        page_cfg.linked_ptr = 0U;
        if (dma_config_linked_descriptor(OLED_I2C_DMA, &s_oled_desc[page], OLED_I2C_DMA_CH, &page_cfg) != status_success) {
            return false;
        }
    }
    return true;
}

static void oled_dma_abort(bool fatal)
{
    dma_disable_channel(OLED_I2C_DMA, OLED_I2C_DMA_CH);
    i2c_dma_disable(HPM_I2C2);
    i2c_clear_status(HPM_I2C2, I2C_STATUS_CMPL_MASK);
    s_oled_page_busy = false;
    s_oled_refresh_active = false;
    g_oled_dma_err_count++;
    if (fatal) {
        s_oled_ok = false;
    }
}

static bool oled_dma_begin_page(uint8_t page)
{
    uint8_t cmds[3] = { (uint8_t) (0xB0U + page), 0x00U, 0x10U }; /* page, column 0 */

    if (!s_oled_dma_ready || s_oled_page_busy || !s_oled_ok) {
        return false;
    }

    /* one short blocking transaction sets page/column (control byte 0x00 + 3 commands) */
    if (hpm_i2c_master_addr_write_blocking(&s_i2c_ctx, OLED_I2C_ADDRESS, OLED_CMD, 1,
                                           cmds, sizeof(cmds), 100UL) != status_success) {
        s_oled_ok = false;
        return false;
    }

    dma_disable_channel(OLED_I2C_DMA, OLED_I2C_DMA_CH);
    s_oled_root_cfg.linked_ptr = core_local_mem_to_sys_address(HPM_CORE0, (uint32_t) &s_oled_desc[page]);
    if (dma_setup_channel(OLED_I2C_DMA, OLED_I2C_DMA_CH, &s_oled_root_cfg, true) != status_success) {
        return false;
    }

    s_oled_tc_count = 0U;
    if (i2c_master_start_dma_write(HPM_I2C2, OLED_I2C_ADDRESS, OLED_DMA_TXN_LEN) != status_success) {
        dma_disable_channel(OLED_I2C_DMA, OLED_I2C_DMA_CH);
        i2c_dma_disable(HPM_I2C2);
        i2c_clear_status(HPM_I2C2, I2C_STATUS_CMPL_MASK);
        return false;
    }

    s_oled_page_busy = true;
    s_oled_dma_deadline = hpm_csr_get_core_cycle() +
        (uint64_t) clock_get_core_clock_ticks_per_us() * OLED_DMA_TIMEOUT_US;
    return true;
}

static void oled_dma_poll(void)
{
    uint32_t ch_status;

    if (!s_oled_page_busy) {
        return;
    }

    ch_status = dma_check_transfer_status(OLED_I2C_DMA, OLED_I2C_DMA_CH);
    if (ch_status & DMA_CHANNEL_STATUS_TC) {
        s_oled_tc_count++;
    }
    if (ch_status & (DMA_CHANNEL_STATUS_ERROR | DMA_CHANNEL_STATUS_ABORT)) {
        oled_dma_abort(false);
        return;
    }

    if ((i2c_get_status(HPM_I2C2) & I2C_STATUS_CMPL_MASK) && (s_oled_tc_count > 0U)) {
        i2c_clear_status(HPM_I2C2, I2C_STATUS_CMPL_MASK);
        i2c_dma_disable(HPM_I2C2);
        dma_disable_channel(OLED_I2C_DMA, OLED_I2C_DMA_CH);
        s_oled_page_busy = false;
        g_oled_dma_page_count++;

        s_oled_next_page++;
        if (s_oled_next_page >= OLED_PAGES) {
            s_oled_refresh_active = false;
            g_oled_dma_done_count++;
        } else if (!oled_dma_begin_page(s_oled_next_page)) {
            oled_dma_abort(false);
        }
    } else if (hpm_csr_get_core_cycle() > s_oled_dma_deadline) {
        oled_dma_abort(false);
    }
}

void oled_app_poll(void)
{
    oled_dma_poll();
}

/* -------------------------------------------------------------------------- */
/* Monochrome drawing primitives                                              */
/* -------------------------------------------------------------------------- */

static inline void oled_px(int16_t x, int16_t y, bool on)
{
    if ((x < 0) || (x >= OLED_WIDTH) || (y < 0) || (y >= OLED_HEIGHT)) {
        return;
    }
    uint8_t mask = (uint8_t) (1U << (y & 7));
    if (on) {
        s_oled->buffer[y >> 3][x] |= mask;
    } else {
        s_oled->buffer[y >> 3][x] &= (uint8_t) ~mask;
    }
}

static void oled_hline(int16_t x, int16_t y, int16_t w, bool on)
{
    for (int16_t i = 0; i < w; i++) {
        oled_px(x + i, y, on);
    }
}

static void oled_vline(int16_t x, int16_t y, int16_t h, bool on)
{
    for (int16_t i = 0; i < h; i++) {
        oled_px(x, y + i, on);
    }
}

static void oled_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on)
{
    for (int16_t row = 0; row < h; row++) {
        oled_hline(x, y + row, w, on);
    }
}

static void oled_fill_round_rect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, bool on)
{
    oled_fill_rect(x, y, w, h, on);
    if (on && (r >= 1)) {
        oled_px(x, y, false);
        oled_px(x + w - 1, y, false);
        oled_px(x, y + h - 1, false);
        oled_px(x + w - 1, y + h - 1, false);
    }
    if (on && (r >= 2)) {
        oled_px(x + 1, y, false);
        oled_px(x + w - 2, y, false);
        oled_px(x, y + 1, false);
        oled_px(x + w - 1, y + 1, false);
        oled_px(x + 1, y + h - 1, false);
        oled_px(x + w - 2, y + h - 1, false);
        oled_px(x, y + h - 2, false);
        oled_px(x + w - 1, y + h - 2, false);
    }
}

static void oled_round_rect_outline(int16_t x, int16_t y, int16_t w, int16_t h, bool on)
{
    oled_hline(x + 1, y, w - 2, on);
    oled_hline(x + 1, y + h - 1, w - 2, on);
    oled_vline(x, y + 1, h - 2, on);
    oled_vline(x + w - 1, y + 1, h - 2, on);
}

static void oled_fill_circle(int16_t cx, int16_t cy, int16_t r, bool on)
{
    for (int16_t dy = -r; dy <= r; dy++) {
        for (int16_t dx = -r; dx <= r; dx++) {
            if ((dx * dx + dy * dy) <= (r * r)) {
                oled_px(cx + dx, cy + dy, on);
            }
        }
    }
}

static int16_t oled_text_width(const char *s)
{
    return (int16_t) (strlen(s) * 6U);
}

static void oled_draw_text(int16_t x, int16_t y, const char *s, bool on)
{
    while (*s != '\0') {
        if (x >= OLED_WIDTH) {
            break;
        }
        if ((x + 6) > 0) {
            const uint8_t *glyph = ch1115_get_glyph_0806(*s);
            for (int16_t col = 0; col < 6; col++) {
                uint8_t bits = glyph[col];
                for (int16_t row = 0; row < 8; row++) {
                    bool lit = (bits & (1U << row)) ? on : !on;
                    oled_px(x + col, y + row, lit);
                }
            }
        }
        x += 6;
        s++;
    }
}

static void oled_draw_text_centered(int16_t x, int16_t y, int16_t w, const char *s, bool on)
{
    int16_t tx = x + (w - oled_text_width(s)) / 2;
    oled_draw_text(tx, y, s, on);
}

static void oled_badge(int16_t x, int16_t y, int16_t w, int16_t h, const char *text, bool filled)
{
    if (filled) {
        oled_fill_round_rect(x, y, w, h, 2, true);
        oled_draw_text_centered(x, y + 1, w, text, false);
    } else {
        oled_round_rect_outline(x, y, w, h, true);
        oled_draw_text_centered(x, y + 1, w, text, true);
    }
}

/* -------------------------------------------------------------------------- */
/* Icons and animated widgets                                                 */
/* -------------------------------------------------------------------------- */

/* Header heartbeat waveform (scrolling). Offset in pixels, baseline = 5. */
static const int8_t s_ecg_pat[32] = {
    0, 0, 0, 0, 0, 0, -1, -1,
    0, 0, 1, 0, -3, 3, 0, 0,
    -1, -1, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0
};

static void oled_draw_header(uint32_t now_ms)
{
    int16_t baseline = 5;
    int16_t prev_y = baseline;
    uint32_t phase = (now_ms / 35U) & 31U;

    oled_fill_rect(0, 0, OLED_WIDTH, 10, true);
    oled_draw_text(3, 1, "HPM6E8Y", false);

    for (int16_t x = 52; x <= 126; x++) {
        uint32_t idx = ((uint32_t) x + phase) & 31U;
        int16_t y = baseline + s_ecg_pat[idx];
        int16_t y0 = prev_y;
        int16_t y1 = y;
        if (y0 > y1) {
            int16_t t = y0;
            y0 = y1;
            y1 = t;
        }
        for (int16_t yy = y0; yy <= y1; yy++) {
            oled_px(x, yy, false);
        }
        prev_y = y;
    }
}

static void oled_draw_master_icon(int16_t cx, int16_t cy, bool running, uint32_t now_ms)
{
    static const int8_t pts[8][2] = {
        { 0, -5 }, { 4, -4 }, { 5, 0 }, { 4, 4 },
        { 0, 5 }, { -4, 4 }, { -5, 0 }, { -4, -4 }
    };

    if (!running) {
        /* pause symbol */
        oled_fill_rect(cx - 3, cy - 4, 2, 9, true);
        oled_fill_rect(cx + 1, cy - 4, 2, 9, true);
        return;
    }

    uint32_t head = (now_ms / 70U) & 7U;
    for (uint32_t k = 0; k < 5; k++) {
        uint32_t idx = (head + k) & 7U;
        int16_t x = cx + pts[idx][0];
        int16_t y = cy + pts[idx][1];
        if (k == 0U) {
            oled_fill_rect(x - 1, y - 1, 3, 3, true);
        } else if (k <= 2U) {
            oled_fill_rect(x - 1, y - 1, 2, 2, true);
        } else {
            oled_px(x, y, true);
        }
    }
}

static void oled_draw_link_bars(int16_t x, int16_t bottom_y, bool link_up, uint32_t now_ms)
{
    static const uint8_t heights[4] = { 2, 4, 6, 8 };
    uint8_t lit = link_up ? (uint8_t) (1U + ((now_ms / 250U) & 3U)) : 0U;

    for (int i = 0; i < 4; i++) {
        int16_t bx = x + (int16_t) (i * 3);
        if (i < (int) lit) {
            oled_fill_rect(bx, bottom_y - heights[i] + 1, 2, heights[i], true);
        } else {
            oled_hline(bx, bottom_y, 2, true);
        }
    }
}

static void oled_draw_chip_icon(int16_t x, int16_t y)
{
    static const uint8_t bmp[8] = {
        0x2A, 0x7E, 0x42, 0x5A, 0x5A, 0x42, 0x7E, 0x2A
    };
    for (int16_t row = 0; row < 8; row++) {
        for (int16_t col = 0; col < 8; col++) {
            if (bmp[row] & (1U << col)) {
                oled_px(x + col, y + row, true);
            }
        }
    }
}

static void oled_draw_can_icon(int16_t x, int16_t y)
{
    /* two nodes connected by a bus */
    oled_fill_rect(x, y + 2, 2, 4, true);
    oled_fill_rect(x + 6, y + 2, 2, 4, true);
    oled_hline(x + 2, y + 3, 4, true);
    oled_hline(x + 2, y + 4, 4, true);
}

static void oled_draw_temp_icon(int16_t x, int16_t y, bool valid, int32_t temp_x10)
{
    /* tube: 3px wide, bulb: filled circle */
    oled_hline(x + 2, y, 3, true);
    oled_vline(x + 2, y, 5, true);
    oled_vline(x + 4, y, 5, true);
    oled_fill_circle(x + 3, y + 5, 2, true);

    if (valid) {
        int32_t t = temp_x10;
        if (t < 0) {
            t = 0;
        }
        if (t > 800) {
            t = 800;
        }
        int16_t level = (int16_t) (1 + ((t * 3) / 800)); /* 1..4 rows */
        oled_fill_rect(x + 3, y + 5 - level, 1, level, true);
    }
}

/* -------------------------------------------------------------------------- */
/* Dashboard layout                                                           */
/* -------------------------------------------------------------------------- */

static void oled_draw_master(const oled_status_t *st, uint32_t now_ms)
{
    char l2[32];
    int32_t fillw = 0;

    oled_draw_master_icon(8, 20, st->master_started, now_ms);
    oled_draw_text(18, 11, "ECAT MASTER", true);
    oled_badge(100, 10, 28, 10, st->master_started ? "RUN" : "STOP", st->master_started);

    snprintf(l2, sizeof(l2), "SLV %lu  WC %lu/%lu",
             (unsigned long) st->slave_count,
             (unsigned long) st->wc_actual,
             (unsigned long) st->wc_expected);
    oled_draw_text(18, 20, l2, true);
    oled_draw_link_bars(115, 27, st->master_link, now_ms);

    if (st->wc_expected > 0U) {
        int32_t total = (int32_t) st->wc_expected;
        int32_t actual = (int32_t) st->wc_actual;
        if (actual < 0) {
            actual = 0;
        }
        fillw = (actual * 110) / total;
        if (fillw > 110) {
            fillw = 110;
        }
        if (fillw > 0) {
            oled_fill_rect(18, 29, (int16_t) fillw, 2, true);
            if (st->master_started && (fillw > 4)) {
                /* moving notch: subtle data-flow shimmer */
                int16_t gap = (int16_t) ((now_ms / 30U) % (uint32_t) fillw);
                oled_fill_rect(18 + gap, 29, 1, 2, false);
            }
        }
    }
}

static const char *oled_status_text(bool valid, bool pass)
{
    if (!valid) {
        return "WAIT";
    }
    return pass ? "PASS" : "FAIL";
}

static void oled_draw_tiles(const oled_status_t *st, uint32_t now_ms)
{
    char temp_txt[16];
    const char *sdram_txt = oled_status_text(st->sdram_valid, st->sdram_pass);
    const char *can_txt = oled_status_text(st->can_valid, st->can_pass);
    bool blink = ((now_ms / 250U) & 1U) != 0U;

    if (st->temp_valid) {
        int32_t t = st->temp_x10;
        snprintf(temp_txt, sizeof(temp_txt), "%ld.%ldC",
                 (long) (t / 10), (long) ((t < 0) ? -(t % 10) : (t % 10)));
    } else {
        snprintf(temp_txt, sizeof(temp_txt), "--.-C");
    }

    /* dashed vertical tile dividers */
    for (int16_t y = 34; y <= 52; y++) {
        if (((y - 34) & 3) < 2) {
            oled_px(42, y, true);
            oled_px(85, y, true);
        }
    }

    /* SDRAM tile */
    oled_draw_chip_icon(1, 34);
    oled_draw_text(10, 34, "SDRAM", true);
    bool sdram_filled = (st->sdram_valid && st->sdram_pass) ||
                        (st->sdram_valid && !st->sdram_pass && blink);
    oled_badge(3, 43, 36, 10, sdram_txt, sdram_filled);

    /* CAN tile */
    oled_draw_can_icon(50, 34);
    oled_draw_text(59, 34, "CAN", true);
    bool can_filled = (st->can_valid && st->can_pass) ||
                      (st->can_valid && !st->can_pass && blink);
    oled_badge(46, 43, 36, 10, can_txt, can_filled);

    /* Temperature tile */
    oled_draw_temp_icon(90, 34, st->temp_valid, st->temp_x10);
    oled_draw_text(99, 34, "TEMP", true);
    oled_badge(89, 43, 36, 10, temp_txt, st->temp_valid);
}

static void oled_draw_ticker(const oled_status_t *st, uint32_t now_ms)
{
    char buf[192];
    char temp_txt[16];

    if (st->temp_valid) {
        int32_t t = st->temp_x10;
        snprintf(temp_txt, sizeof(temp_txt), "%ld.%ldC",
                 (long) (t / 10), (long) ((t < 0) ? -(t % 10) : (t % 10)));
    } else {
        snprintf(temp_txt, sizeof(temp_txt), "--.-C");
    }

    snprintf(buf, sizeof(buf),
             "  HPM6E8Y KIT  *  ECAT %s  *  SLV %lu  *  WC %lu/%lu  *  ESC AL%u  *  SDRAM %s  *  CAN 8CH %s  *  TEMP %s  *  WEB 192.168.7.1  *",
             st->master_started ? "RUN" : "STOP",
             (unsigned long) st->slave_count,
             (unsigned long) st->wc_actual,
             (unsigned long) st->wc_expected,
             (unsigned) st->slave_al_state,
             oled_status_text(st->sdram_valid, st->sdram_pass),
             oled_status_text(st->can_valid, st->can_pass),
             temp_txt);

    int16_t width = oled_text_width(buf);
    if (width <= 0) {
        return;
    }
    int16_t offset = (int16_t) ((now_ms / 35U) % (uint32_t) width);
    oled_draw_text((int16_t) (-offset), 56, buf, true);
    oled_draw_text((int16_t) (width - offset), 56, buf, true);
}

static void oled_render_dashboard(const oled_status_t *st, uint32_t now_ms)
{
    memset(s_oled->buffer, 0, (size_t) OLED_WIDTH * (OLED_HEIGHT / 8));

    oled_draw_header(now_ms);

    /* divider between master block and tiles */
    for (int16_t x = 0; x < OLED_WIDTH; x++) {
        if ((x & 3) < 2) {
            oled_px(x, 32, true);
        }
    }

    oled_draw_master(st, now_ms);
    oled_draw_tiles(st, now_ms);

    /* divider above ticker */
    for (int16_t x = 0; x < OLED_WIDTH; x++) {
        if ((x & 3) < 2) {
            oled_px(x, 54, true);
        }
    }

    oled_draw_ticker(st, now_ms);
}

/* -------------------------------------------------------------------------- */
/* Public API                                                                 */
/* -------------------------------------------------------------------------- */

static uint32_t oled_now_ms(void)
{
    static uint64_t t0;
    uint32_t freq = clock_get_frequency(clock_mchtmr0);
    uint64_t now = mchtmr_get_count(HPM_MCHTMR);
    if (t0 == 0ULL) {
        t0 = now;
    }
    return (uint32_t) (((now - t0) * 1000ULL) / freq);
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
    if (s_oled_ok) {
        s_oled_dma_ready = oled_dma_init();
    }
    printf("[oled] %s, refresh=%s\n", s_oled_ok ? "init ok" : "I2C write failed",
           s_oled_dma_ready ? "chained-DMA" : "blocking");
}

void oled_app_show(const oled_status_t *st)
{
    if (!s_oled_ok || (s_oled == NULL)) {
        return;
    }
    /* advance in-flight page transfer; skip this update if a frame is still being sent */
    oled_dma_poll();
    if (s_oled_refresh_active || s_oled_page_busy) {
        return;
    }

    oled_render_dashboard(st, oled_now_ms());

    if (!s_oled_dma_ready) {
        s_oled->refresh();
        return;
    }

    if (l1c_dc_is_enabled()) {
        l1c_dc_writeback((uint32_t) s_oled->buffer, OLED_GRAM_SIZE);
    }
    s_oled_next_page = 0U;
    s_oled_refresh_active = true;
    if (!oled_dma_begin_page(0U)) {
        oled_dma_abort(false);
        /* fallback to blocking refresh if DMA setup failed */
        if (s_oled_ok) {
            s_oled->refresh();
        }
    }
}
