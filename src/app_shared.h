/*
 * Shared state between Core0 (slave/web/CAN/OLED/SDRAM) and Core1 (CherryECAT master).
 * Placed at the start of SHARE_RAM (0x012FC000), marked non-cacheable by
 * board_init_pmp() on both cores (see linker scripts).
 */
#ifndef APP_SHARED_H
#define APP_SHARED_H

#include <stdint.h>

#define APP_SHARED_ADDR      (0x012FC000UL)
#define APP_SHARED_MAGIC     (0x36453859UL) /* "6E8Y" */

#define MASTER_CMD_NONE      (0U)
#define MASTER_CMD_START     (1U)
#define MASTER_CMD_STOP      (2U)
#define MASTER_CMD_RESCAN    (3U)

typedef struct {
    /* --- written by Core1 (master) --- */
    volatile uint32_t magic;
    volatile uint32_t heartbeat;
    volatile int32_t  init_result;
    volatile int32_t  start_result;
    volatile uint32_t link_up;
    volatile uint32_t scan_done;
    volatile uint32_t slave_count;
    volatile uint32_t started;
    volatile uint32_t phase;
    volatile uint32_t wc_actual;
    volatile uint32_t wc_expected;
    volatile uint32_t pdo_in;          /* last TxPDO (slave -> master) for slave 0 */
    volatile uint32_t pdo_out;         /* last RxPDO (master -> slave) for slave 0 */
    volatile uint32_t slave_state;     /* slave 0 EC state */
    volatile uint32_t slave_vendor;
    volatile uint32_t slave_product;
    volatile uint32_t timeouts;
    volatile uint32_t corrupted;
    volatile uint32_t unmatched;
    volatile uint32_t last_error;

    /* --- written by Core0 (web) --- */
    volatile uint32_t cmd;
    volatile uint32_t cmd_seq;
    volatile uint32_t cmd_ack;         /* Core1 writes back cmd_seq when handled */
    volatile uint32_t cmd_result;
    volatile uint32_t master_enable;   /* 1 = auto-start when slaves found */
    volatile uint32_t cycle_time_ns;   /* default 1000000 (1ms) */
    volatile uint32_t pdo_out_cmd;     /* value sent to slave 0 outputs */
} app_shared_t;

static inline app_shared_t *app_shared(void)
{
    return (app_shared_t *) APP_SHARED_ADDR;
}

#endif /* APP_SHARED_H */
