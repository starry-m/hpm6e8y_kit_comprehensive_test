/*
 * HPM6E8Y KIT comprehensive test (Core0, bare-metal)
 *
 *  - Core0: on-chip ESC EtherCAT slave (ecat_io/SSC), USB RNDIS + lwIP + web UI,
 *           8x MCAN pair test, CH1115 OLED, 32MB SDRAM test
 *  - Core1: FreeRTOS + CherryECAT EtherCAT master on ENET0 RTL8211E RGMII
 *           (released from Core0; Core1 image is embedded sec_core_img)
 */
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "hpm_clock_drv.h"
#include "hpm_gpio_drv.h"
#include "hpm_mchtmr_drv.h"
#include "hpm_l1c_drv.h"
#include "hpm_usb_drv.h"

#include "ecat_def.h"
#include "ecatappl.h"
#include "ecatslv.h"
#include "applInterface.h"
#include "digital_io.h"
#include "hpm_ecat_hw.h"

#include "multicore_common.h"
#include "app_shared.h"
#include "app_api.h"
#include "sdram_test.h"
#include "can_service.h"
#include "oled_app.h"
#include "temp_service.h"
#include "web_server.h"
#include "ota_service.h"

#include "usbd_core.h"
#include "usbd_rndis.h"
#include "cdc_rndis_device.h"

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/icmp.h"
#include "lwip/udp.h"
#include "lwip/opt.h"
#include "lwip/arch.h"
#include "lwip/api.h"
#include "lwip/inet.h"
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "netif/etharp.h"
#include "dhserver.h"
#include "dnserver.h"

#define LWIP_SYS_TIME_MS 1
#define PADDR(ptr)       ((ip_addr_t *) ptr)
#define RNDIS_TX_CHECK_DONE_TIMEOUT_MS 1000UL

/* ------------------------------------------------------------------------- */
/* USB RNDIS + lwIP (NO_SYS=1)                                                */
/* ------------------------------------------------------------------------- */
static uint8_t s_hwaddr[6]  = { 0x20, 0x89, 0x84, 0x6A, 0x96, 0x00 };
static uint8_t s_ipaddr[4]  = { 192, 168, 7, 1 };
static uint8_t s_netmask[4] = { 255, 255, 255, 0 };
static uint8_t s_gateway[4] = { 0, 0, 0, 0 };

#define NUM_DHCP_ENTRY 3
static dhcp_entry_t s_entries[NUM_DHCP_ENTRY] = {
    { { 0 }, { 192, 168, 7, 2 }, { 255, 255, 255, 0 }, 24 * 60 * 60 },
    { { 0 }, { 192, 168, 7, 3 }, { 255, 255, 255, 0 }, 24 * 60 * 60 },
    { { 0 }, { 192, 168, 7, 4 }, { 255, 255, 255, 0 }, 24 * 60 * 60 }
};
static dhcp_config_t s_dhcp_config = {
    { 192, 168, 7, 1 }, 67, { 192, 168, 7, 1 }, "hpm", NUM_DHCP_ENTRY, s_entries
};

static struct netif s_netif;
static volatile uint32_t s_sys_tick;
static volatile bool s_rndis_tx_done;

void usbd_rndis_data_send_done(uint32_t len)
{
    (void) len;
    s_rndis_tx_done = true;
}

void sys_timer_callback(void)
{
    s_sys_tick++;
}

uint32_t sys_now(void)
{
    return s_sys_tick;
}

static err_t linkoutput_fn(struct netif *netif, struct pbuf *p);

static err_t netif_init_cb(struct netif *netif)
{
    LWIP_ASSERT("netif != NULL", (netif != NULL));
    netif->mtu = 1500;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP | NETIF_FLAG_UP;
    netif->state = NULL;
    netif->name[0] = 'E';
    netif->name[1] = 'X';
    netif->linkoutput = linkoutput_fn;
    netif->output = etharp_output;
    return ERR_OK;
}

static err_t linkoutput_fn(struct netif *netif, struct pbuf *p)
{
    (void) netif;
    int ret;
    uint32_t ticks_per_us = clock_get_core_clock_ticks_per_us();
    uint64_t expected_ticks = hpm_csr_get_core_cycle() +
                              (uint64_t) ticks_per_us * 1000UL * RNDIS_TX_CHECK_DONE_TIMEOUT_MS;

    s_rndis_tx_done = false;
    ret = usbd_rndis_eth_tx(p);
    if (ret != 0) {
        return ERR_BUF;
    }
    while (!s_rndis_tx_done) {
        if (hpm_csr_get_core_cycle() > expected_ticks) {
            return ERR_TIMEOUT;
        }
    }
    return ERR_OK;
}

