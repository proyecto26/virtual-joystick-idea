// SPDX-License-Identifier: Apache-2.0
/* Controller model: layout, touch track ownership, stick/d-pad state and
 * buttons. Pure C; the view and transports only read app_game_state(). */
#include <stdlib.h>
#include "include/app_game.h"

#define REFERENCE_SIZE    480.0f
#define STICK_TRAVEL      84.0f
/* Vertical center of the stick and face buttons at the 480 px reference size. */
#define CONTROLS_CENTER_Y 240.0f
#define STICK_KNOB        36.0f
#define STICK_DEAD_ZONE   0.12f
/* A floating origin stays this multiple of travel away from the zone edges, so the base ring stays on screen. */
#define ORIGIN_MARGIN     1.2f
/* A held button stays pressed until its finger leaves this multiple of its radius. */
#define BUTTON_HOLD_SLACK 1.3f

typedef enum {
    OWNER_NONE = 0,
    OWNER_STICK,
    OWNER_BUTTON,
    OWNER_MODE,
    OWNER_CHANNEL,
} owner_kind_t;

typedef struct {
    bool active;
    int32_t track_id;
    owner_kind_t owner;
    uint8_t button;
    bool inside;       /* Button owners: finger within the hold radius. */
} track_t;

/* Tap stretching for one button: presses are counted when the touch changes,
 * then played out one per packet run, so a tap between two ticks still goes out. */
typedef struct {
    uint8_t queued;    /* Presses seen on touch that have not been sent yet. */
    uint8_t hold;      /* Ticks the press being sent must still stay down. */
} press_latch_t;

