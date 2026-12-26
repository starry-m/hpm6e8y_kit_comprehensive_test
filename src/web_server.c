/*
 * Minimal bare-metal HTTP server on lwIP raw TCP API (USB RNDIS netif).
 * Serves a single page at "/" and JSON endpoints:
 *   GET /api/status
 *   GET /api/cmd?action=sdram
 *   GET /api/cmd?action=can&a=0&b=1
 *   GET /api/cmd?action=start|stop|rescan
 *   GET /api/cmd?action=pdo&val=0x12345678
 */
#include "web_server.h"
#include "app_api.h"
#include "app_shared.h"
#include "lwip/tcp.h"
#include "lwip/ip.h"
#include "lwip/pbuf.h"
#include "lwip/opt.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define HTTP_MAX_CONN   4
#define HTTP_REQ_BUF    768

typedef struct {
    bool used;
    bool closing;
    uint16_t len;
    char buf[HTTP_REQ_BUF];
} http_conn_t;

static struct tcp_pcb *s_listen_pcb;
static http_conn_t s_conns[HTTP_MAX_CONN];

#include "web_ui.h"

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static int get_param(const char *query, const char *key, char *val, size_t max)
{
    size_t klen = strlen(key);
    const char *p = query;

    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            size_t n = 0;
            while (v[n] && v[n] != '&' && n + 1 < max) {
                val[n] = v[n];
                n++;
            }
            val[n] = '\0';
            return (int) n;
        }
        p = strchr(p, '&');
        if (p) {
            p++;
        }
    }
    return -1;
}

static uint32_t parse_u32(const char *s)
{
    uint32_t v = 0;
    int base = 10;

    if ((s[0] == '0') && ((s[1] == 'x') || (s[1] == 'X'))) {
        base = 16;
        s += 2;
    }
    while (*s) {
        uint32_t d;
        if (*s >= '0' && *s <= '9') {
            d = (uint32_t) (*s - '0');
        } else if (base == 16 && *s >= 'a' && *s <= 'f') {
            d = (uint32_t) (*s - 'a' + 10);
        } else if (base == 16 && *s >= 'A' && *s <= 'F') {
            d = (uint32_t) (*s - 'A' + 10);
        } else {
            break;
        }
        v = v * (uint32_t) base + d;
        s++;
    }
    return v;
}

static void fill_json(char *out, size_t out_size)
{
    app_status_t st;
    app_status_get(&st);

    snprintf(out, out_size,
        "{\"uptime_ms\":%lu,"
        "\"core1_alive\":%u,\"master_link\":%u,\"master_scan_done\":%u,\"master_started\":%u,"
        "\"master_init_result\":%d,\"master_start_result\":%d,"
        "\"master_slave_count\":%lu,\"master_phase\":%lu,"
        "\"master_wc_actual\":%lu,\"master_wc_expected\":%lu,"
        "\"master_pdo_in\":%lu,\"master_pdo_out\":%lu,\"master_pdo_out_cmd\":%lu,"
        "\"master_slave_state\":%lu,\"master_slave_vendor\":%lu,\"master_slave_product\":%lu,"
        "\"master_timeouts\":%lu,\"master_corrupted\":%lu,"
        "\"esc_al_state\":%u,\"esc_input_size\":%u,\"esc_output_size\":%u,"
        "\"esc_input_value\":%lu,\"esc_output_value\":%lu,\"esc_first_outputs\":%u,"
        "\"sdram_valid\":%u,\"sdram_pass\":%u,\"sdram_first_error_addr\":%lu,"
        "\"sdram_expected\":%lu,\"sdram_actual\":%lu,\"sdram_ms\":%lu,\"sdram_kbps\":%lu,"
        "\"sdram_runs\":%lu,\"sdram_busy\":%u,"
        "\"temp_valid\":%u,\"temp_c_x10\":%d,"
        "\"can_valid\":%u,\"can_pass\":%u,\"can_a\":%u,\"can_b\":%u,"
        "\"can_passed\":%lu,\"can_total\":%lu,\"can_busy\":%u}",
        (unsigned long) st.uptime_ms,
        st.core1_alive, st.master_link, st.master_scan_done, st.master_started,
        (int) st.master_init_result, (int) st.master_start_result,
        (unsigned long) st.master_slave_count, (unsigned long) st.master_phase,
        (unsigned long) st.master_wc_actual, (unsigned long) st.master_wc_expected,
        (unsigned long) st.master_pdo_in, (unsigned long) st.master_pdo_out,
        (unsigned long) st.master_pdo_out_cmd,
        (unsigned long) st.master_slave_state, (unsigned long) st.master_slave_vendor,
        (unsigned long) st.master_slave_product,
        (unsigned long) st.master_timeouts, (unsigned long) st.master_corrupted,
        st.esc_al_state, st.esc_input_size, st.esc_output_size,
        (unsigned long) st.esc_input_value, (unsigned long) st.esc_output_value,
        st.esc_first_outputs,
        st.sdram_valid, st.sdram_pass, (unsigned long) st.sdram_first_error_addr,
        (unsigned long) st.sdram_expected, (unsigned long) st.sdram_actual,
        (unsigned long) st.sdram_ms, (unsigned long) st.sdram_kbps,
        (unsigned long) st.sdram_runs, st.sdram_busy,
        st.temp_valid, (int) st.temp_c_x10,
        st.can_valid, st.can_pass, st.can_a, st.can_b,
        (unsigned long) st.can_passed, (unsigned long) st.can_total, st.can_busy);
}

