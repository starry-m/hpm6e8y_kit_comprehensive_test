/*
 * 8-channel MCAN pair test (adapted from samples/drivers/mcan_pair_test).
 * Selected pair must be wired together (CANH-CANH, CANL-CANL, 120R termination).
 */
#include "can_service.h"
#include "board.h"
#include "hpm_gpio_drv.h"
#include "hpm_mcan_drv.h"
#include <stdio.h>
#include <string.h>

#ifndef CAN_TEST_BAUDRATE
#define CAN_TEST_BAUDRATE 500000UL
#endif

#define CAN_CHANNEL_COUNT   8U
#define CAN_TEST_ROUNDS     8U
#define CAN_TX_TIMEOUT_MS   200U
#define CAN_RX_TIMEOUT_MS   100U

#if defined(MCAN_SOC_MSG_BUF_IN_AHB_RAM) && (MCAN_SOC_MSG_BUF_IN_AHB_RAM == 1)
ATTR_PLACE_AT(".ahb_sram") uint32_t mcan_msg_buf[CAN_CHANNEL_COUNT][MCAN_MSG_BUF_SIZE_IN_WORDS];
#endif

static MCAN_Type *const s_can_base[CAN_CHANNEL_COUNT] = {
    HPM_MCAN0, HPM_MCAN1, HPM_MCAN2, HPM_MCAN3,
    HPM_MCAN4, HPM_MCAN5, HPM_MCAN6, HPM_MCAN7,
};
static uint32_t s_can_src_hz[CAN_CHANNEL_COUNT];
static bool s_can_ready[CAN_CHANNEL_COUNT];
static can_status_t s_status;

const can_status_t *can_service_get_status(void)
{
    return &s_status;
}

void can_service_init(void)
{
    memset(&s_status, 0, sizeof(s_status));
    /* Red = PE02, green = PE01 (active high on hpm6e8y_kit) */
    gpio_set_pin_output_with_initial(BOARD_G_GPIO_CTRL, BOARD_G_GPIO_INDEX, BOARD_G_GPIO_PIN, BOARD_LED_OFF_LEVEL);
    gpio_set_pin_output_with_initial(BOARD_R_GPIO_CTRL, BOARD_R_GPIO_INDEX, BOARD_R_GPIO_PIN, BOARD_LED_OFF_LEVEL);
}

static void can_status_leds(bool red, bool green)
{
    gpio_write_pin(BOARD_R_GPIO_CTRL, BOARD_R_GPIO_INDEX, BOARD_R_GPIO_PIN,
                   red ? BOARD_LED_ON_LEVEL : BOARD_LED_OFF_LEVEL);
    gpio_write_pin(BOARD_G_GPIO_CTRL, BOARD_G_GPIO_INDEX, BOARD_G_GPIO_PIN,
                   green ? BOARD_LED_ON_LEVEL : BOARD_LED_OFF_LEVEL);
}

static void can_deinit_all(void)
{
    for (uint32_t i = 0; i < CAN_CHANNEL_COUNT; i++) {
        if (s_can_ready[i]) {
            mcan_deinit(s_can_base[i]);
            s_can_ready[i] = false;
        }
    }
}

static hpm_stat_t can_init_channel(uint32_t ch)
{
    MCAN_Type *ptr = s_can_base[ch];
    mcan_config_t cfg;
    hpm_stat_t status;
    uint32_t src_hz;

    board_init_can(ptr);
    src_hz = board_init_can_clock(ptr);
    s_can_src_hz[ch] = src_hz;

#if defined(MCAN_SOC_MSG_BUF_IN_AHB_RAM) && (MCAN_SOC_MSG_BUF_IN_AHB_RAM == 1)
    mcan_msg_buf_attr_t attr;
    attr.ram_base = (uint32_t) &mcan_msg_buf[ch][0];
    attr.ram_size = sizeof(mcan_msg_buf[ch]);
    status = mcan_set_msg_buf_attr(ptr, &attr);
    if (status != status_success) {
        return status;
    }
#endif

    mcan_get_default_config(ptr, &cfg);
    cfg.baudrate = CAN_TEST_BAUDRATE;
    cfg.enable_canfd = false;
    cfg.mode = mcan_mode_normal;

    status = mcan_init(ptr, &cfg, src_hz);
    if (status == status_success) {
        s_can_ready[ch] = true;
    }
    return status;
}

static void can_drain_rx_fifo(MCAN_Type *ptr)
{
    mcan_rx_message_t dummy;
    while (mcan_get_rxfifo_fill_level(ptr, 0U) != 0U) {
        if (mcan_read_rxfifo(ptr, 0U, &dummy) != status_success) {
            break;
        }
    }
}

static bool can_wait_rx(MCAN_Type *ptr, mcan_rx_message_t *rx, uint32_t timeout_ms)
{
    for (uint32_t t = 0; t < timeout_ms; t++) {
        if (mcan_get_rxfifo_fill_level(ptr, 0U) != 0U) {
            if (mcan_read_rxfifo(ptr, 0U, rx) == status_success) {
                return true;
            }
        }
        board_delay_ms(1);
    }
    return false;
}

static hpm_stat_t can_send_with_timeout(MCAN_Type *ptr, mcan_tx_frame_t *frame)
{
    hpm_stat_t status;
    uint32_t index = 0U;

    status = mcan_transmit_via_txfifo_nonblocking(ptr, frame, &index);
    if (status != status_success) {
        return status;
    }
    for (uint32_t t = 0; t < CAN_TX_TIMEOUT_MS; t++) {
        if (mcan_is_transmit_occurred(ptr, index)) {
            return status_success;
        }
        board_delay_ms(1);
    }
    return status_timeout;
}