struct app_game {
    app_game_config_t config;
    app_game_layout_t layout;
    app_game_state_t state;
    track_t tracks[APP_GAME_MAX_TRACKS];
    press_latch_t latch[APP_GAME_BUTTON_COUNT];
};

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static bool in_rect(const app_game_rect_t *r, float x, float y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static bool in_circle(const app_game_circle_t *c, float x, float y, float slack)
{
    const float dx = x - c->x, dy = y - c->y, r = c->radius * slack;
    return dx * dx + dy * dy <= r * r;
}

static void build_layout(app_game_layout_t *l, float width, float height)
{
    const float s = (width < height ? width : height) / REFERENCE_SIZE;
    const float cx = width * 0.5f;
    *l = (app_game_layout_t) {
        .scale = s,
        .top_bar = 60.0f * s,
        .stick_zone = {0.0f, 64.0f * s, cx, 352.0f * s},
        /* Centered between the header (60) and the SELECT/START row (416). */
        .stick_home = {128.0f * s, CONTROLS_CENTER_Y * s, STICK_TRAVEL * s},
        .knob_radius = STICK_KNOB * s,
        .dead_zone = STICK_DEAD_ZONE,
        .mode_button = {width - 128.0f * s, 14.0f * s, 92.0f * s, 34.0f * s},
        .channel_button = {width - 200.0f * s, 14.0f * s, 64.0f * s, 34.0f * s},
        .face = {
            [APP_GAME_BUTTON_A] = {width - 124.0f * s, (CONTROLS_CENTER_Y + 64.0f) * s, 32.0f * s},
            [APP_GAME_BUTTON_B] = {width - 60.0f * s, CONTROLS_CENTER_Y * s, 32.0f * s},
            [APP_GAME_BUTTON_X] = {width - 188.0f * s, CONTROLS_CENTER_Y * s, 32.0f * s},
            [APP_GAME_BUTTON_Y] = {width - 124.0f * s, (CONTROLS_CENTER_Y - 64.0f) * s, 32.0f * s},
        },
        .pill = {
            {cx - 78.0f * s, 432.0f * s, 70.0f * s, 28.0f * s},
            {cx + 8.0f * s, 432.0f * s, 70.0f * s, 28.0f * s},
        },
    };
}

static void center_stick(app_game_handle_t game)
{
    const app_game_circle_t *home = &game->layout.stick_home;
    app_game_state_t *st = &game->state;
    st->stick_active = false;
    st->origin_x = st->knob_x = home->x;
    st->origin_y = st->knob_y = home->y;
    st->axis_x = st->axis_y = 0;
    st->magnitude = 0.0f;
    st->hat = PAD_HAT_CENTER;
}

static void move_stick(app_game_handle_t game, float x, float y)
{
    const app_game_layout_t *l = &game->layout;
    app_game_state_t *st = &game->state;
    const pad_stick_config_t config = {l->stick_home.radius, l->dead_zone};
    const float dx = x - st->origin_x, dy = y - st->origin_y;
    const pad_stick_output_t out = pad_stick_resolve(&config, dx, dy);
    st->knob_x = st->origin_x + out.knob_dx;
    st->knob_y = st->origin_y + out.knob_dy;
    st->hat = pad_hat_from_offset(dx, dy, l->dead_zone * l->stick_home.radius);
    if (st->mode == APP_GAME_MODE_DPAD) {
        pad_hat_axes(st->hat, &st->axis_x, &st->axis_y);
        st->magnitude = st->hat == PAD_HAT_CENTER ? 0.0f : 1.0f;
    } else {
        st->axis_x = out.x;
        st->axis_y = out.y;
        st->magnitude = out.magnitude;
    }
}

static void grab_stick(app_game_handle_t game, float x, float y)
{
    const app_game_layout_t *l = &game->layout;
    app_game_state_t *st = &game->state;
    st->stick_active = true;
    if (st->mode == APP_GAME_MODE_STICK) {
        /* Floating origin: the stick appears under the thumb. */
        const float m = l->stick_home.radius * ORIGIN_MARGIN;
        const app_game_rect_t *z = &l->stick_zone;
        st->origin_x = clampf(x, z->x + m, z->x + z->w - m);
        st->origin_y = clampf(y, z->y + m, z->y + z->h - m);
    } else {
        st->origin_x = l->stick_home.x;
        st->origin_y = l->stick_home.y;
    }
    move_stick(game, x, y);
}

static void refresh_buttons(app_game_handle_t game)
{
    uint16_t held = 0;
    uint8_t count = 0;
    for (int i = 0; i < APP_GAME_MAX_TRACKS; ++i) {
        const track_t *t = &game->tracks[i];
        count += t->active ? 1U : 0U;
        if (t->active && t->owner == OWNER_BUTTON && t->inside) {
            held |= (uint16_t)(1U << t->button);
        }
    }
    app_game_state_t *st = &game->state;
    const uint16_t pressed = (uint16_t)(held & ~st->buttons);
    for (int b = 0; b < APP_GAME_BUTTON_COUNT; ++b) {
        if (pressed & (1U << b)) {
            st->press_tick[b] = st->tick;
            if (game->latch[b].queued < APP_GAME_PRESS_QUEUE) {
                ++game->latch[b].queued;
            }
        }
    }
    st->buttons = held;
    st->tracks = count;
}

static bool button_hit(const app_game_layout_t *l, int button, float x, float y, float slack)
{
    if (button < 4) {
        return in_circle(&l->face[button], x, y, slack);
    }
    const app_game_rect_t *r = &l->pill[button - 4];
    const float pad = (slack - 1.0f) * r->h;
    const app_game_rect_t grown = {r->x - pad, r->y - pad, r->w + 2.0f * pad, r->h + 2.0f * pad};
    return in_rect(&grown, x, y);
}

static void touch_down(app_game_handle_t game, track_t *t, float x, float y)
{
    const app_game_layout_t *l = &game->layout;
    t->owner = OWNER_NONE;
    if (in_rect(&l->channel_button, x, y)) {
        t->owner = OWNER_CHANNEL;
        app_game_cycle_channel(game);
        return;
    }
    if (in_rect(&l->mode_button, x, y)) {
        t->owner = OWNER_MODE;
        app_game_toggle_mode(game);
        return;
    }
    for (int b = 0; b < APP_GAME_BUTTON_COUNT; ++b) {
        if (button_hit(l, b, x, y, 1.0f)) {
            t->owner = OWNER_BUTTON;
            t->button = (uint8_t)b;
            t->inside = true;
            return;
        }
    }
    if (!game->state.stick_active && in_rect(&l->stick_zone, x, y)) {
        t->owner = OWNER_STICK;
        grab_stick(game, x, y);
    }
}

/* Resolve the buttons sent this tick. A press goes out for at least
 * APP_GAME_PRESS_MIN_TICKS packets, then stays while the finger holds it. A
 * queued press waits for one released packet, so two taps stay two presses. */
static void latch_buttons(app_game_handle_t game)
{
    app_game_state_t *st = &game->state;
    uint16_t out = 0;
    for (int b = 0; b < APP_GAME_BUTTON_COUNT; ++b) {
        press_latch_t *latch = &game->latch[b];
        const uint16_t bit = (uint16_t)(1U << b);
        bool down;
        if (st->packet_buttons & bit) {
            down = latch->hold > 0 || ((st->buttons & bit) && latch->queued == 0);
            latch->hold = latch->hold > 0 ? (uint8_t)(latch->hold - 1U) : 0U;
        } else {
            down = latch->queued > 0;
            if (down) {
                --latch->queued;
                latch->hold = APP_GAME_PRESS_MIN_TICKS - 1;
            }
        }
        out |= down ? bit : 0U;
    }
    st->packet_buttons = out;
}

static void release_all(app_game_handle_t game)
{
    for (int i = 0; i < APP_GAME_MAX_TRACKS; ++i) {
        game->tracks[i].active = false;
    }
    center_stick(game);
    refresh_buttons(game);
    /* Pause and reset send a neutral packet: drop presses not sent yet. */
    for (int b = 0; b < APP_GAME_BUTTON_COUNT; ++b) {
        game->latch[b] = (press_latch_t) {
            0
        };
    }
    game->state.packet_buttons = 0;
}

app_game_err_t app_game_create(const app_game_config_t *config, app_game_handle_t *ret_handle)
{
    if (!ret_handle) {
        return APP_GAME_INVALID_ARGUMENT;
    }
    *ret_handle = NULL;
    if (!config || !config->width || !config->height) {
        return APP_GAME_INVALID_ARGUMENT;
    }
    app_game_handle_t game = calloc(1, sizeof(*game));
    if (!game) {
        return APP_GAME_NO_MEMORY;
    }
    game->config = *config;
    game->state.channel = APP_GAME_DEFAULT_CHANNEL;
    build_layout(&game->layout, config->width, config->height);
    center_stick(game);
    *ret_handle = game;
    return APP_GAME_OK;
}

void app_game_destroy(app_game_handle_t *handle)
{
    if (handle) {
        free(*handle);
        *handle = NULL;
    }
}

void app_game_reset(app_game_handle_t game)
{
    if (game) {
        const uint8_t channel = game->state.channel;   /* Kept until the board restarts. */
        game->state = (app_game_state_t) {
            .channel = channel
        };
        release_all(game);
    }
}

void app_game_set_paused(app_game_handle_t game, bool paused)
{
    if (game) {
        game->state.paused = paused;
        release_all(game);
    }
}

void app_game_toggle_mode(app_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_game_state_t *st = &game->state;
    st->mode = st->mode == APP_GAME_MODE_STICK ? APP_GAME_MODE_DPAD : APP_GAME_MODE_STICK;
    st->mode_tick = st->tick;
    for (int i = 0; i < APP_GAME_MAX_TRACKS; ++i) {
        if (game->tracks[i].owner == OWNER_STICK) {
            game->tracks[i].owner = OWNER_NONE;
        }
    }
    center_stick(game);
}

void app_game_cycle_channel(app_game_handle_t game)
{
    if (!game) {
        return;
    }
    app_game_state_t *st = &game->state;
    st->channel = st->channel == 1 ? 6 : (st->channel == 6 ? 11 : 1);
    st->channel_tick = st->tick;
}

void app_game_set_pointer(app_game_handle_t game, int32_t track_id, int32_t x, int32_t y, bool pressed)
{
    if (!game || game->state.paused) {
        return;
    }
    const float fx = (float)(x < 0 ? 0 : (x >= game->config.width ? game->config.width - 1 : x));
    const float fy = (float)(y < 0 ? 0 : (y >= game->config.height ? game->config.height - 1 : y));
    track_t *t = NULL, *free_slot = NULL;
    for (int i = 0; i < APP_GAME_MAX_TRACKS; ++i) {
        track_t *candidate = &game->tracks[i];
        if (candidate->active && candidate->track_id == track_id) {
            t = candidate;
        } else if (!candidate->active && !free_slot) {
            free_slot = candidate;
        }
    }
    if (!pressed) {
        if (t) {
            if (t->owner == OWNER_STICK) {
                center_stick(game);
            }
            t->active = false;
        }
    } else if (t) {
        if (t->owner == OWNER_STICK) {
            move_stick(game, fx, fy);
        } else if (t->owner == OWNER_BUTTON) {
            t->inside = button_hit(&game->layout, t->button, fx, fy, BUTTON_HOLD_SLACK);
        }
    } else if (free_slot) {
        *free_slot = (track_t) {
            .active = true, .track_id = track_id
        };
        touch_down(game, free_slot, fx, fy);
    }
    refresh_buttons(game);
}

void app_game_update(app_game_handle_t game)
{
    if (game && !game->state.paused) {
        ++game->state.tick;
        latch_buttons(game);
    }
}

const app_game_state_t *app_game_state(app_game_handle_t game)
{
    return game ? &game->state : NULL;
}

const app_game_layout_t *app_game_layout(app_game_handle_t game)
{
    return game ? &game->layout : NULL;
}
