// SPDX-License-Identifier: MIT
/* ESP-NOW broadcast transport. The radio is one per chip, so the link is a
 * process-wide singleton. The game loop calls start/stop/send/stats/label; the
 * radio comes up in a low-priority task so Wi-Fi never delays a frame or the
 * ESP-Iris first-frame acceptance. The status is the hand-off point: the start
 * task fills every field first and publishes READY last with release ordering.
 * The ESP-NOW send callback (Wi-Fi task) only updates the atomic counters.
 *
 * Channel: set_channel stores the wanted channel (atomic). The start task reads
 * it right before tuning and fills the tuned channel and label before READY.
 * After READY only the game loop retunes, in set_channel, send and label, so a
 * change made while the radio was starting is applied on the next tick. The
 * broadcast peer uses channel 0 (follow the STA channel), so retuning the
 * station is enough. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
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
    atomic_bool worker_active;      /* A start task exists and owns the radio handles. */
    SemaphoreHandle_t start_done;   /* Given once by each start task as it exits. */
    atomic_uint_fast32_t stop_timeouts;
    atomic_uint_fast8_t wanted;     /* Written by the game loop; 0 selects the default. */
    atomic_uint_fast8_t channel;    /* Tuned channel: start task before READY, then the game loop. */
    uint8_t attempted;              /* Game loop: last channel it tried to retune to. */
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

static bool cancelled(void)
{
    return atomic_load(&s_link.cancel);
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

/* Return early from a start step when it failed or a stop arrived meanwhile;
 * the start task then releases whatever was acquired so far. */
#define STEP(expr) do { \
        const esp_err_t step_err_ = (expr); \
        if (step_err_ != ESP_OK) { \
            return step_err_; \
        } \
        if (cancelled()) { \
            return ESP_ERR_INVALID_STATE; \
        } \
    } while (0)

/* Same order as the BSP's mosaico_peer_link: NVS, netif, default event loop,
 * default STA netif, Wi-Fi, then the fixed channel. */
static esp_err_t ok_if(esp_err_t err, esp_err_t also_ok)
{
    return err == also_ok ? ESP_OK : err;
}

static esp_err_t start_wifi(uint8_t channel)
{
    /* Wi-Fi keeps PHY calibration in the application's own "nvs" partition.
     * Never erase it here: a failure only disables the link. */
    STEP(nvs_flash_init());
    STEP(ok_if(esp_netif_init(), ESP_ERR_INVALID_STATE));
    STEP(ok_if(esp_event_loop_create_default(), ESP_ERR_INVALID_STATE));
    s_link.sta_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!s_link.sta_netif) {
        s_link.sta_netif = esp_netif_create_default_wifi_sta();
        STEP(s_link.sta_netif ? ESP_OK : ESP_ERR_NO_MEM);
        s_link.netif_owned = true;
    }
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    const esp_err_t err = esp_wifi_init(&init);
    s_link.wifi_owned = err == ESP_OK;
    STEP(ok_if(err, ESP_ERR_WIFI_INIT_STATE));
    STEP(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    STEP(esp_wifi_set_mode(WIFI_MODE_STA));
    STEP(ok_if(esp_wifi_start(), ESP_ERR_WIFI_NOT_STOPPED));
    /* Power save adds tens of milliseconds of latency to every packet. */
    STEP(esp_wifi_set_ps(WIFI_PS_NONE));
    STEP(esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));
    return ESP_OK;
}

