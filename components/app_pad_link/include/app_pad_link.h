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

typedef enum {
    APP_PAD_LINK_OFF = 0,     /**< Not started, or stopped. */
    APP_PAD_LINK_READY,       /**< Radio up; send() broadcasts. */
    APP_PAD_LINK_ERROR,       /**< Start failed; send() is a no-op. */
} app_pad_link_status_t;

typedef struct {
    uint8_t channel;          /**< Wi-Fi channel 1..13; 0 selects the default. */
} app_pad_link_config_t;

typedef struct {
    app_pad_link_status_t status;
    uint8_t channel;
    uint32_t sent;            /**< Packets handed to the radio, wraps. */
    uint32_t failed;          /**< Packets the radio refused, wraps. */
} app_pad_link_stats_t;

/** Start the process-wide link; NULL config uses the defaults. Returns true when
 * ready. A failed start leaves the link in APP_PAD_LINK_ERROR. */
bool app_pad_link_start(const app_pad_link_config_t *config);
/** Stop the link and release what start acquired; safe when not started. */
void app_pad_link_stop(void);
/** Broadcast one packet (1..250 bytes) without waiting; false if not sent. */
bool app_pad_link_send(const uint8_t *data, size_t length);
/** Snapshot of status and counters. */
app_pad_link_stats_t app_pad_link_stats(void);
/** Short label for the status bar, such as "ESP-NOW CH 1"; never NULL. */
const char *app_pad_link_label(void);

#ifdef __cplusplus
}
#endif