static bool can_frame_matches(const mcan_tx_frame_t *tx, const mcan_rx_message_t *rx)
{
    if (rx->dlc != tx->dlc) {
        return false;
    }
    if ((rx->use_ext_id != 0U) != (tx->use_ext_id != 0U)) {
        return false;
    }
    if (tx->use_ext_id != 0U) {
        if (rx->ext_id != tx->ext_id) {
            return false;
        }
    } else if (rx->std_id != tx->std_id) {
        return false;
    }
    uint32_t len = mcan_get_message_size_from_dlc(tx->dlc);
    return memcmp(tx->data_8, rx->data_8, len) == 0;
}

static void can_make_frame(mcan_tx_frame_t *frame, uint16_t std_id, uint32_t tx_ch, uint32_t rx_ch, uint32_t seq)
{
    memset(frame, 0, sizeof(*frame));
    frame->std_id = std_id;
    frame->dlc = 8U;
    frame->data_8[0] = (uint8_t) tx_ch;
    frame->data_8[1] = (uint8_t) rx_ch;
    frame->data_8[2] = (uint8_t) seq;
    frame->data_8[3] = 0xA5U;
    frame->data_8[4] = 0x5AU;
    frame->data_8[5] = (uint8_t) (0x10U + seq);
    frame->data_8[6] = (uint8_t) (0xFFU - seq);
    frame->data_8[7] = (uint8_t) (0x3CU ^ seq);
}

static bool can_send_receive_one(uint32_t tx_ch, uint32_t rx_ch, uint32_t seq, uint16_t std_id)
{
    MCAN_Type *tx_ptr = s_can_base[tx_ch];
    MCAN_Type *rx_ptr = s_can_base[rx_ch];
    mcan_tx_frame_t tx;
    mcan_rx_message_t rx;
    hpm_stat_t status;

    can_make_frame(&tx, std_id, tx_ch, rx_ch, seq);
    can_drain_rx_fifo(rx_ptr);

    status = can_send_with_timeout(tx_ptr, &tx);
    if (status != status_success) {
        printf("  FAIL: CAN%u -> CAN%u TX id=0x%03x status=%d\n",
               (unsigned) tx_ch, (unsigned) rx_ch, (unsigned) tx.std_id, (int) status);
        return false;
    }
    if (!can_wait_rx(rx_ptr, &rx, CAN_RX_TIMEOUT_MS)) {
        printf("  FAIL: CAN%u -> CAN%u RX timeout id=0x%03x\n",
               (unsigned) tx_ch, (unsigned) rx_ch, (unsigned) tx.std_id);
        return false;
    }
    if (!can_frame_matches(&tx, &rx)) {
        printf("  FAIL: CAN%u -> CAN%u content mismatch\n", (unsigned) tx_ch, (unsigned) rx_ch);
        return false;
    }
    printf("  PASS: CAN%u -> CAN%u id=0x%03x\n", (unsigned) tx_ch, (unsigned) rx_ch, (unsigned) tx.std_id);
    return true;
}

bool can_service_run_pair(uint8_t a, uint8_t b)
{
    hpm_stat_t status;
    uint32_t total = 0U;
    uint32_t passed = 0U;

    s_status.valid = true;
    s_status.a = a;
    s_status.b = b;
    s_status.passed = 0;
    s_status.total = 0;
    s_status.pass = false;

    if ((a >= CAN_CHANNEL_COUNT) || (b >= CAN_CHANNEL_COUNT) || (a == b)) {
        printf("[can] invalid pair CAN%u <-> CAN%u\n", (unsigned) a, (unsigned) b);
        return false;
    }

    printf("\n=== CAN pair test: CAN%u <-> CAN%u, %lu bps ===\n",
           (unsigned) a, (unsigned) b, (unsigned long) CAN_TEST_BAUDRATE);

    can_status_leds(true, true);
    can_deinit_all();

    status = can_init_channel(a);
    if (status != status_success) {
        printf("[can] CAN%u init failed, status=%d\n", (unsigned) a, (int) status);
        can_status_leds(true, false);
        return false;
    }
    status = can_init_channel(b);
    if (status != status_success) {
        printf("[can] CAN%u init failed, status=%d\n", (unsigned) b, (int) status);
        can_status_leds(true, false);
        return false;
    }
    printf("[can] CAN%u (%u Hz) and CAN%u (%u Hz) init OK\n",
           (unsigned) a, (unsigned) s_can_src_hz[a], (unsigned) b, (unsigned) s_can_src_hz[b]);

    board_delay_ms(50);
    for (uint32_t seq = 0; seq < CAN_TEST_ROUNDS; seq++) {
        total++;
        if (!can_send_receive_one(a, b, seq, (uint16_t) (0x100U + seq))) {
            break;
        }
        passed++;
        total++;
        if (!can_send_receive_one(b, a, seq, (uint16_t) (0x200U + seq))) {
            break;
        }
        passed++;
    }

    s_status.passed = passed;
    s_status.total = total;
    s_status.pass = (passed == CAN_TEST_ROUNDS * 2U);
    can_status_leds(!s_status.pass, s_status.pass);

    if (s_status.pass) {
        printf("=== CAN RESULT: PASS (%u/%u frames) ===\n", (unsigned) passed, (unsigned) total);
    } else {
        printf("=== CAN RESULT: FAIL (%u/%u frames) ===\n", (unsigned) passed, (unsigned) total);
        printf("Check CANH-CANH, CANL-CANL wiring and 120 ohm termination.\n");
    }
    return s_status.pass;
}
