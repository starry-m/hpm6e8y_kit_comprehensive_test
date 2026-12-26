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
#include "ota_service.h"
#include "lwip/tcp.h"
#include "lwip/ip.h"
#include "lwip/pbuf.h"
#include "lwip/opt.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define HTTP_MAX_CONN   4
#define HTTP_REQ_BUF    1024

typedef struct {
    bool used;
    bool closing;
    bool headers_done;
    bool ota_post;
    bool streaming;
    uint16_t len;
    uint32_t ota_expected;
    uint32_t ota_received;
    const char *tx_body;
    uint32_t tx_len;
    uint32_t tx_offset;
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
        "\"can_passed\":%lu,\"can_total\":%lu,\"can_busy\":%u,"
        "\"ota_state\":%u,\"ota_received\":%lu,\"ota_total\":%lu,\"ota_error\":%d,"
        "\"ota_running_app\":%u,\"ota_version\":%lu}",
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
        (unsigned long) st.can_passed, (unsigned long) st.can_total, st.can_busy,
        (unsigned) ota_service_state(), (unsigned long) ota_service_received(),
        (unsigned long) ota_service_total(), (int) ota_service_last_error(),
        (unsigned) ota_service_running_app(), (unsigned long) ota_service_current_version());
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
    } else if (strcmp(action, "reboot") == 0) {
        ota_service_request_reboot(400U);
        ok = 1;
    }
    snprintf(resp, resp_size, "{\"ok\":%d,\"action\":\"%s\"}", ok, action);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* TCP callbacks                                                              */
/* ------------------------------------------------------------------------- */
static void http_stream_pump(struct tcp_pcb *tpcb, http_conn_t *c)
{
    while (c->tx_offset < c->tx_len) {
        u16_t sndbuf = tcp_sndbuf(tpcb);
        if (sndbuf == 0U) {
            break;
        }
        uint32_t left = c->tx_len - c->tx_offset;
        u16_t n = (u16_t) (left > 2048U ? 2048U : left);
        if (n > sndbuf) {
            n = sndbuf;
        }
        if (tcp_write(tpcb, c->tx_body + c->tx_offset, n, TCP_WRITE_FLAG_COPY) != ERR_OK) {
            break;
        }
        c->tx_offset += n;
    }
    tcp_output(tpcb);
    if (c->tx_offset >= c->tx_len) {
        c->streaming = false;
        c->closing = true;
    }
}

static void http_send_stream(struct tcp_pcb *tpcb, http_conn_t *c, const char *status,
                             const char *ctype, const char *body, uint32_t body_len)
{
    char hdr[192];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                     status, ctype, (unsigned long) body_len);
    if (n < 0) {
        n = 0;
    }
    c->tx_body = body;
    c->tx_len = body_len;
    c->tx_offset = 0;
    c->streaming = true;
    c->closing = false;
    if (tcp_write(tpcb, hdr, (u16_t) n, TCP_WRITE_FLAG_COPY) != ERR_OK) {
        tcp_arg(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_sent(tpcb, NULL);
        tcp_err(tpcb, NULL);
        tcp_close(tpcb);
        c->used = false;
        c->closing = false;
        c->streaming = false;
        return;
    }
    http_stream_pump(tpcb, c);
}

