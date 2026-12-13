// SPDX-License-Identifier: MIT
/* ESP-NOW backend of the multi-slot receiver (packet v1, Wi-Fi channel 1 by
 * default, pad_rx_set_channel() picks another).
 *
 * Threads: every public function runs on the game loop; the radio
 * comes up in a one-shot low-priority task so the game never waits on it; the
 * receive callback runs in the Wi-Fi task. Shared state lives in s_rx and is
 * guarded by s_lock (a spinlock: every critical section is a few copies).
 *
 * Channel: the game loop writes the wanted channel under the lock. The start
 * task reads it under the lock right before tuning, and publishes the channel
 * it tuned to together with WAITING. From then on only the game loop retunes
 * (outside the lock, since esp_wifi_set_channel may block): on
 * pad_rx_set_channel() and on every read, so a change made while the radio was
 * starting is applied on the first read after WAITING.
 *
 * Ownership: this receiver must be the only user of Wi-Fi and ESP-NOW in the
 * application (the game never joins a network and ESP-Iris uses USB). Shared
 * plumbing that may already exist (NVS, netif, the default event loop) is
 * borrowed; if the Wi-Fi driver or ESP-NOW is already initialized by someone
 * else, the receiver refuses (NO_RADIO) instead of reconfiguring it. Only what
 * this file created is released when a later step fails. NVS is never erased.
 * Packet acceptance and the slot rules live in pad_rx_core.c, which the Host
 * tests exercise; this file only adds the radio, the lock and the clock. */
#include <string.h>
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "include/pad_rx.h"
#include "private/pad_rx_core.h"

#define MAX_CHANNEL          13
#define START_TASK_STACK     4096
#define START_TASK_PRIORITY  (tskIDLE_PRIORITY + 1)

static const char *TAG = "pad_rx";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static struct {
    /* Game loop only. */
    bool start_requested;
    uint8_t attempted;          /* Last channel the game loop tried to tune to. */
    /* Shared, under s_lock. */
    bool enabled;
    pad_rx_radio_t radio;       /* OFF, STARTING, WAITING (= radio up) or NO_RADIO. */
    uint8_t channel;            /* Wanted channel; written by the game loop. */
    uint8_t tuned;              /* Channel the radio is on; valid once WAITING. */
    pad_rx_core_t core;
} s_rx = {.channel = PAD_RX_DEFAULT_CHANNEL};

/* Start-task bookkeeping: written only by the start task. */
static struct {
    esp_netif_t *netif;
    bool netif_owned, wifi_owned, wifi_started, espnow_started;
} s_own;

static void on_receive(const esp_now_recv_info_t *info, const uint8_t *data, int length)
{
    if (!info || !info->src_addr || !data || length <= 0) {
        return;
    }
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_lock);
    if (s_rx.enabled) {
        (void)pad_rx_core_receive(&s_rx.core, info->src_addr, data, (size_t)length, now);
    }
    portEXIT_CRITICAL(&s_lock);
}

static void release_owned(void)
{
    if (s_own.espnow_started) {
        (void)esp_now_unregister_recv_cb();
        (void)esp_now_deinit();
        s_own.espnow_started = false;
    }
    if (s_own.wifi_started) {
        (void)esp_wifi_stop();
        s_own.wifi_started = false;
    }
    if (s_own.wifi_owned) {
        (void)esp_wifi_deinit();
        s_own.wifi_owned = false;
    }
    if (s_own.netif_owned && s_own.netif) {
        esp_netif_destroy_default_wifi(s_own.netif);
        s_own.netif_owned = false;
    }
    s_own.netif = NULL;
}

