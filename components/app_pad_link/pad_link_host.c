// SPDX-License-Identifier: MIT
/* Host simulator stand-in for the ESP-NOW link, selected by game.sim.json.
 * start() is ready at once (no background task) so replays stay deterministic.
 * It accepts every packet and counts it, so replays can check the stream. */
#include "include/app_pad_link.h"

#define MAX_PACKET 250

static app_pad_link_stats_t s_stats;

bool app_pad_link_start(const app_pad_link_config_t *config)
{
    const uint8_t channel = config && config->channel ? config->channel : APP_PAD_LINK_DEFAULT_CHANNEL;
    s_stats = (app_pad_link_stats_t) {
        .status = APP_PAD_LINK_READY, .channel = channel
    };
    return true;
}

void app_pad_link_stop(void)
{
    s_stats.status = APP_PAD_LINK_OFF;
}

bool app_pad_link_send(const uint8_t *data, size_t length)
{
    if (s_stats.status != APP_PAD_LINK_READY || !data || !length || length > MAX_PACKET) {
        return false;
    }
    ++s_stats.sent;
    return true;
}

app_pad_link_stats_t app_pad_link_stats(void)
{
    return s_stats;
}

const char *app_pad_link_label(void)
{
    return s_stats.status == APP_PAD_LINK_READY ? "SIMULATOR" : "STARTING";
}