static void lwip_service_traffic(void)
{
    struct pbuf *p = usbd_rndis_eth_rx();
    if (p != NULL) {
        err_t err = s_netif.input(p, &s_netif);
        if (err != ERR_OK) {
            pbuf_free(p);
        }
    }
}

static bool dns_query_proc(const char *name, ip_addr_t *addr)
{
    if (strcmp(name, "rndis.hpm") == 0 || strcmp(name, "www.rndis.hpm") == 0 ||
        strcmp(name, "kit.hpm") == 0) {
        addr->addr = *(uint32_t *) s_ipaddr;
        return true;
    }
    return false;
}

static void user_init_lwip(void)
{
    struct netif *netif = &s_netif;

    lwip_init();
    netif->hwaddr_len = 6;
    memcpy(netif->hwaddr, s_hwaddr, 6);
    netif = netif_add(netif, PADDR(s_ipaddr), PADDR(s_netmask), PADDR(s_gateway),
                      NULL, netif_init_cb, netif_input);
    netif_set_default(netif);
}

/* ------------------------------------------------------------------------- */
/* App API (called from web server)                                          */
/* ------------------------------------------------------------------------- */
static volatile bool s_sdram_req;
static volatile bool s_sdram_busy;
static volatile bool s_can_req;
static volatile bool s_can_busy;
static volatile uint8_t s_can_req_a = 0;
static volatile uint8_t s_can_req_b = 1;

void app_request_sdram_test(void)
{
    s_sdram_req = true;
}

void app_request_can_test(uint8_t a, uint8_t b)
{
    s_can_req_a = a;
    s_can_req_b = b;
    s_can_req = true;
}

void app_request_master_cmd(uint32_t cmd)
{
    app_shared_t *sh = app_shared();
    sh->master_enable = (cmd == MASTER_CMD_STOP) ? 0U : 1U;
    sh->cmd = cmd;
    sh->cmd_seq++;
}

void app_set_pdo_out(uint32_t value)
{
    app_shared()->pdo_out_cmd = value;
}

static uint32_t get_uptime_ms(void)
{
    static uint64_t t0;
    uint32_t freq = clock_get_frequency(clock_mchtmr0);
    uint64_t now = mchtmr_get_count(HPM_MCHTMR);
    if (t0 == 0ULL) {
        t0 = now;
    }
    return (uint32_t) (((now - t0) * 1000ULL) / freq);
}

void app_status_get(app_status_t *st)
{
    app_shared_t *sh = app_shared();
    const sdram_test_result_t *sd = sdram_test_get_result();
    const can_status_t *cs = can_service_get_status();

    memset(st, 0, sizeof(*st));
    st->uptime_ms = get_uptime_ms();

    st->core1_alive = (sh->magic == APP_SHARED_MAGIC) && (sh->heartbeat != 0U);
    st->master_link = sh->link_up;
    st->master_scan_done = sh->scan_done;
    st->master_started = sh->started;
    st->master_slave_count = sh->slave_count;
    st->master_phase = sh->phase;
    st->master_wc_actual = sh->wc_actual;
    st->master_wc_expected = sh->wc_expected;
    st->master_pdo_in = sh->pdo_in;
    st->master_pdo_out = sh->pdo_out;
    st->master_pdo_out_cmd = sh->pdo_out_cmd;
    st->master_slave_state = sh->slave_state;
    st->master_slave_vendor = sh->slave_vendor;
    st->master_slave_product = sh->slave_product;
    st->master_timeouts = sh->timeouts;
    st->master_corrupted = sh->corrupted;
    st->master_init_result = sh->init_result;
    st->master_start_result = sh->start_result;

    st->esc_al_state = nAlStatus;
    st->esc_input_size = nPdInputSize;
    st->esc_output_size = nPdOutputSize;
    st->esc_input_value = InputCounter0x6000;
    st->esc_output_value = OutputCounter0x7010;
    st->esc_first_outputs = bEcatFirstOutputsReceived;

    st->sdram_valid = sd->valid;
    st->sdram_pass = sd->pass;
    st->sdram_first_error_addr = sd->first_error_addr;
    st->sdram_expected = sd->expected;
    st->sdram_actual = sd->actual;
    st->sdram_ms = sd->elapsed_ms;
    st->sdram_kbps = sd->kbytes_per_sec;
    st->sdram_runs = sd->run_count;
    st->sdram_busy = s_sdram_busy;

    st->temp_valid = temp_service_is_valid();
    st->temp_c_x10 = temp_service_get_x10();

    st->can_valid = cs->valid;
    st->can_pass = cs->pass;
    st->can_a = cs->a;
    st->can_b = cs->b;
    st->can_passed = cs->passed;
    st->can_total = cs->total;
    st->can_busy = s_can_busy;
}