static esp_err_t start_radio(uint8_t *channel)
{
    esp_err_t err = nvs_flash_init();          /* Wi-Fi keeps PHY calibration here. */
    if (err != ESP_OK) {
        return err;                            /* Never erase: the radio just stays off. */
    }
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    s_own.netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!s_own.netif) {
        s_own.netif = esp_netif_create_default_wifi_sta();
        if (!s_own.netif) {
            return ESP_ERR_NO_MEM;
        }
        s_own.netif_owned = true;
    }
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&config);
    if (err != ESP_OK) {
        /* ESP_ERR_WIFI_INIT_STATE: another component owns Wi-Fi; do not touch it. */
        return err == ESP_ERR_WIFI_INIT_STATE ? ESP_ERR_INVALID_STATE : err;
    }
    s_own.wifi_owned = true;
    if ((err = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK ||
            (err = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK) {
        return err;
    }
    if ((err = esp_wifi_start()) != ESP_OK) {
        return err;
    }
    s_own.wifi_started = true;
    (void)esp_wifi_set_ps(WIFI_PS_NONE);       /* Power save adds latency to every packet. */
    portENTER_CRITICAL(&s_lock);
    *channel = s_rx.channel;
    portEXIT_CRITICAL(&s_lock);
    if ((err = esp_wifi_set_channel(*channel, WIFI_SECOND_CHAN_NONE)) != ESP_OK) {
        return err;
    }
    if ((err = esp_now_init()) != ESP_OK) {
        return err;                            /* Includes "already initialized elsewhere". */
    }
    s_own.espnow_started = true;
    return esp_now_register_recv_cb(on_receive);
}

static void start_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "starting radio, internal heap free %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    uint8_t channel = 0;
    const esp_err_t err = start_radio(&channel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "radio unavailable: %s", esp_err_to_name(err));
        release_owned();
    } else {
        ESP_LOGI(TAG, "listening on channel %d, internal heap free %u (min %u), stack left %u",
                 channel, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
    portENTER_CRITICAL(&s_lock);
    s_rx.tuned = channel;                      /* Handed to the game loop with WAITING. */
    s_rx.radio = err == ESP_OK ? PAD_RX_WAITING : PAD_RX_NO_RADIO;
    portEXIT_CRITICAL(&s_lock);
    vTaskDelete(NULL);
}

/* Game loop: retune when the radio is up and on another channel than wanted.
 * Each wanted channel is tried once, so a refusal doesn't retry every tick. */
static void sync_channel(void)
{
    portENTER_CRITICAL(&s_lock);
    const bool up = s_rx.radio == PAD_RX_WAITING;
    const uint8_t wanted = s_rx.channel, tuned = s_rx.tuned;
    portEXIT_CRITICAL(&s_lock);
    if (!up || wanted == tuned || wanted == s_rx.attempted) {
        return;
    }
    s_rx.attempted = wanted;
    const esp_err_t err = esp_wifi_set_channel(wanted, WIFI_SECOND_CHAN_NONE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot switch to channel %u: %s", (unsigned)wanted, esp_err_to_name(err));
        return;
    }
    portENTER_CRITICAL(&s_lock);
    s_rx.tuned = wanted;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "listening on channel %u", (unsigned)wanted);
}

void pad_rx_set_channel(uint8_t channel)
{
    if (channel < 1 || channel > MAX_CHANNEL) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    s_rx.channel = channel;
    portEXIT_CRITICAL(&s_lock);
    s_rx.attempted = 0;
    sync_channel();
}

uint8_t pad_rx_channel(void)
{
    portENTER_CRITICAL(&s_lock);
    const uint8_t channel = s_rx.channel;
    portEXIT_CRITICAL(&s_lock);
    return channel;
}

void pad_rx_set_enabled(bool enabled)
{
    portENTER_CRITICAL(&s_lock);
    s_rx.enabled = enabled;
    if (!enabled) {
        pad_rx_core_clear_presses(&s_rx.core);
    }
    portEXIT_CRITICAL(&s_lock);
    if (!enabled || s_rx.start_requested) {
        return;
    }
    /* First enable: bring the radio up in the background, once per boot. */
    s_rx.start_requested = true;
    portENTER_CRITICAL(&s_lock);
    s_rx.radio = PAD_RX_STARTING;
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreate(start_task, "pad_rx_start", START_TASK_STACK, NULL, START_TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the radio start task");
        portENTER_CRITICAL(&s_lock);
        s_rx.radio = PAD_RX_NO_RADIO;
        portEXIT_CRITICAL(&s_lock);
    }
}

void pad_rx_set_join_open(bool open)
{
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_lock);
    pad_rx_core_set_join_open(&s_rx.core, open, now);
    portEXIT_CRITICAL(&s_lock);
}

pad_rx_radio_t pad_rx_read_slots(pad_rx_slot_t out[PAD_RX_MAX_SLOTS])
{
    sync_channel();
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_lock);
    const pad_rx_radio_t radio = !s_rx.enabled ? PAD_RX_OFF : s_rx.radio;
    pad_rx_core_read(&s_rx.core, now, out);
    portEXIT_CRITICAL(&s_lock);
    return radio;
}
