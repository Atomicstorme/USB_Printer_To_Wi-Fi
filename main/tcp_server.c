#include <errno.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"

#include "config.h"
#include "printer_host.h"
#include "tcp_server.h"

static const char *TAG = "tcp_server";

static volatile uint32_t s_job_count = 0;

/* ---- Per-connection handler ---- */

static void handle_client(int sock)
{
    uint8_t *buf = malloc(TCP_RX_BUF_SIZE);
    if (!buf) {
        ESP_LOGE(TAG, "Out of memory for receive buffer");
        close(sock);
        return;
    }

    ESP_LOGI(TAG, "Print job started");
    int total = 0;
    int n;

    while ((n = recv(sock, buf, TCP_RX_BUF_SIZE, 0)) > 0) {
        total += n;
        ESP_LOGD(TAG, "Recv %d bytes (job total: %d)", n, total);

        esp_err_t err = printer_send_data(buf, (size_t)n);
        if (err == ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "Printer not connected — data dropped");
        } else if (err != ESP_OK) {
            ESP_LOGE(TAG, "USB send error: %s", esp_err_to_name(err));
            break;
        }
    }

    if (n < 0) {
        ESP_LOGD(TAG, "recv returned %d (errno %d)", n, errno);
    }

    ESP_LOGI(TAG, "Print job done: %d bytes", total);
    s_job_count++;

    free(buf);
    close(sock);
}

/* ---- Server task ---- */

static void tcp_server_task(void *arg)
{
    uint16_t port = (uint16_t)(uintptr_t)arg;

    int server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (server < 0) {
        ESP_LOGE(TAG, "socket() failed: %d", errno);
        vTaskDelete(NULL);
        return;
    }

    /* Allow quick restart without TIME_WAIT delay */
    int opt = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port        = htons(port),
    };

    if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind() failed: %d", errno);
        close(server);
        vTaskDelete(NULL);
        return;
    }

    /* Backlog of 1 — we handle one print job at a time */
    if (listen(server, 1) < 0) {
        ESP_LOGE(TAG, "listen() failed: %d", errno);
        close(server);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Listening on port %u (RAW/JetDirect)", port);

    while (true) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);

        int client = accept(server, (struct sockaddr *)&client_addr, &client_len);
        if (client < 0) {
            ESP_LOGE(TAG, "accept() failed: %d", errno);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, ip, sizeof(ip));
        ESP_LOGI(TAG, "Connection from %s", ip);

        handle_client(client);
    }

    close(server);
    vTaskDelete(NULL);
}

/* ---- Public API ---- */

esp_err_t tcp_server_start(uint16_t port)
{
    BaseType_t rc = xTaskCreate(tcp_server_task, "tcp_server",
                                TASK_STACK_TCP_SERVER,
                                (void *)(uintptr_t)port,
                                TASK_PRIORITY_TCP, NULL);
    return (rc == pdPASS) ? ESP_OK : ESP_FAIL;
}

uint32_t tcp_server_get_job_count(void)
{
    return s_job_count;
}
