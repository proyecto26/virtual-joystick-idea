// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include "include/app_game_runtime.h"
/* Engine Host accepts source lists, not component include paths. Reference only
 * the model's public header so these translation units work on both targets. */
#include "../app_game/include/app_game.h"
#include "../app_pad/include/pad_packet.h"
#include "../app_pad_link/include/app_pad_link.h"
#include "private/game_config.h"
#include "private/game_view.h"
#include "raylib_lite_raylib.h"

typedef struct {
    app_game_handle_t game;
    uint16_t sequence;                 /* Sequence of the last encoded packet. */
    uint32_t packets;                  /* Packets encoded since start, wraps. */
    uint8_t packet[PAD_PACKET_SIZE];   /* Last encoded controller packet. */
    bool streaming;                    /* False once the neutral packet after a pause went out. */
    bool link_requested;               /* The radio start was requested after the first frame. */
    uint8_t link_channel;              /* Channel last handed to the link; 0 before the first tick. */
    bool link_degraded;                /* Sends failed over the last window with none succeeding. */
    uint32_t window_ticks;             /* Ticks into the current link health window. */
    uint32_t window_sent;              /* Link counters at the start of the window. */
    uint32_t window_failed;
} host_state_t;

/* Re-evaluate the link health once per second of ticks. */
static void track_link_health(host_state_t *state)
{
    if (++state->window_ticks < GAME_TICK_HZ) {
        return;
    }
    const app_pad_link_stats_t stats = app_pad_link_stats();
    const uint32_t sent = stats.sent - state->window_sent;
    const uint32_t failed = stats.failed - state->window_failed;
    state->link_degraded = stats.status == APP_PAD_LINK_READY && failed > 0U && sent == 0U;
    state->window_ticks = 0;
    state->window_sent = stats.sent;
    state->window_failed = stats.failed;
}

/* Map the model state onto the wire packet; see README.md#packet-protocol. */
static pad_packet_state_t packet_from_state(const app_game_state_t *st, uint16_t sequence)
{
    pad_packet_state_t packet = {
        .sequence = sequence,
        .x = st->axis_x,
        .y = st->axis_y,
        .buttons = st->packet_buttons,
        .hat = (uint8_t)st->hat,
    };
    packet.flags |= st->mode == APP_GAME_MODE_DPAD ? PAD_PACKET_FLAG_DPAD : 0U;
    packet.flags |= st->stick_active ? PAD_PACKET_FLAG_ACTIVE : 0U;
    return packet;
}

static int initialize(void *value, const char *asset_root)
{
    (void)asset_root;
    host_state_t *state = value;
    const app_game_config_t config = {GAME_WIDTH, GAME_HEIGHT};
    if (app_game_create(&config, &state->game) != APP_GAME_OK) {
        return -1;
    }
    InitWindow(GAME_WIDTH, GAME_HEIGHT, GAME_TITLE);
    SetTargetFPS(GAME_TICK_HZ);
    return 0;
}

static void shutdown(void *value)
{
    host_state_t *state = value;
    app_pad_link_stop();
    app_game_destroy(&state->game);
}

static void input(void *value, const raylib_lite_game_input_v1_t *event)
{
    host_state_t *state = value;
    if (!event) {
        return;
    }
    if (event->type == RAYLIB_LITE_GAME_INPUT_POINTER) {
        /* Every touch track goes to the model, which assigns it to a control. */
        app_game_set_pointer(state->game, event->track_id, event->x, event->y, event->pressed);
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_CONTROL) {
        switch (event->code) {
        case RAYLIB_LITE_GAME_CONTROL_PAUSE: app_game_set_paused(state->game, true); break;
        case RAYLIB_LITE_GAME_CONTROL_RESUME: app_game_set_paused(state->game, false); break;
        case RAYLIB_LITE_GAME_CONTROL_RESET: app_game_reset(state->game); break;
        default: break;
        }
    } else if (event->type == RAYLIB_LITE_GAME_INPUT_ACTION && event->pressed) {
        if (event->code == GAME_ACTION_RESET) {
            app_game_reset(state->game);
        }
        if (event->code == GAME_ACTION_PAUSE) {
            const app_game_state_t *st = app_game_state(state->game);
            app_game_set_paused(state->game, st && !st->paused);
        }
    }
}

static void update(void *value)
{
    host_state_t *state = value;
    app_game_update(state->game);
    const app_game_state_t *st = app_game_state(state->game);
    if (st && st->channel != state->link_channel) {
        /* The CH button: the link retunes now if it is up, or starts on it. */
        state->link_channel = st->channel;
        (void)app_pad_link_set_channel(st->channel);
    }
    if (!st || (st->paused && !state->streaming)) {
        return;
    }
    /* One packet per tick: a steady stream doubles as the receivers' heartbeat.
     * Pausing releases every control, so the last packet before silence is neutral. */
    const pad_packet_state_t packet = packet_from_state(st, (uint16_t)(state->sequence + 1U));
    if (pad_packet_encode(&packet, state->packet, sizeof(state->packet)) == PAD_PACKET_OK) {
        state->sequence = packet.sequence;
        ++state->packets;
        state->streaming = !st->paused;
        (void)app_pad_link_send(state->packet, sizeof(state->packet));
    }
    track_link_health(state);
}

