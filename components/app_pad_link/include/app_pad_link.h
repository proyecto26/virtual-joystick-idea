// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Wi-Fi channel used when the configuration leaves it at 0. */
#define APP_PAD_LINK_DEFAULT_CHANNEL 1

/** Delay before the radio starts when the configuration leaves it at 0. */
#define APP_PAD_LINK_DEFAULT_START_DELAY_MS 2000

typedef enum {
    APP_PAD_LINK_OFF = 0,     /**< Not started, or stopped. */
    APP_PAD_LINK_STARTING,    /**< Start requested; the radio is coming up in the background. */
    APP_PAD_LINK_READY,       /**< Radio up; send() broadcasts. */
    APP_PAD_LINK_ERROR,       /**< Start failed; send() is a no-op. */
    APP_PAD_LINK_STOPPING,    /**< Stop timed out; the start task releases the radio when it ends. */
} app_pad_link_status_t;

typedef struct {
    uint8_t channel;          /**< Wi-Fi channel 1..13; 0 selects the default. */
    uint16_t start_delay_ms;  /**< Wait before touching the radio; 0 selects the default. */
} app_pad_link_config_t;

typedef struct {
    app_pad_link_status_t status;
    uint8_t channel;          /**< Channel the radio is on (or will start on). */
    uint32_t sent;            /**< Packets handed to the radio, wraps. */
    uint32_t failed;          /**< Packets the radio refused, wraps. */
    uint32_t stop_timeouts;   /**< Stops that gave up waiting for the start task. */
} app_pad_link_stats_t;

/** Request the process-wide link without blocking; NULL config uses the defaults.
 * Returns false (status ERROR) if the start task cannot be created, or false with
 * the status unchanged while an earlier start task is still running. */
bool app_pad_link_start(const app_pad_link_config_t *config);
/** Stop the link (waits up to 3 s for a start in progress); safe when not started. */
void app_pad_link_stop(void);
/** Use Wi-Fi channel 1..13 from now until reboot; other values return false.
 * READY: retunes at once and returns false if the radio refused. STARTING or
 * stopped: stored, and the radio uses it when it comes up. A non-zero config
 * channel passed to start() replaces it. Game loop only. */
bool app_pad_link_set_channel(uint8_t channel);
/** Broadcast one packet (1..250 bytes) without waiting; false if not sent. */
bool app_pad_link_send(const uint8_t *data, size_t length);
/** Snapshot of status and counters. */
app_pad_link_stats_t app_pad_link_stats(void);
/** Status bar label: "STARTING", "ESP-NOW CH <tuned channel>" or "NO RADIO"; never NULL. */
const char *app_pad_link_label(void);

#ifdef __cplusplus
}
#endif
