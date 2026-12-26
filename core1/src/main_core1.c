/*
 * Core1: FreeRTOS + CherryECAT EtherCAT master on ENET0 (RTL8211E RGMII).
 *
 * Core0 releases this core after the ESC slave / web / USB are up.
 * Status and commands are exchanged through app_shared.h (SHARE_RAM, non-cacheable).
 */
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "hpm_clock_drv.h"
#include "hpm_uart_drv.h"
#include "shell.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ec_master.h"
#include "app_shared.h"

SDK_DECLARE_EXT_ISR_M(BOARD_CONSOLE_UART_IRQ, shell_uart_isr)
CSH_CMD_EXPORT(ethercat, );

#define MAX_SLAVES 8U
#define DEFAULT_CYCLE_NS 1000000U

static ec_master_t s_master;
static ec_slave_config_t s_slave_cfg[MAX_SLAVES];
static app_shared_t *const s_sh = (app_shared_t *) APP_SHARED_ADDR;

/* master output PDO -> slave, slave input PDO -> master */
void ec_pdo_callback(ec_slave_t *slave, uint8_t *output, uint8_t *input)
{
    uint32_t in_val;
    uint32_t out_val;

    if ((slave == NULL) || (output == NULL) || (input == NULL)) {
        return;
    }
    if (slave->sii.vendor_id != 0x0048504DU) {
        return;
    }
    if ((slave->sii.product_code != 0x00000001U) && (slave->sii.product_code != 0x00000002U) &&
        (slave->sii.product_code != 0x00000005U)) {
        return;
    }

    in_val = EC_READ_U32(input);
    out_val = s_sh->pdo_out_cmd;
    EC_WRITE_U32(output, out_val);

    if (slave->index == 0U) {
        s_sh->pdo_in = in_val;
        s_sh->pdo_out = out_val;
    }
}

static void update_shared_status(ec_master_t *m)
{
    s_sh->link_up = m->link_state[0] ? 1U : 0U;
    s_sh->scan_done = m->scan_done ? 1U : 0U;
    s_sh->slave_count = m->slave_count;
    s_sh->started = m->started ? 1U : 0U;
    s_sh->phase = (uint32_t) m->phase;
    s_sh->wc_actual = m->actual_working_counter;
    s_sh->wc_expected = m->expected_working_counter;
    s_sh->timeouts = m->stats.timeouts;
    s_sh->corrupted = m->stats.corrupted;
    s_sh->unmatched = m->stats.unmatched;

    if ((m->slave_count > 0U) && (m->slaves != NULL)) {
        ec_slave_t *slave = &m->slaves[0];
        s_sh->slave_state = (uint32_t) slave->current_state;
        s_sh->slave_vendor = slave->sii.vendor_id;
        s_sh->slave_product = slave->sii.product_code;
    } else {
        s_sh->slave_state = 0U;
        s_sh->slave_vendor = 0U;
        s_sh->slave_product = 0U;
    }
}

static int try_start_master(ec_master_t *m, uint32_t cycle_ns)
{
    ec_master_config_t cfg;
    uint8_t mode = EC_CIA402_OPERATION_MODE_NO_MODE;

    if (cycle_ns < 125000U) {
        cycle_ns = DEFAULT_CYCLE_NS;
    }
    if (m->slave_count > MAX_SLAVES) {
        return -1;
    }

    for (uint32_t i = 0; i < m->slave_count; i++) {
        ec_sync_info_t *syncs = NULL;
        uint8_t sync_count = 0;
        ec_slave_t *slave = &m->slaves[i];

        if (ec_master_find_slave_sync_info(slave->sii.vendor_id,
                                           slave->sii.product_code,
                                           slave->sii.revision_number,
                                           mode,
                                           &syncs, &sync_count) != 0) {
            s_sh->last_error = 0xE0010000U | slave->sii.product_code;
            return -1;
        }
        memset(&s_slave_cfg[i], 0, sizeof(s_slave_cfg[i]));
        s_slave_cfg[i].sync = syncs;
        s_slave_cfg[i].sync_count = sync_count;
        s_slave_cfg[i].dc_assign_activate = 0x300;
        s_slave_cfg[i].dc_sync[0].cycle_time = cycle_ns;
        s_slave_cfg[i].dc_sync[0].shift_time = 0;
        s_slave_cfg[i].dc_sync[1].cycle_time = 0;
        s_slave_cfg[i].dc_sync[1].shift_time = 0;
        s_slave_cfg[i].pdo_callback = ec_pdo_callback;
        slave->config = &s_slave_cfg[i];
    }

    memset(&cfg, 0, sizeof(cfg));
    cfg.cycle_time = cycle_ns;
    cfg.shift_time = (int32_t) (cycle_ns / 5U);
    cfg.dc_sync_with_dc_ref_enable = true;

    return ec_master_start(m, &cfg);
}

