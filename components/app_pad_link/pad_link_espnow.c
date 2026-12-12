// SPDX-License-Identifier: MIT
/* ESP-NOW broadcast transport. The radio is one per chip, so the link is a
 * process-wide singleton. The game loop calls start/stop/send/stats/label; the
 * radio comes up in a low-priority task so Wi-Fi never delays a frame or the
 * ESP-Iris first-frame acceptance. The status is the hand-off point: the start
 * task fills every field first and publishes READY last with release ordering.
 * The ESP-NOW send callback (Wi-Fi task) only updates the atomic counters. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "include/app_pad_link.h"

#define MAX_CHANNEL 13
/* Log the counters every this many send calls (5 s at the 30 Hz tick). */
#define STATS_LOG_INTERVAL 150U
#define START_TASK_STACK   4096
#define START_TASK_PRIO    (tskIDLE_PRIORITY + 1)
#define STOP_WAIT_MS       3000

static const char *TAG = "pad_link";
static const uint8_t BROADCAST[ESP_NOW_ETH_ALEN] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static struct {
    atomic_int status;              /* app_pad_link_status_t */
    atomic_bool cancel;             /* Stop asked the start task to give up. */
    SemaphoreHandle_t start_done;   /* Given when the start task exits. */
    uint8_t channel;
    uint16_t start_delay_ms;
    bool wifi_owned;
    bool netif_owned;
    bool espnow_started;
    esp_netif_t *sta_netif;
    uint32_t send_calls;
    char label[24];
    atomic_uint_fast32_t sent;
    atomic_uint_fast32_t failed;
} s_link;

static app_pad_link_status_t status_load(void)
{
    return (app_pad_link_status_t)atomic_load_explicit(&s_link.status, memory_order_acquire);
}

static void on_sent(const esp_now_send_info_t *info, esp_now_send_status_t status)
{
    (void)info;
    if (status == ESP_NOW_SEND_SUCCESS) {
        atomic_fetch_add(&s_link.sent, 1);
    } else {
        atomic_fetch_add(&s_link.failed, 1);
    }
}

/* Same order as the BSP's mosaico_peer_link: NVS, netif, default event loop,
 * default STA netif, Wi-Fi, then the fixed channel. */
static esp_err_t start_wifi(uint8_t channel)
{
    /* Wi-Fi keeps PHY calibration in the application's own "nvs" partition.
     * Never erase it here: a failure only disables the link. */
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "nvs init");
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    s_link.sta_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!s_link.sta_netif) {
        s_link.sta_netif = esp_netif_create_default_wifi_sta();
        ESP_RETURN_ON_FALSE(s_link.sta_netif, ESP_ERR_NO_MEM, TAG, "sta netif");
        s_link.netif_owned = true;
    }
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init);
    if (err == ESP_OK) {
        s_link.wifi_owned = true;
    } else if (err != ESP_ERR_WIFI_INIT_STATE) {
        return err;
    }
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    err = esp_wifi_start();
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_STOPPED) {
        return err;
    }
    /* Power save adds tens of milliseconds of latency to every packet. */
    ESP_RETURN_ON_ERROR(esp_wifi_set_ps(WIFI_PS_NONE), TAG, "power save");
    return esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
}

static esp_err_t start_espnow(void)
{
    ESP_RETURN_ON_ERROR(esp_now_init(), TAG, "esp_now init");
    s_link.espnow_started = true;
    ESP_RETURN_ON_ERROR(esp_now_register_send_cb(on_sent), TAG, "send callback");
    esp_now_peer_info_t peer = {
        .channel = 0,   /* Follow the current STA channel. */
        .ifidx = WIFI_IF_STA,
        .encrypt = false,
    };
    memcpy(peer.peer_addr, BROADCAST, sizeof(BROADCAST));
    const esp_err_t err = esp_now_add_peer(&peer);
    return err == ESP_ERR_ESPNOW_EXIST ? ESP_OK : err;
}

static void release_radio(void)
{
    if (s_link.espnow_started) {
        (void)esp_now_unregister_send_cb();
        (void)esp_now_deinit();
        s_link.espnow_started = false;
    }
    if (s_link.wifi_owned) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        s_link.wifi_owned = false;
    }
    if (s_link.netif_owned) {
        esp_netif_destroy_default_wifi(s_link.sta_netif);
        s_link.netif_owned = false;
    }
    s_link.sta_netif = NULL;
}

