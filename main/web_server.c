#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_ota_ops.h"

#include "web_ui.h"
#include "web_server.h"
#include "wifi_manager.h"
#include "printer_host.h"
#include "tcp_server.h"

static const char *TAG = "web_server";

/* ---- Constants ---- */

#define MAX_WS_CLIENTS  3
#define LOG_RING_LINES  40
#define LOG_LINE_MAX    128

/* Extra room: LOG_LINE_MAX text + {"type":"log","text":"..."} wrapper + escaping */
#define LOG_JSON_MAX    (LOG_LINE_MAX * 2 + 32)
#define STATUS_JSON_MAX 300

/* ---- WebSocket client list ---- */

static int               s_ws_fds[MAX_WS_CLIENTS];
static SemaphoreHandle_t s_ws_mutex;
static httpd_handle_t    s_httpd = NULL;

/* ---- Log ring buffer ---- */

static char              s_log_ring[LOG_RING_LINES][LOG_LINE_MAX];
static int               s_log_head  = 0;  /* index of the oldest entry */
static int               s_log_count = 0;  /* number of valid entries (0-LOG_RING_LINES) */
static SemaphoreHandle_t s_log_mutex;

/* ---- Original vprintf (UART output) ---- */

static vprintf_like_t s_orig_vprintf = NULL;

/* ===========================================================
 *  String helpers
 * =========================================================== */

/* Remove ANSI CSI color escape sequences (\033[...m) in-place. */
static void strip_ansi(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '\033' && *(r + 1) == '[') {
            r += 2;
            while (*r && *r != 'm') r++;
            if (*r) r++;   /* skip the 'm' */
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
}

/*
 * Copy src into dst (up to dst_len-1 bytes) escaping characters that
 * would break a JSON string value: ", \, newline, carriage-return, tab.
 */
static void json_escape(const char *src, char *dst, size_t dst_len)
{
    size_t di = 0;
    for (size_t si = 0; src[si] && di + 2 < dst_len; si++) {
        char c = src[si];
        if (c == '"' || c == '\\') {
            if (di + 2 >= dst_len) break;
            dst[di++] = '\\';
            dst[di++] = c;
        } else if (c == '\n') {
            if (di + 2 >= dst_len) break;
            dst[di++] = '\\'; dst[di++] = 'n';
        } else if (c == '\r') {
            if (di + 2 >= dst_len) break;
            dst[di++] = '\\'; dst[di++] = 'r';
        } else if (c == '\t') {
            if (di + 2 >= dst_len) break;
            dst[di++] = '\\'; dst[di++] = 't';
        } else {
            dst[di++] = c;
        }
    }
    dst[di] = '\0';
}

/* Build {"type":"log","text":"<escaped>"} into buf. */
static void build_log_json(const char *line, char *buf, size_t len)
{
    char escaped[LOG_LINE_MAX * 2];
    json_escape(line, escaped, sizeof(escaped));
    snprintf(buf, len, "{\"type\":\"log\",\"text\":\"%s\"}", escaped);
}

/* Build a full status JSON object into buf. */
static void build_status_json(char *buf, size_t len)
{
    char ssid[33] = {0}, ip[16] = {0};
    wifi_manager_get_info(ssid, sizeof(ssid), ip, sizeof(ip));

    char ssid_esc[67] = {0}, ip_esc[35] = {0};
    json_escape(ssid, ssid_esc, sizeof(ssid_esc));
    json_escape(ip,   ip_esc,   sizeof(ip_esc));

    uint32_t uptime_s = (uint32_t)(esp_timer_get_time() / 1000000ULL);

    snprintf(buf, len,
        "{\"type\":\"status\","
        "\"wifi\":%s,"
        "\"ssid\":\"%s\","
        "\"ip\":\"%s\","
        "\"printer\":%s,"
        "\"jobs\":%u,"
        "\"uptime\":%u}",
        wifi_manager_is_connected() ? "true" : "false",
        ssid_esc,
        ip_esc,
        printer_is_connected() ? "true" : "false",
        (unsigned)tcp_server_get_job_count(),
        (unsigned)uptime_s);
}

/* ===========================================================
 *  Ring buffer
 * =========================================================== */