/* ------------------------------------------------------------------------- */
/* Main                                                                      */
/* ------------------------------------------------------------------------- */
static void init_esc_slave(void)
{
    hpm_stat_t stat;

    board_init_ethercat(HPM_ESC);
    board_init_switch_led();

    stat = ecat_hardware_init(HPM_ESC);
    if (stat != status_success) {
        printf("[esc] hardware init failed: %d\n", (int) stat);
        return;
    }

    MainInit();

#if defined(ESC_EEPROM_EMULATION) && ESC_EEPROM_EMULATION
    pAPPL_EEPROM_Read = ecat_eeprom_emulation_read;
    pAPPL_EEPROM_Write = ecat_eeprom_emulation_write;
    pAPPL_EEPROM_Reload = ecat_eeprom_emulation_reload;
    pAPPL_EEPROM_Store = ecat_eeprom_emulation_store;
#endif

    APPL_GenerateMapping(&nPdInputSize, &nPdOutputSize);
    bRunApplication = TRUE;
    printf("[esc] slave ready, PDO in=%u out=%u\n", (unsigned) nPdInputSize, (unsigned) nPdOutputSize);
}

static void init_usb_rndis(void)
{
    board_init_usb((USB_Type *) CONFIG_HPM_USBD_BASE);
    board_timer_create(LWIP_SYS_TIME_MS, sys_timer_callback);
    intc_set_irq_priority(BOARD_CALLBACK_TIMER_IRQ, 2);
    intc_set_irq_priority(CONFIG_HPM_USBD_IRQn, 1);

    printf("[usb] RNDIS init\n");
    cdc_rndis_init(0, CONFIG_HPM_USBD_BASE);
    user_init_lwip();

    while (dhserv_init(&s_dhcp_config) != ERR_OK) {
    }
    while (dnserv_init(IP_ADDR_ANY, 53, dns_query_proc) != ERR_OK) {
    }
    web_server_init();
}

int main(void)
{
    app_shared_t *sh = app_shared();
    uint32_t oled_tick = 0;
    uint32_t temp_tick = 0;
    bool core1_released = false;

    memset((void *) sh, 0, sizeof(*sh));
    sh->magic = 0;
    sh->master_enable = 1;
    sh->cycle_time_ns = 1000000U;
    sh->pdo_out_cmd = 0;

    board_init();
    printf("\n=== HPM6E8Y KIT comprehensive test (Core0) ===\n");

    ota_service_init();
    oled_app_init();
    can_service_init();
    temp_service_init();

    /* SDRAM was initialized by _init_ext_ram() during startup */
    sdram_test_run();

    init_esc_slave();
    init_usb_rndis();
    printf("app started\n");
    /* Release Core1 (CherryECAT master) */
    multicore_release_cpu(HPM_CORE1, SEC_CORE_IMG_START);
    core1_released = true;
    printf("[core] Core1 released\n");

    for (;;) {
        lwip_service_traffic();
        sys_check_timeouts();
        oled_app_poll();
        ota_service_poll();

        if (bRunApplication) {
            MainLoop();
        }

        if (s_sdram_req) {
            s_sdram_req = false;
            s_sdram_busy = true;
            sdram_test_run();
            s_sdram_busy = false;
        }
        if (s_can_req) {
            s_can_req = false;
            s_can_busy = true;
            can_service_run_pair(s_can_req_a, s_can_req_b);
            s_can_busy = false;
        }

        if ((get_uptime_ms() - temp_tick) >= 500U) {
            temp_tick = get_uptime_ms();
            temp_service_update();
        }

        if ((get_uptime_ms() - oled_tick) >= 50U) {
            app_status_t st;
            oled_status_t os;
            oled_tick = get_uptime_ms();
            app_status_get(&st);
            memset(&os, 0, sizeof(os));
            os.core1_alive = st.core1_alive;
            os.master_link = st.master_link;
            os.master_started = st.master_started;
            os.slave_count = st.master_slave_count;
            os.wc_actual = st.master_wc_actual;
            os.wc_expected = st.master_wc_expected;
            os.slave_al_state = st.esc_al_state;
            os.sdram_valid = st.sdram_valid;
            os.sdram_pass = st.sdram_pass;
            os.can_valid = st.can_valid;
            os.can_pass = st.can_pass;
            os.temp_valid = st.temp_valid;
            os.temp_x10 = st.temp_c_x10;
            oled_app_show(&os);
        }
        (void) core1_released;
    }
    return 0;
}