static int render(void *value)
{
    const app_game_handle_t game = ((host_state_t *)value)->game;
    if (!game) {
        return -1;
    }
    BeginDrawing();
    if (!raylib_lite_raylib_frame_available()) {
        EndDrawing();
        return -1;
    }
    ClearBackground(BLACK);
    const app_pad_link_stats_t stats = app_pad_link_stats();
    const game_view_link_t link = {
        .label = app_pad_link_label(),
        .ready = stats.status == APP_PAD_LINK_READY,
        .degraded = ((host_state_t *)value)->link_degraded,
        .sent = stats.sent,
    };
    game_view_draw(app_game_state(game), app_game_layout(game), &link, GAME_WIDTH, GAME_HEIGHT);
    EndDrawing();
    host_state_t *state = value;
    if (!state->link_requested) {
        /* Start the radio only after the first frame is submitted, and in the
         * background: ESP-Iris marks the image healthy on the first present and
         * must never wait for Wi-Fi. The controller keeps working without it. */
        state->link_requested = true;
        (void)app_pad_link_start(NULL);
    }
    return 0;
}

static uint32_t state_hash(const void *value)
{
    const app_game_state_t *st = app_game_state(((const host_state_t *)value)->game);
    if (!st) {
        return 0;
    }
    /* Hash named fields, avoiding platform-dependent struct padding. */
    uint32_t hash = st->tick;
    hash = hash * 31U + (uint32_t)st->mode;
    hash = hash * 31U + st->channel;
    hash = hash * 31U + st->stick_active;
    hash = hash * 31U + (uint32_t)(uint16_t)st->axis_x;
    hash = hash * 31U + (uint32_t)(uint16_t)st->axis_y;
    hash = hash * 31U + (uint32_t)st->hat;
    hash = hash * 31U + st->buttons;
    hash = hash * 31U + st->packet_buttons;
    hash = hash * 31U + st->tracks;
    return hash * 31U + st->paused;
}

static int state_json(const void *value, char *output, size_t capacity)
{
    if (!output || !capacity) {
        return -1;
    }
    const host_state_t *state = value;
    const app_game_state_t *st = app_game_state(state->game);
    if (!st) {
        return -1;
    }
    char hex[PAD_PACKET_SIZE * 2 + 1];
    for (int i = 0; i < PAD_PACKET_SIZE; ++i) {
        snprintf(&hex[i * 2], 3, "%02x", state->packet[i]);
    }
    int size = snprintf(output, capacity,
                        "{\"phase\":\"%s\",\"tick\":%lu,\"mode\":\"%s\",\"channel\":%u,\"stick_active\":%s,"
                        "\"axis_x\":%d,\"axis_y\":%d,\"hat\":%d,\"buttons\":%u,\"packet_buttons\":%u,\"tracks\":%u,"
                        "\"origin_x\":%d,\"origin_y\":%d,\"knob_x\":%d,\"knob_y\":%d,"
                        "\"packets\":%lu,\"sequence\":%u,\"packet\":\"%s\",\"link\":\"%s\",\"link_sent\":%lu,"
                        "\"link_failed\":%lu,\"link_channel\":%u,\"link_degraded\":%s,\"state_hash\":\"%08lx\"}",
                        st->paused ? "paused" : "running", (unsigned long)st->tick,
                        st->mode == APP_GAME_MODE_DPAD ? "dpad" : "stick", (unsigned)st->channel,
                        st->stick_active ? "true" : "false", st->axis_x, st->axis_y, (int)st->hat,
                        (unsigned)st->buttons, (unsigned)st->packet_buttons, (unsigned)st->tracks,
                        (int)st->origin_x, (int)st->origin_y, (int)st->knob_x, (int)st->knob_y,
                        (unsigned long)state->packets, (unsigned)state->sequence, hex, app_pad_link_label(),
                        (unsigned long)app_pad_link_stats().sent, (unsigned long)app_pad_link_stats().failed,
                        (unsigned)app_pad_link_stats().channel, state->link_degraded ? "true" : "false",
                        (unsigned long)state_hash(value));
    return size < 0 || (size_t)size >= capacity ? -1 : size;
}

static const raylib_lite_game_module_v1_t s_module = {
    .descriptor = {
        RAYLIB_LITE_GAME_MODULE_ABI_V1, GAME_NAME, GAME_TITLE,
        GAME_WIDTH, GAME_HEIGHT, GAME_TICK_HZ, GAME_MAX_POINTERS
    },
    .state_size = sizeof(host_state_t),
    .initialize = initialize, .shutdown = shutdown, .input = input,
    .update = update, .render = render,
    .state_hash = state_hash, .state_json = state_json,
};

const raylib_lite_game_module_v1_t *app_game_runtime_module(void)
{
    return &s_module;
}