static void log_ring_push(const char *line)
{
    xSemaphoreTake(s_log_mutex, portMAX_DELAY);

    int write_idx;
    if (s_log_count < LOG_RING_LINES) {
        write_idx = (s_log_head + s_log_count) % LOG_RING_LINES;
        s_log_count++;
    } else {
        /* Ring is full — overwrite the oldest slot and advance head */
        write_idx  = s_log_head;
        s_log_head = (s_log_head + 1) % LOG_RING_LINES;
    }

    strlcpy(s_log_ring[write_idx], line, LOG_LINE_MAX);
    xSemaphoreGive(s_log_mutex);
}

/* ===========================================================
 *  WebSocket client list management
 * =========================================================== */

static void ws_client_add(int fd)
{
    xSemaphoreTake(s_ws_mutex, portMAX_DELAY);
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (s_ws_fds[i] < 0) {
            s_ws_fds[i] = fd;
            break;
        }
    }
    xSemaphoreGive(s_ws_mutex);
}

static void ws_client_remove(int fd)
{
    xSemaphoreTake(s_ws_mutex, portMAX_DELAY);
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (s_ws_fds[i] == fd) {
            s_ws_fds[i] = -1;
            break;
        }
    }
    xSemaphoreGive(s_ws_mutex);
}

/* ===========================================================
 *  Async WebSocket broadcast (called via httpd_queue_work)
 * =========================================================== */

/*
 * ws_broadcast_cb — sends the JSON string in arg to every connected client.
 * arg is a malloc'd C string; this function always frees it.
 * Runs in the HTTP server task context.
 */
static void ws_broadcast_cb(void *arg)
{
    char *msg = (char *)arg;

    httpd_ws_frame_t frame = {
        .final      = true,
        .fragmented = false,
        .type       = HTTPD_WS_TYPE_TEXT,
        .payload    = (uint8_t *)msg,
        .len        = strlen(msg),
    };

    xSemaphoreTake(s_ws_mutex, portMAX_DELAY);
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (s_ws_fds[i] < 0) continue;
        if (httpd_ws_send_frame_async(s_httpd, s_ws_fds[i], &frame) != ESP_OK) {
            s_ws_fds[i] = -1;   /* client disconnected */
        }
    }
    xSemaphoreGive(s_ws_mutex);

    free(msg);
}

/*
 * send_history_cb — queued when a new WebSocket client connects.
 * Sends all buffered log lines followed by a status update to that fd.
 * arg is a malloc'd int* holding the client fd.
 * Runs in the HTTP server task context.
 */
static void send_history_cb(void *arg)
{
    int fd = *(int *)arg;
    free(arg);

    /* ---- Snapshot the ring buffer ---- */
    char *snap = malloc((size_t)LOG_RING_LINES * LOG_LINE_MAX);
    if (!snap) return;

    int snap_count, snap_start;
    xSemaphoreTake(s_log_mutex, portMAX_DELAY);
    snap_count = s_log_count;
    snap_start = s_log_head;
    for (int i = 0; i < snap_count; i++) {
        int idx = (snap_start + i) % LOG_RING_LINES;
        strlcpy(snap + (size_t)i * LOG_LINE_MAX, s_log_ring[idx], LOG_LINE_MAX);
    }
    xSemaphoreGive(s_log_mutex);

    /* ---- Send history lines ---- */
    char json_buf[LOG_JSON_MAX];
    for (int i = 0; i < snap_count; i++) {
        build_log_json(snap + (size_t)i * LOG_LINE_MAX, json_buf, sizeof(json_buf));
        httpd_ws_frame_t f = {
            .final   = true,
            .type    = HTTPD_WS_TYPE_TEXT,
            .payload = (uint8_t *)json_buf,
            .len     = strlen(json_buf),
        };
        if (httpd_ws_send_frame_async(s_httpd, fd, &f) != ESP_OK) {
            ws_client_remove(fd);
            free(snap);
            return;
        }
    }
    free(snap);

    /* ---- Send current status ---- */
    char status_buf[STATUS_JSON_MAX];
    build_status_json(status_buf, sizeof(status_buf));
    httpd_ws_frame_t sf = {
        .final   = true,
        .type    = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)status_buf,
        .len     = strlen(status_buf),
    };
    if (httpd_ws_send_frame_async(s_httpd, fd, &sf) != ESP_OK) {
        ws_client_remove(fd);
    }
}