static err_t http_sent(void *arg, struct tcp_pcb *tpcb, u16_t len)
{
    http_conn_t *c = (http_conn_t *) arg;
    (void) len;
    if (c == NULL) {
        return ERR_OK;
    }
    if (c->streaming) {
        http_stream_pump(tpcb, c);
        return ERR_OK;
    }
    if (c->closing) {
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
        if (c->ota_post) {
            ota_service_abort();
        }
        c->used = false;
        c->closing = false;
        c->ota_post = false;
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

static bool starts_with_ci(const char *s, const char *prefix)
{
    while (*prefix) {
        char a = *s++;
        char b = *prefix++;
        if (a >= 'A' && a <= 'Z') {
            a = (char) (a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char) (b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static int parse_content_length(const char *hdr)
{
    const char *p = hdr;
    while ((p = strstr(p, "\r\n")) != NULL) {
        p += 2;
        if (starts_with_ci(p, "Content-Length:")) {
            p += 15;
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            if (*p < '0' || *p > '9') {
                return -1;
            }
            return (int) strtoul(p, NULL, 10);
        }
    }
    return -1;
}

static void ota_send_json(struct tcp_pcb *tpcb, http_conn_t *c, bool ok, const char *msg, int err)
{
    char resp[192];
    int n = snprintf(resp, sizeof(resp), "{\"ok\":%d,\"msg\":\"%s\",\"err\":%d}",
                     ok ? 1 : 0, msg, err);
    if (n < 0) {
        n = 0;
    }
    if ((size_t) n >= sizeof(resp)) {
        n = (int) sizeof(resp) - 1;
    }
    http_send(tpcb, c, "200 OK", "application/json", resp, (uint16_t) n);
}

static void http_ota_consume(struct tcp_pcb *tpcb, http_conn_t *c, const uint8_t *data, uint16_t len)
{
    int r;

    if (!c->ota_post || c->closing || (len == 0U)) {
        return;
    }
    if ((c->ota_received + len) > c->ota_expected) {
        c->ota_post = false;
        ota_service_abort();
        ota_send_json(tpcb, c, false, "body exceeds content-length", -110);
        return;
    }
    r = ota_service_feed(data, len);
    c->ota_received += len;

    if (r < 0) {
        int err = ota_service_last_error();
        c->ota_post = false;
        ota_service_abort();
        ota_send_json(tpcb, c, false, "firmware write/verify failed", err);
        return;
    }
    if (r == 1) {
        c->ota_post = false;
        ota_send_json(tpcb, c, true, "upgrade complete, rebooting", 0);
        ota_service_request_reboot(1500U);
        return;
    }
    if (c->ota_received >= c->ota_expected) {
        c->ota_post = false;
        if (ota_service_finish() == 0) {
            ota_send_json(tpcb, c, true, "upgrade complete, rebooting", 0);
            ota_service_request_reboot(1500U);
        } else {
            int err = ota_service_last_error();
            ota_service_abort();
            ota_send_json(tpcb, c, false, "incomplete firmware package", err);
        }
    }
}

static bool http_start_ota_post(struct tcp_pcb *tpcb, http_conn_t *c)
{
    int clen = parse_content_length(c->buf);

    if (clen <= 0) {
        c->ota_post = false;
        ota_send_json(tpcb, c, false, "missing or invalid Content-Length", -111);
        return true;
    }
    if (ota_service_state() == OTA_STATE_RECEIVING) {
        c->ota_post = false;
        ota_send_json(tpcb, c, false, "another OTA upload is in progress", -112);
        return true;
    }
    if (!ota_service_begin((uint32_t) clen)) {
        int err = ota_service_last_error();
        c->ota_post = false;
        ota_send_json(tpcb, c, false, "cannot start OTA", err);
        return true;
    }
    c->ota_post = true;
    c->ota_expected = (uint32_t) clen;
    c->ota_received = 0;
    return false;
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
        http_send_stream(tpcb, c, "200 OK", "text/html; charset=utf-8",
                         s_index_html, (uint32_t) (sizeof(s_index_html) - 1));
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
    u16_t consumed = 0;

    (void) err;
    if (p == NULL) {
        if ((c != NULL) && c->ota_post) {
            ota_service_abort();
        }
        tcp_arg(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_sent(tpcb, NULL);
        tcp_err(tpcb, NULL);
        tcp_close(tpcb);
        if (c != NULL) {
            c->used = false;
            c->closing = false;
            c->ota_post = false;
        }
        return ERR_OK;
    }
    if (c == NULL) {
        tcp_recved(tpcb, p->tot_len);
        pbuf_free(p);
        return ERR_OK;
    }

    if (!c->headers_done) {
        while ((consumed < p->tot_len) && !c->headers_done) {
            u16_t space = (u16_t) (sizeof(c->buf) - 1U - c->len);
            if (space == 0U) {
                static const char big[] = "header too large";
                tcp_recved(tpcb, p->tot_len);
                pbuf_free(p);
                http_send(tpcb, c, "400 Bad Request", "text/plain", big, (uint16_t) (sizeof(big) - 1));
                return ERR_OK;
            }
            u16_t n = (u16_t) (p->tot_len - consumed);
            if (n > space) {
                n = space;
            }
            pbuf_copy_partial(p, c->buf + c->len, n, consumed);
            consumed = (u16_t) (consumed + n);
            c->len = (uint16_t) (c->len + n);
            c->buf[c->len] = '\0';

            char *end = strstr(c->buf, "\r\n\r\n");
            if (end != NULL) {
                uint16_t hdr_len = (uint16_t) (end - c->buf) + 4U;
                uint16_t extra = (uint16_t) (c->len - hdr_len);
                c->headers_done = true;
                c->buf[hdr_len] = '\0';
                consumed = (u16_t) (consumed - extra); /* pbuf bytes from here are body */

                if (strncmp(c->buf, "POST ", 5) == 0) {
                    const char *rp = c->buf + 5;
                    char path[32];
                    int pi = 0;
                    while (*rp && *rp != ' ' && *rp != '?' && pi < (int) sizeof(path) - 1) {
                        path[pi++] = *rp++;
                    }
                    path[pi] = '\0';
                    if (strcmp(path, "/api/ota") == 0) {
                        (void) http_start_ota_post(tpcb, c);
                    } else {
                        static const char nf[] = "not found";
                        http_send(tpcb, c, "404 Not Found", "text/plain", nf, (uint16_t) (sizeof(nf) - 1));
                    }
                } else if (strncmp(c->buf, "GET ", 4) == 0) {
                    http_handle_request(tpcb, c);
                } else {
                    static const char bad[] = "bad request";
                    http_send(tpcb, c, "400 Bad Request", "text/plain", bad, (uint16_t) (sizeof(bad) - 1));
                }
                break;
            }
        }
        if (!c->headers_done) {
            tcp_recved(tpcb, p->tot_len);
            pbuf_free(p);
            return ERR_OK;
        }
    }

    if (c->ota_post && !c->closing) {
        uint8_t tmp[512];
        u16_t offset = consumed;
        while ((offset < p->tot_len) && c->ota_post && !c->closing) {
            u16_t n = (u16_t) (p->tot_len - offset);
            if (n > sizeof(tmp)) {
                n = (u16_t) sizeof(tmp);
            }
            pbuf_copy_partial(p, tmp, n, offset);
            offset = (u16_t) (offset + n);
            http_ota_consume(tpcb, c, tmp, n);
        }
    }

    tcp_recved(tpcb, p->tot_len);
    pbuf_free(p);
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