static int handle_cmd(const char *query, char *resp, size_t resp_size)
{
    char action[16] = {0};
    char val[24] = {0};
    int ok = 0;

    if (get_param(query, "action", action, sizeof(action)) < 0) {
        snprintf(resp, resp_size, "{\"ok\":0,\"msg\":\"missing action\"}");
        return 0;
    }
    if (strcmp(action, "sdram") == 0) {
        app_request_sdram_test();
        ok = 1;
    } else if (strcmp(action, "can") == 0) {
        uint32_t a = 0, b = 1;
        if (get_param(query, "a", val, sizeof(val)) > 0) {
            a = parse_u32(val);
        }
        if (get_param(query, "b", val, sizeof(val)) > 0) {
            b = parse_u32(val);
        }
        app_request_can_test((uint8_t) a, (uint8_t) b);
        ok = 1;
    } else if (strcmp(action, "start") == 0) {
        app_request_master_cmd(MASTER_CMD_START);
        ok = 1;
    } else if (strcmp(action, "stop") == 0) {
        app_request_master_cmd(MASTER_CMD_STOP);
        ok = 1;
    } else if (strcmp(action, "rescan") == 0) {
        app_request_master_cmd(MASTER_CMD_RESCAN);
        ok = 1;
    } else if (strcmp(action, "pdo") == 0) {
        if (get_param(query, "val", val, sizeof(val)) > 0) {
            app_set_pdo_out(parse_u32(val));
            ok = 1;
        }
    }
    snprintf(resp, resp_size, "{\"ok\":%d,\"action\":\"%s\"}", ok, action);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* TCP callbacks                                                              */
/* ------------------------------------------------------------------------- */
static err_t http_sent(void *arg, struct tcp_pcb *tpcb, u16_t len)
{
    http_conn_t *c = (http_conn_t *) arg;
    (void) len;
    if ((c != NULL) && c->closing) {
        tcp_arg(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_sent(tpcb, NULL);
        tcp_err(tpcb, NULL);
        tcp_close(tpcb);
        c->used = false;
        c->closing = false;
    }
    return ERR_OK;
}

static void http_err(void *arg, err_t err)
{
    http_conn_t *c = (http_conn_t *) arg;
    (void) err;
    if (c != NULL) {
        c->used = false;
        c->closing = false;
    }
}

static void http_send(struct tcp_pcb *tpcb, http_conn_t *c, const char *status,
                      const char *ctype, const char *body, uint16_t body_len)
{
    char hdr[192];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                     status, ctype, (unsigned) body_len);
    if (n < 0) {
        n = 0;
    }
    c->closing = true;
    if (tcp_write(tpcb, hdr, (u16_t) n, TCP_WRITE_FLAG_COPY) != ERR_OK ||
        tcp_write(tpcb, body, body_len, TCP_WRITE_FLAG_COPY) != ERR_OK) {
        /* drop connection on memory pressure */
        tcp_arg(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_sent(tpcb, NULL);
        tcp_err(tpcb, NULL);
        tcp_close(tpcb);
        c->used = false;
        c->closing = false;
        return;
    }
    tcp_output(tpcb);
}

static void http_handle_request(struct tcp_pcb *tpcb, http_conn_t *c)
{
    static char json[1536];
    char path[160] = {0};
    char query[256] = {0};
    int pi = 0, qi = 0;
    int line_ok = 0;

    if (strncmp(c->buf, "GET ", 4) == 0) {
        const char *p = c->buf + 4;
        while (*p && *p != ' ' && *p != '\r' && *p != '?' && pi < (int) sizeof(path) - 1) {
            path[pi++] = *p++;
        }
        path[pi] = '\0';
        if (*p == '?') {
            p++;
            while (*p && *p != ' ' && *p != '\r' && qi < (int) sizeof(query) - 1) {
                query[qi++] = *p++;
            }
            query[qi] = '\0';
        }
        line_ok = 1;
    }

    if (!line_ok) {
        static const char bad[] = "bad request";
        http_send(tpcb, c, "400 Bad Request", "text/plain", bad, (uint16_t) (sizeof(bad) - 1));
    } else if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        http_send(tpcb, c, "200 OK", "text/html; charset=utf-8",
                  s_index_html, (uint16_t) (sizeof(s_index_html) - 1));
    } else if (strcmp(path, "/api/status") == 0) {
        fill_json(json, sizeof(json));
        http_send(tpcb, c, "200 OK", "application/json", json, (uint16_t) strlen(json));
    } else if (strcmp(path, "/api/cmd") == 0) {
        handle_cmd(query, json, sizeof(json));
        http_send(tpcb, c, "200 OK", "application/json", json, (uint16_t) strlen(json));
    } else {
        static const char nf[] = "not found";
        http_send(tpcb, c, "404 Not Found", "text/plain", nf, (uint16_t) (sizeof(nf) - 1));
    }
}

static err_t http_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err)
{
    http_conn_t *c = (http_conn_t *) arg;
    u16_t n;

    (void) err;
    if (p == NULL) {
        tcp_arg(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_sent(tpcb, NULL);
        tcp_err(tpcb, NULL);
        tcp_close(tpcb);
        if (c != NULL) {
            c->used = false;
            c->closing = false;
        }
        return ERR_OK;
    }
    if (c == NULL) {
        pbuf_free(p);
        return ERR_OK;
    }

    n = p->tot_len;
    if ((uint32_t) c->len + n >= sizeof(c->buf)) {
        n = (u16_t) (sizeof(c->buf) - 1U - c->len);
    }
    pbuf_copy_partial(p, c->buf + c->len, n, 0);
    c->len = (uint16_t) (c->len + n);
    c->buf[c->len] = '\0';
    tcp_recved(tpcb, p->tot_len);
    pbuf_free(p);

    if (!c->closing && (strstr(c->buf, "\r\n\r\n") != NULL)) {
        http_handle_request(tpcb, c);
    }
    return ERR_OK;
}

static err_t http_accept(void *arg, struct tcp_pcb *newpcb, err_t err)
{
    http_conn_t *c = NULL;
    (void) arg;
    (void) err;

    for (int i = 0; i < HTTP_MAX_CONN; i++) {
        if (!s_conns[i].used) {
            c = &s_conns[i];
            break;
        }
    }
    if (c == NULL) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    memset(c, 0, sizeof(*c));
    c->used = true;
    tcp_arg(newpcb, c);
    tcp_recv(newpcb, http_recv);
    tcp_sent(newpcb, http_sent);
    tcp_err(newpcb, http_err);
    return ERR_OK;
}

void web_server_init(void)
{
    struct tcp_pcb *pcb;

    memset(s_conns, 0, sizeof(s_conns));
    pcb = tcp_new();
    if (pcb == NULL) {
        printf("[web] tcp_new failed\n");
        return;
    }
    if (tcp_bind(pcb, IP_ADDR_ANY, 80) != ERR_OK) {
        printf("[web] tcp_bind 80 failed\n");
        tcp_close(pcb);
        return;
    }
    s_listen_pcb = tcp_listen_with_backlog(pcb, 4);
    if (s_listen_pcb == NULL) {
        printf("[web] tcp_listen failed\n");
        tcp_close(pcb);
        return;
    }
    tcp_accept(s_listen_pcb, http_accept);
    printf("[web] HTTP server listening on 192.168.7.1:80\n");
}