/* ===========================================================
 *  Custom vprintf — captures every ESP_LOGx line
 * =========================================================== */

static int web_log_vprintf(const char *fmt, va_list args)
{
    /* Copy va_list before the original vprintf consumes it */
    va_list args_copy;
    va_copy(args_copy, args);

    /* 1. Forward to UART (serial monitor still works) */
    int ret = s_orig_vprintf(fmt, args);

    /* 2. Format into a local buffer */
    char line[LOG_LINE_MAX];
    vsnprintf(line, sizeof(line), fmt, args_copy);
    va_end(args_copy);

    /* 3. Strip ANSI color codes and trailing newline */
    strip_ansi(line);
    int n = (int)strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
        line[--n] = '\0';
    }
    if (n == 0) return ret;

    /* 4. Push to ring buffer (mutex taken + released inside) */
    log_ring_push(line);

    /* 5. Queue a WebSocket broadcast — only when httpd is running.
     *    httpd_queue_work() returns an error if the queue is full;
     *    we silently drop the broadcast rather than block. */
    if (s_httpd) {
        char *msg = malloc(LOG_JSON_MAX);
        if (msg) {
            build_log_json(line, msg, LOG_JSON_MAX);
            if (httpd_queue_work(s_httpd, ws_broadcast_cb, msg) != ESP_OK) {
                free(msg);
            }
        }
    }

    return ret;
}

/* ===========================================================
 *  HTTP handlers
 * =========================================================== */

/* GET / — serve the dashboard HTML */
static esp_err_t root_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, WEB_UI_HTML, (ssize_t)(sizeof(WEB_UI_HTML) - 1));
    return ESP_OK;
}

/* POST /restart — reboot after sending a response */
static esp_err_t restart_handler(httpd_req_t *req)
{
    httpd_resp_sendstr(req, "Restarting...");
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
    return ESP_OK;  /* never reached */
}

/* POST /update — receive raw firmware binary and perform OTA update.
 *
 * Client sends the .bin file as the request body with:
 *   Content-Type: application/octet-stream
 *   Content-Length: <file size>
 *
 * On success: sets the new boot partition and reboots.
 * On failure: returns HTTP 500 with a short error string.
 */
#define OTA_RECV_BUF  4096

static esp_err_t update_handler(httpd_req_t *req)
{
    const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
    if (!update_part) {
        ESP_LOGE(TAG, "OTA: no update partition found");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "No OTA partition");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "OTA: writing to partition '%s' at 0x%08x",
             update_part->label, (unsigned)update_part->address);

    esp_ota_handle_t ota_handle;
    esp_err_t err = esp_ota_begin(update_part, OTA_WITH_SEQUENTIAL_WRITES,
                                  &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "OTA begin failed");
        return ESP_FAIL;
    }

    char *buf = malloc(OTA_RECV_BUF);
    if (!buf) {
        esp_ota_abort(ota_handle);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Out of memory");
        return ESP_FAIL;
    }

    int remaining = req->content_len;
    ESP_LOGI(TAG, "OTA: firmware size %d bytes", remaining);

    while (remaining > 0) {
        int to_read = (remaining < OTA_RECV_BUF) ? remaining : OTA_RECV_BUF;
        int received = httpd_req_recv(req, buf, to_read);
        if (received < 0) {
            if (received == HTTPD_SOCK_ERR_TIMEOUT) continue;
            ESP_LOGE(TAG, "OTA: recv error %d", received);
            free(buf);
            esp_ota_abort(ota_handle);
            return ESP_FAIL;
        }

        err = esp_ota_write(ota_handle, buf, (size_t)received);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_write: %s", esp_err_to_name(err));
            free(buf);
            esp_ota_abort(ota_handle);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                "OTA write failed");
            return ESP_FAIL;
        }
        remaining -= received;
    }

    free(buf);

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "OTA validation failed — wrong firmware?");
        return ESP_FAIL;
    }

    err = esp_ota_set_boot_partition(update_part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "OTA set boot partition failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "OTA complete — rebooting into new firmware");
    httpd_resp_sendstr(req, "OK");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;  /* never reached */
}

