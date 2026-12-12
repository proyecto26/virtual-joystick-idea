// SPDX-License-Identifier: MIT
/* ESP-NOW broadcast transport. The radio is one per chip, so the link is a
 * process-wide singleton: start/stop/send/stats are called from the game loop
 * only, and the send callback (Wi-Fi task) touches the atomic counters only. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "include/app_pad_link.h"

#define MAX_CHANNEL 13
/* Log the counters every this many send calls (5 s at the 30 Hz tick). */
#define STATS_LOG_INTERVAL 150U

static const char *TAG = "pad_link";
static const uint8_t BROADCAST[ESP_NOW_ETH_ALEN] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static struct {
    app_pad_link_status_t status;
    uint8_t channel;
    bool wifi_owned;
    bool espnow_started;
    uint32_t send_calls;
    char label[24];
    atomic_uint_fast32_t sent;
    atomic_uint_fast32_t failed;
} s_link;

static void on_sent(const esp_now_send_info_t *info, esp_now_send_status_t status)
{
    (void)info;
    if (status == ESP_NOW_SEND_SUCCESS) {
        atomic_fetch_add(&s_link.sent, 1);
    } else {
        atomic_fetch_add(&s_link.failed, 1);
    }
}

static esp_err_t start_wifi(uint8_t channel)
{
    /* Wi-Fi keeps PHY calibration in the application's own "nvs" partition.
     * Never erase it here: a failure only disables the link. */
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "nvs init");
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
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

bool app_pad_link_start(const app_pad_link_config_t *config)
{
    if (s_link.status == APP_PAD_LINK_READY) {
        return true;
    }
    const uint8_t requested = config ? config->channel : 0;
    s_link.channel = requested ? requested : APP_PAD_LINK_DEFAULT_CHANNEL;
    atomic_store(&s_link.sent, 0);
    atomic_store(&s_link.failed, 0);
    esp_err_t err = s_link.channel <= MAX_CHANNEL ? start_wifi(s_link.channel) : ESP_ERR_INVALID_ARG;
    if (err == ESP_OK) {
        err = start_espnow();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ESP-NOW link unavailable: %s", esp_err_to_name(err));
        app_pad_link_stop();
        s_link.status = APP_PAD_LINK_ERROR;
        snprintf(s_link.label, sizeof(s_link.label), "NO RADIO");
        return false;
    }
    s_link.status = APP_PAD_LINK_READY;
    snprintf(s_link.label, sizeof(s_link.label), "ESP-NOW CH %u", (unsigned)s_link.channel);
    ESP_LOGI(TAG, "broadcasting controller packets on channel %u", (unsigned)s_link.channel);
    return true;
}

void app_pad_link_stop(void)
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
    s_link.status = APP_PAD_LINK_OFF;
}

bool app_pad_link_send(const uint8_t *data, size_t length)
{
    if (s_link.status != APP_PAD_LINK_READY || !data || !length || length > ESP_NOW_MAX_DATA_LEN) {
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
        .status = s_link.status,
        .channel = s_link.channel,
        .sent = (uint32_t)atomic_load(&s_link.sent),
        .failed = (uint32_t)atomic_load(&s_link.failed),
    };
}

const char *app_pad_link_label(void)
{
    return s_link.status == APP_PAD_LINK_OFF ? "LINK OFF" : s_link.label;
}