static void init_shell(void)
{
    uart_config_t cfg = { 0 };

    /* Core1 shares UART0 with Core0 (COM42); enable its clock in Core1's group */
    clock_add_to_group(clock_uart0, 1);
    uart_default_config(BOARD_CONSOLE_UART_BASE, &cfg);
    cfg.src_freq_in_hz = clock_get_frequency(BOARD_CONSOLE_UART_CLK_NAME);
    cfg.baudrate = 115200;
    if (status_success != uart_init(BOARD_CONSOLE_UART_BASE, &cfg)) {
        return;
    }
    if (0 != shell_init(BOARD_CONSOLE_UART_BASE, false)) {
        return;
    }
    uart_enable_irq(BOARD_CONSOLE_UART_BASE, uart_intr_rx_data_avail_or_timeout);
    intc_m_enable_irq_with_priority(BOARD_CONSOLE_UART_IRQ, 1);
}

static void master_task(void *arg)
{
    ec_master_t *m = &s_master;
    TickType_t last_wake;
    uint32_t last_seq;
    uint32_t backoff = 0;
    bool auto_start_done = false;
    int ret;

    (void) arg;

    s_sh->magic = APP_SHARED_MAGIC;
    s_sh->heartbeat = 0;
    init_shell();

    ec_master_cmd_init(m);
    ret = ec_master_init(m, 0);
    s_sh->init_result = ret;
    if (ret != 0) {
        /* PHY/enet not ready: retry */
        for (;;) {
            s_sh->heartbeat++;
            vTaskDelay(pdMS_TO_TICKS(500));
            ret = ec_master_init(m, 0);
            s_sh->init_result = ret;
            if (ret == 0) {
                break;
            }
        }
    }

    last_seq = s_sh->cmd_seq;
    last_wake = xTaskGetTickCount();

    for (;;) {
        s_sh->heartbeat++;

        /* handle commands from Core0 web UI */
        if (s_sh->cmd_seq != last_seq) {
            uint32_t cmd = s_sh->cmd;
            int cret = 0;

            last_seq = s_sh->cmd_seq;
            if (cmd == MASTER_CMD_STOP) {
                cret = ec_master_stop(m);
            } else if (cmd == MASTER_CMD_RESCAN) {
                m->rescan_request = true;
                if (m->started) {
                    cret = ec_master_stop(m);
                }
            } else if (cmd == MASTER_CMD_START) {
                auto_start_done = false; /* web start -> allow auto-start below */
                cret = 0;
            }
            if (cmd == MASTER_CMD_RESCAN) {
                auto_start_done = false;
            }
            s_sh->cmd_result = (uint32_t) cret;
            s_sh->cmd_ack = last_seq;
        }

        update_shared_status(m);

        if (m->started) {
            auto_start_done = true; /* started manually (shell) or automatically */
        }

        /* auto-start once when a slave has been discovered */
        if (s_sh->master_enable && !auto_start_done && !m->started && m->link_state[0] &&
            m->scan_done && (m->slave_count > 0U) && (backoff == 0U)) {
            uint32_t cycle_ns = s_sh->cycle_time_ns;
            if (cycle_ns == 0U) {
                cycle_ns = DEFAULT_CYCLE_NS;
            }
            s_sh->last_error = 0;
            ret = try_start_master(m, cycle_ns);
            s_sh->start_result = ret;
            if (ret != 0) {
                s_sh->last_error = 0xE0020000U | (uint32_t) (-ret & 0xFFFF);
                backoff = 50U; /* retry after 500ms */
            } else {
                auto_start_done = true;
            }
        }
        if (backoff > 0U) {
            backoff--;
        }

        update_shared_status(m);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(10U));
    }
}

int main(void)
{
    /* Core0 already initialized clocks/power; board_init_core1() updates this core's
     * core clock, console UART0 (for CherryECAT shell) and PMP/PMA (non-cacheable
     * SHARE_RAM region) on Core1. */
    board_init_core1();

    if (xTaskCreate(master_task, "ec_master", 2048U, NULL, tskIDLE_PRIORITY + 2U, NULL) != pdPASS) {
        for (;;) {
        }
    }
    vTaskStartScheduler();
    for (;;) {
    }
    return 0;
}