/*
 * GET /ws — WebSocket handler.
 *
 * Called with req->method == HTTP_GET on the initial upgrade handshake.
 * Called again for every subsequent frame from the client.
 *
 * Client sends the text "status" to request a status push.
 */
static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        /* WebSocket handshake — register this client and queue history send */
        int fd = httpd_req_to_sockfd(req);
        ws_client_add(fd);

        int *fd_arg = malloc(sizeof(int));
        if (fd_arg) {
            *fd_arg = fd;
            if (httpd_queue_work(s_httpd, send_history_cb, fd_arg) != ESP_OK) {
                free(fd_arg);
            }
        }
        return ESP_OK;
    }

    /* ---- Receive incoming WebSocket frame ---- */

    /* Step 1: probe frame length without copying payload */
    httpd_ws_frame_t frame = {0};
    esp_err_t ret = httpd_ws_recv_frame(req, &frame, 0);
    if (ret != ESP_OK) return ret;

    if (frame.len == 0) return ESP_OK;  /* ping or empty frame */

    /* Step 2: allocate and receive payload */
    uint8_t *buf = calloc(1, frame.len + 1);
    if (!buf) return ESP_ERR_NO_MEM;
    frame.payload = buf;

    ret = httpd_ws_recv_frame(req, &frame, frame.len);
    if (ret != ESP_OK) {
        free(buf);
        return ret;
    }

    /* Handle CLOSE frame */
    if (frame.type == HTTPD_WS_TYPE_CLOSE) {
        ws_client_remove(httpd_req_to_sockfd(req));
        free(buf);
        return ESP_OK;
    }

    /* Handle "status" request: reply directly from the handler context */
    if (frame.type == HTTPD_WS_TYPE_TEXT &&
        frame.len == 6 &&
        memcmp(buf, "status", 6) == 0)
    {
        char status_buf[STATUS_JSON_MAX];
        build_status_json(status_buf, sizeof(status_buf));
        httpd_ws_frame_t resp = {
            .final   = true,
            .type    = HTTPD_WS_TYPE_TEXT,
            .payload = (uint8_t *)status_buf,
            .len     = strlen(status_buf),
        };
        ret = httpd_ws_send_frame(req, &resp);
    }

    free(buf);
    return ret;
}

/* ===========================================================
 *  Public API
 * =========================================================== */

esp_err_t web_server_start(void)
{
    /* Initialise shared state */
    s_ws_mutex  = xSemaphoreCreateMutex();
    s_log_mutex = xSemaphoreCreateMutex();
    for (int i = 0; i < MAX_WS_CLIENTS; i++) s_ws_fds[i] = -1;

    /* Install our vprintf shim (UART output continues via s_orig_vprintf) */
    s_orig_vprintf = esp_log_set_vprintf(web_log_vprintf);

    /* Configure and start httpd */
    httpd_config_t config  = HTTPD_DEFAULT_CONFIG();
    config.stack_size       = 8192;
    config.max_open_sockets = MAX_WS_CLIENTS + 3;  /* WS clients + spare HTTP conns */

    if (httpd_start(&s_httpd, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server");
        return ESP_FAIL;
    }

    /* GET / — dashboard page */
    static const httpd_uri_t uri_root = {
        .uri     = "/",
        .method  = HTTP_GET,
        .handler = root_handler,
    };
    httpd_register_uri_handler(s_httpd, &uri_root);

    /* GET /ws — WebSocket endpoint */
    static const httpd_uri_t uri_ws = {
        .uri          = "/ws",
        .method       = HTTP_GET,
        .handler      = ws_handler,
        .is_websocket = true,
    };
    httpd_register_uri_handler(s_httpd, &uri_ws);

    /* POST /restart */
    static const httpd_uri_t uri_restart = {
        .uri     = "/restart",
        .method  = HTTP_POST,
        .handler = restart_handler,
    };
    httpd_register_uri_handler(s_httpd, &uri_restart);

    /* POST /update — OTA firmware upload */
    static const httpd_uri_t uri_update = {
        .uri     = "/update",
        .method  = HTTP_POST,
        .handler = update_handler,
    };
    httpd_register_uri_handler(s_httpd, &uri_update);

    ESP_LOGI(TAG, "Web UI: http://esp32-printer.local  (port 80)");
    return ESP_OK;
}