static esp_err_t start_espnow(void)
{
    const esp_err_t err = esp_now_init();
    s_link.espnow_started = err == ESP_OK;
    STEP(err);
    STEP(esp_now_register_send_cb(on_sent));
    esp_now_peer_info_t peer = {
        .channel = 0,   /* Follow the current STA channel. */
        .ifidx = WIFI_IF_STA,
        .encrypt = false,
    };
    memcpy(peer.peer_addr, BROADCAST, sizeof(BROADCAST));
    STEP(ok_if(esp_now_add_peer(&peer), ESP_ERR_ESPNOW_EXIST));
    return ESP_OK;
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

static void publish(app_pad_link_status_t status)
{
    atomic_store_explicit(&s_link.status, status, memory_order_release);
}

static void start_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(s_link.start_delay_ms));
    esp_err_t err = ESP_ERR_INVALID_STATE;
    /* The newest wanted channel, including one set while this task waited. */
    const uint8_t wanted = (uint8_t)atomic_load(&s_link.wanted);
    const uint8_t channel = wanted ? wanted : APP_PAD_LINK_DEFAULT_CHANNEL;
    atomic_store(&s_link.channel, channel);
    if (!cancelled()) {
        const size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        err = channel <= MAX_CHANNEL ? start_wifi(channel) : ESP_ERR_INVALID_ARG;
        if (err == ESP_OK) {
            err = start_espnow();
        }
        ESP_LOGI(TAG, "radio start %s; internal heap %u -> %u bytes", esp_err_to_name(err),
                 (unsigned)before, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
    int expected = APP_PAD_LINK_STARTING;
    if (err == ESP_OK) {
        snprintf(s_link.label, sizeof(s_link.label), "ESP-NOW CH %u", (unsigned)channel);
    }
    /* READY is published only if nobody asked to stop; a STOPPING status or the
     * cancel flag means this task releases the radio itself. */
    if (err == ESP_OK && !cancelled() &&
            atomic_compare_exchange_strong_explicit(&s_link.status, &expected, APP_PAD_LINK_READY,
                                                    memory_order_acq_rel, memory_order_acquire)) {
        ESP_LOGI(TAG, "broadcasting controller packets on channel %u", (unsigned)channel);
    } else {
        release_radio();
        if (cancelled()) {
            ESP_LOGI(TAG, "radio start cancelled; radio released");
            publish(APP_PAD_LINK_OFF);
        } else {
            snprintf(s_link.label, sizeof(s_link.label), "NO RADIO");
            publish(APP_PAD_LINK_ERROR);
            ESP_LOGE(TAG, "ESP-NOW link unavailable: %s", esp_err_to_name(err));
        }
    }
    /* Hand radio ownership back to the game loop, then signal completion. */
    atomic_store_explicit(&s_link.worker_active, false, memory_order_release);
    xSemaphoreGive(s_link.start_done);
    vTaskDelete(NULL);
}

static bool fail_start(void)
{
    snprintf(s_link.label, sizeof(s_link.label), "NO RADIO");
    publish(APP_PAD_LINK_ERROR);
    ESP_LOGE(TAG, "cannot create the radio start task");
    return false;
}

bool app_pad_link_start(const app_pad_link_config_t *config)
{
    if (atomic_load_explicit(&s_link.worker_active, memory_order_acquire)) {
        ESP_LOGW(TAG, "previous radio start task still running");
        return false;
    }
    const app_pad_link_status_t status = status_load();
    if (status == APP_PAD_LINK_READY || status == APP_PAD_LINK_STARTING) {
        return true;
    }
    if (!s_link.start_done) {
        s_link.start_done = xSemaphoreCreateBinary();
        if (!s_link.start_done) {
            return fail_start();
        }
    }
    /* Drop a completion token left by an earlier task so stop() only ever
     * waits for the task created below. */
    (void)xSemaphoreTake(s_link.start_done, 0);
    const uint8_t channel = config ? config->channel : 0;
    const uint16_t delay = config ? config->start_delay_ms : 0;
    if (channel) {
        atomic_store(&s_link.wanted, channel);   /* Otherwise keep set_channel's choice. */
    }
    const uint8_t wanted = (uint8_t)atomic_load(&s_link.wanted);
    atomic_store(&s_link.channel, wanted ? wanted : APP_PAD_LINK_DEFAULT_CHANNEL);
    s_link.attempted = 0;
    s_link.start_delay_ms = delay ? delay : APP_PAD_LINK_DEFAULT_START_DELAY_MS;
    s_link.send_calls = 0;
    atomic_store(&s_link.cancel, false);
    atomic_store(&s_link.sent, 0);
    atomic_store(&s_link.failed, 0);
    publish(APP_PAD_LINK_STARTING);
    atomic_store_explicit(&s_link.worker_active, true, memory_order_release);
    if (xTaskCreate(start_task, "pad_link_start", START_TASK_STACK, NULL, START_TASK_PRIO, NULL) != pdPASS) {
        atomic_store_explicit(&s_link.worker_active, false, memory_order_release);
        return fail_start();
    }
    return true;
}

void app_pad_link_stop(void)
{
    if (atomic_load_explicit(&s_link.worker_active, memory_order_acquire)) {
        atomic_store(&s_link.cancel, true);
        int expected = APP_PAD_LINK_STARTING;
        (void)atomic_compare_exchange_strong(&s_link.status, &expected, APP_PAD_LINK_STOPPING);
        if (xSemaphoreTake(s_link.start_done, pdMS_TO_TICKS(STOP_WAIT_MS)) != pdTRUE) {
            /* The task still owns the radio and releases it when it sees the cancel flag. */
            atomic_fetch_add(&s_link.stop_timeouts, 1);
            publish(APP_PAD_LINK_STOPPING);
            ESP_LOGW(TAG, "stop timed out; the start task will release the radio when it ends");
            return;
        }
    }
    /* No start task is running, so the game loop owns the radio handles. */
    release_radio();
    publish(APP_PAD_LINK_OFF);
}

/* Game loop, READY only: retune when the wanted channel differs from the tuned
 * one. Each wanted channel is tried once, so a refusal doesn't retry every tick. */
static bool sync_channel(void)
{
    const uint8_t wanted = (uint8_t)atomic_load(&s_link.wanted);
    if (status_load() != APP_PAD_LINK_READY || !wanted || wanted == atomic_load(&s_link.channel)) {
        return true;
    }
    if (wanted == s_link.attempted) {
        return false;
    }
    s_link.attempted = wanted;
    const esp_err_t err = esp_wifi_set_channel(wanted, WIFI_SECOND_CHAN_NONE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot switch to channel %u: %s", (unsigned)wanted, esp_err_to_name(err));
        return false;
    }
    atomic_store(&s_link.channel, wanted);
    snprintf(s_link.label, sizeof(s_link.label), "ESP-NOW CH %u", (unsigned)wanted);
    ESP_LOGI(TAG, "broadcasting controller packets on channel %u", (unsigned)wanted);
    return true;
}

bool app_pad_link_set_channel(uint8_t channel)
{
    if (channel < 1 || channel > MAX_CHANNEL) {
        return false;
    }
    atomic_store(&s_link.wanted, channel);
    s_link.attempted = 0;
    return sync_channel();
}

bool app_pad_link_send(const uint8_t *data, size_t length)
{
    (void)sync_channel();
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
        .channel = (uint8_t)atomic_load(&s_link.channel),
        .sent = (uint32_t)atomic_load(&s_link.sent),
        .failed = (uint32_t)atomic_load(&s_link.failed),
        .stop_timeouts = (uint32_t)atomic_load(&s_link.stop_timeouts),
    };
}

const char *app_pad_link_label(void)
{
    (void)sync_channel();
    const app_pad_link_status_t status = status_load();
    if (status == APP_PAD_LINK_STOPPING) {
        return "STOPPING";
    }
    return status == APP_PAD_LINK_READY || status == APP_PAD_LINK_ERROR ? s_link.label : "STARTING";
}
