// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../../app_pad/include/pad_stick.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque controller model owned by one loop; no concurrent or ISR access.
 * Lifecycle, touch ownership and timing contracts: ../README.md. */
typedef struct app_game *app_game_handle_t;

/** Simultaneous touch tracks the model follows; extra tracks are ignored. */
#define APP_GAME_MAX_TRACKS 4
/** Every press stays in packet_buttons for at least this many ticks (packets). */
#define APP_GAME_PRESS_MIN_TICKS 2
/** Presses per button remembered between two ticks; extra quick taps merge. */
#define APP_GAME_PRESS_QUEUE 3
/** Wi-Fi channel selected at creation; CH cycles 1 -> 6 -> 11 -> 1. */
#define APP_GAME_DEFAULT_CHANNEL 1

typedef enum {
    APP_GAME_OK = 0,
    APP_GAME_INVALID_ARGUMENT,
    APP_GAME_NO_MEMORY,
} app_game_err_t;

typedef enum {
    APP_GAME_MODE_STICK = 0,   /**< Analog stick with a floating origin. */
    APP_GAME_MODE_DPAD,        /**< 8-way digital pad at a fixed origin. */
} app_game_mode_t;

/** Button indices; bit n of app_game_state_t.buttons is button n. */
typedef enum {
    APP_GAME_BUTTON_A = 0,
    APP_GAME_BUTTON_B,
    APP_GAME_BUTTON_X,
    APP_GAME_BUTTON_Y,
    APP_GAME_BUTTON_SELECT,
    APP_GAME_BUTTON_START,
    APP_GAME_BUTTON_COUNT,
} app_game_button_t;

typedef struct {
    float x, y, w, h;          /**< Pixels; top-left corner and size. */
} app_game_rect_t;

typedef struct {
    float x, y, radius;        /**< Pixels; center and radius. */
} app_game_circle_t;

/** Control geometry derived from the viewport; read-only for views. */
typedef struct {
    float scale;               /**< min(width, height) / 480. */
    float top_bar;             /**< Status bar height in pixels. */
    app_game_rect_t stick_zone;
    app_game_circle_t stick_home;   /**< Resting origin; radius is the knob travel. */
    float knob_radius;
    float dead_zone;           /**< Fraction of travel, 0..0.9. */
    app_game_rect_t mode_button;
    app_game_rect_t channel_button; /**< CH, left of MODE. */
    app_game_circle_t face[4];      /**< A, B, X, Y. */
    app_game_rect_t pill[2];        /**< SELECT, START. */
} app_game_layout_t;

typedef struct {
    uint32_t tick;             /**< Update count, wraps modulo 2^32; not milliseconds. */
    bool paused;
    app_game_mode_t mode;
    bool stick_active;         /**< A finger owns the stick or d-pad. */
    float origin_x, origin_y;  /**< Current stick origin in pixels. */
    float knob_x, knob_y;      /**< Knob center in pixels. */
    int16_t axis_x, axis_y;    /**< -32767..32767, right and up positive. */
    float magnitude;           /**< Stick deflection after the dead zone, 0..1. */
    pad_hat_t hat;             /**< Direction of the stick or d-pad, 0 when centered. */
    uint16_t buttons;          /**< Bit n set while button n is held (the finger, for the view). */
    uint16_t packet_buttons;   /**< Buttons to send this tick: presses latched on touch and
                                *   held for at least APP_GAME_PRESS_MIN_TICKS ticks. */
    uint32_t press_tick[APP_GAME_BUTTON_COUNT];   /**< Tick of each button's last press. */
    uint32_t mode_tick;        /**< Tick of the last mode change. */
    uint8_t channel;           /**< Wi-Fi channel to send on: 1, 6 or 11. */
    uint32_t channel_tick;     /**< Tick of the last channel change. */
    uint8_t tracks;            /**< Touch tracks currently held, 0..APP_GAME_MAX_TRACKS. */
} app_game_state_t;

typedef struct {
    uint16_t width;    /**< Viewport width in pixels, 1..65535. */
    uint16_t height;   /**< Viewport height in pixels, 1..65535. */
} app_game_config_t;

/** Copy config and create a caller-owned model; arguments must be non-NULL.
 * Width/height must be positive; clears *out_handle on failure.
 * Returns APP_GAME_OK, APP_GAME_INVALID_ARGUMENT or APP_GAME_NO_MEMORY. */
app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *out_handle);

/** Free the model and clear the handle; borrowed pointers become invalid.
 * NULL pointer/handle is a no-op. */
void app_game_destroy(app_game_handle_t *handle);

/** Release every touch, center the stick, select stick mode and zero the tick.
 * The channel is kept. */
void app_game_reset(app_game_handle_t handle);
/** Change pause state. Pausing stops ticks and releases every touch. */
void app_game_set_paused(app_game_handle_t handle, bool paused);
/** Feed one touch track (pixels, clamped to the viewport). A track owns the
 * control it went down on until it is released. NULL handle is a no-op. */
void app_game_set_pointer(app_game_handle_t handle, int32_t track_id, int32_t x, int32_t y, bool pressed);
/** Switch between stick and d-pad; releases the stick. NULL is a no-op. */
void app_game_toggle_mode(app_game_handle_t handle);
/** Select the next channel: 1 -> 6 -> 11 -> 1. Touches are kept. NULL is a no-op. */
void app_game_cycle_channel(app_game_handle_t handle);
/** Advance one fixed tick unless paused and resolve packet_buttons for the packet
 * sent this tick; the caller supplies cadence (default 30 Hz). */
void app_game_update(app_game_handle_t handle);
/** Borrow the current state on the owning loop; NULL handle returns NULL. */
const app_game_state_t *app_game_state(app_game_handle_t handle);
/** Borrow the control geometry; NULL handle returns NULL. */
const app_game_layout_t *app_game_layout(app_game_handle_t handle);

#ifdef __cplusplus
}
#endif