static void start_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(s_link.start_delay_ms));
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!atomic_load(&s_link.cancel)) {
        const size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        err = s_link.channel <= MAX_CHANNEL ? start_wifi(s_link.channel) : ESP_ERR_INVALID_ARG;
        if (err == ESP_OK) {
            err = start_espnow();
        }
        ESP_LOGI(TAG, "radio start %s; internal heap %u -> %u bytes", esp_err_to_name(err),
                 (unsigned)before, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
    if (err == ESP_OK) {
        snprintf(s_link.label, sizeof(s_link.label), "ESP-NOW CH %u", (unsigned)s_link.channel);
        atomic_store_explicit(&s_link.status, APP_PAD_LINK_READY, memory_order_release);
        ESP_LOGI(TAG, "broadcasting controller packets on channel %u", (unsigned)s_link.channel);
    } else {
        release_radio();
        snprintf(s_link.label, sizeof(s_link.label), "NO RADIO");
        atomic_store_explicit(&s_link.status, APP_PAD_LINK_ERROR, memory_order_release);
        ESP_LOGE(TAG, "ESP-NOW link unavailable: %s", esp_err_to_name(err));
    }
    xSemaphoreGive(s_link.start_done);
    vTaskDelete(NULL);
}

bool app_pad_link_start(const app_pad_link_config_t *config)
{
    if (status_load() != APP_PAD_LINK_OFF) {
        return true;
    }
    if (!s_link.start_done) {
        s_link.start_done = xSemaphoreCreateBinary();
        if (!s_link.start_done) {
            return false;
        }
    }
    const uint8_t channel = config ? config->channel : 0;
    const uint16_t delay = config ? config->start_delay_ms : 0;
    s_link.channel = channel ? channel : APP_PAD_LINK_DEFAULT_CHANNEL;
    s_link.start_delay_ms = delay ? delay : APP_PAD_LINK_DEFAULT_START_DELAY_MS;
    atomic_store(&s_link.cancel, false);
    atomic_store(&s_link.sent, 0);
    atomic_store(&s_link.failed, 0);
    atomic_store_explicit(&s_link.status, APP_PAD_LINK_STARTING, memory_order_release);
    if (xTaskCreate(start_task, "pad_link_start", START_TASK_STACK, NULL, START_TASK_PRIO, NULL) != pdPASS) {
        atomic_store_explicit(&s_link.status, APP_PAD_LINK_OFF, memory_order_release);
        return false;
    }
    return true;
}

void app_pad_link_stop(void)
{
    if (status_load() == APP_PAD_LINK_STARTING) {
        atomic_store(&s_link.cancel, true);
        if (xSemaphoreTake(s_link.start_done, pdMS_TO_TICKS(STOP_WAIT_MS)) != pdTRUE) {
            /* The start task still owns the radio; leave it rather than race it. */
            ESP_LOGW(TAG, "radio start still running; not stopping it");
            return;
        }
    } else if (s_link.start_done) {
        (void)xSemaphoreTake(s_link.start_done, 0);
    }
    release_radio();
    atomic_store_explicit(&s_link.status, APP_PAD_LINK_OFF, memory_order_release);
}

bool app_pad_link_send(const uint8_t *data, size_t length)
{
    if (status_load() != APP_PAD_LINK_READY || !data || !length || length > ESP_NOW_MAX_DATA_LEN) {
        return false;
    }
    if (++s_link.send_calls % STATS_LOG_INTERVAL == 0U) {
        ESP_LOGI(TAG, "tx: sent=%lu failed=%lu", (unsigned long)atomic_load(&s_link.sent),
                 (unsigned long)atomic_load(&s_link.failed));
    }
    /* Non-blocking: a full ESP-NOW queue drops this packet; the next tick resends state. */
    if (esp_now_send(BROADCAST, data, length) != ESP_OK) {
        atomic_fetch_add(&s_link.failed, 1);
        return false;
    }
    return true;
}

app_pad_link_stats_t app_pad_link_stats(void)
{
    return (app_pad_link_stats_t) {
        .status = status_load(),
        .channel = s_link.channel,
        .sent = (uint32_t)atomic_load(&s_link.sent),
        .failed = (uint32_t)atomic_load(&s_link.failed),
    };
}

const char *app_pad_link_label(void)
{
    const app_pad_link_status_t status = status_load();
    return status == APP_PAD_LINK_READY || status == APP_PAD_LINK_ERROR ? s_link.label : "STARTING";
}
