// SPDX-License-Identifier: MIT
/* Controller drawing with vector primitives only: no textures or fonts beyond
 * the Engine's built-in text. Reads the model state; never changes it. */
#include <stdio.h>
#include "private/game_view.h"
#include "raylib_lite_raylib.h"

#define FLASH_TICKS 6     /* Press/mode/channel feedback length at the 30 Hz tick. */

static const Color BG_TOP      = {14, 18, 34, 255};
static const Color BG_BOTTOM   = {24, 30, 54, 255};
static const Color BAR         = {9, 12, 24, 255};
static const Color LINE        = {58, 68, 104, 255};
static const Color BASE        = {32, 40, 70, 255};
static const Color BASE_RIM    = {92, 106, 160, 255};
static const Color KNOB        = {196, 206, 236, 255};
static const Color ACCENT      = {64, 224, 208, 255};
static const Color TEXT        = {236, 240, 255, 255};
static const Color TEXT_DIM    = {136, 146, 186, 255};
static const Color SHADOW      = {0, 0, 0, 110};
static const Color LINK_OK     = {80, 230, 120, 255};
static const Color LINK_DOWN   = {236, 84, 84, 255};

/* A, B, X, Y face colors. */
static const Color FACE[4] = {
    {72, 200, 110, 255}, {236, 84, 84, 255}, {72, 150, 240, 255}, {244, 196, 60, 255},
};
static const char *const FACE_LABEL[4] = {"A", "B", "X", "Y"};
static const char *const PILL_LABEL[2] = {"SELECT", "START"};
static const char *const HAT_LABEL[9] = {"--", "N", "NE", "E", "SE", "S", "SW", "W", "NW"};

static Vector2 v2(float x, float y)
{
    const Vector2 v = {x, y};
    return v;
}

static bool held(const app_game_state_t *st, int button)
{
    return (st->buttons >> button) & 1U;
}

static bool flashing(uint32_t now, uint32_t since)
{
    return since != 0 && now - since < FLASH_TICKS;
}

static void ring(float x, float y, float radius, float thickness, Color color)
{
    for (float r = radius - thickness; r < radius; r += 1.0f) {
        DrawCircleLines((int)x, (int)y, r, color);
    }
}

static void text_centered(const char *text, float cx, float cy, int size, Color color)
{
    DrawText(text, (int)(cx - (float)MeasureText(text, size) * 0.5f), (int)(cy - (float)size * 0.5f), size, color);
}

/* A rounded top bar button that lights up for a moment after it changes. */
static void draw_bar_button(const app_game_rect_t *b, const char *label, bool flash, float s)
{
    const Rectangle rect = {b->x, b->y, b->w, b->h};
    DrawRectangleRounded(rect, 0.5f, 8, flash ? ACCENT : BASE);
    DrawRectangleRoundedLines(rect, 0.5f, 8, BASE_RIM);
    text_centered(label, b->x + b->w * 0.5f, b->y + b->h * 0.5f, (int)(16.0f * s), flash ? BAR : TEXT);
}

static void draw_top_bar(const app_game_state_t *st, const app_game_layout_t *l, const game_view_link_t *link,
                         int width)
{
    const float s = l->scale;
    DrawRectangle(0, 0, width, (int)l->top_bar, BAR);
    DrawRectangle(0, (int)l->top_bar - 2, width, 2, LINE);
    DrawText("VIRTUAL JOYSTICK", (int)(32.0f * s), (int)(12.0f * s), (int)(18.0f * s), TEXT);
    /* The dot pulses only with packets the radio confirmed as sent; it turns red
     * when the radio is down or every recent send failed. */
    const bool healthy = link->ready && !link->degraded;
    const float pulse = healthy ? 0.45f + 0.55f * (float)(link->sent % 16U) / 15.0f : 1.0f;
    DrawCircleV(v2(38.0f * s, 43.0f * s), 5.0f * s, Fade(healthy ? LINK_OK : LINK_DOWN, pulse));
    DrawText(link->degraded ? "ESP-NOW TX FAILING" : link->label, (int)(50.0f * s), (int)(37.0f * s),
             (int)(12.0f * s), healthy ? TEXT_DIM : LINK_DOWN);

    char channel[16];
    snprintf(channel, sizeof(channel), "CH %u", (unsigned)st->channel);
    draw_bar_button(&l->channel_button, channel, flashing(st->tick, st->channel_tick), s);
    draw_bar_button(&l->mode_button, st->mode == APP_GAME_MODE_DPAD ? "D-PAD" : "STICK",
                    flashing(st->tick, st->mode_tick), s);
}

static void draw_stick(const app_game_state_t *st, const app_game_layout_t *l)
{
    const float travel = l->stick_home.radius, knob = l->knob_radius;
    if (st->stick_active) {
        /* Ghost of the resting position while the origin floats elsewhere. */
        ring(l->stick_home.x, l->stick_home.y, travel * 0.5f, 1.0f, LINE);
    }
    DrawCircleV(v2(st->origin_x, st->origin_y), travel + knob * 0.35f, BASE);
    ring(st->origin_x, st->origin_y, travel + knob * 0.35f, 3.0f, st->stick_active ? ACCENT : BASE_RIM);
    ring(st->origin_x, st->origin_y, travel * l->dead_zone + 1.0f, 1.0f, LINE);
    if (st->stick_active) {
        DrawLineEx(v2(st->origin_x, st->origin_y), v2(st->knob_x, st->knob_y),
                   6.0f * l->scale, Fade(ACCENT, 0.35f + 0.65f * st->magnitude));
    }
    const Vector2 center = {st->knob_x, st->knob_y};
    DrawCircleV(v2(center.x + 3.0f, center.y + 5.0f), knob, SHADOW);
    DrawCircleV(center, knob, st->stick_active ? ColorTint(KNOB, ACCENT) : KNOB);
    DrawCircleV(v2(center.x - knob * 0.25f, center.y - knob * 0.3f), knob * 0.45f, Fade(WHITE, 0.35f));
    ring(center.x, center.y, knob, 2.0f, BASE_RIM);
}

/* Is the arm pointing at compass index arm (0 N, 1 E, 2 S, 3 W) lit by the hat? */
static bool arm_lit(pad_hat_t hat, int arm)
{
    if (hat == PAD_HAT_CENTER) {
        return false;
    }
    const int straight = arm * 2 + 1;   /* N=1, E=3, S=5, W=7 */
    const int h = (int)hat;
    return h == straight || h == straight + 1 || h == (straight == 1 ? 8 : straight - 1);
}

static void draw_dpad(const app_game_state_t *st, const app_game_layout_t *l)
{
    const float cx = l->stick_home.x, cy = l->stick_home.y;
    const float arm = l->stick_home.radius + l->knob_radius * 0.4f, half = 30.0f * l->scale;
    DrawCircleV(v2(cx, cy), arm + 10.0f * l->scale, Fade(BASE, 0.6f));
    /* Arms: N, E, S, W as rectangles from the center outwards. */
    const Rectangle arms[4] = {
        {cx - half, cy - arm, half * 2.0f, arm}, {cx, cy - half, arm, half * 2.0f},
        {cx - half, cy, half * 2.0f, arm}, {cx - arm, cy - half, arm, half * 2.0f},
    };
    for (int i = 0; i < 4; ++i) {
        DrawRectangleRounded(arms[i], 0.3f, 6, arm_lit(st->hat, i) ? ACCENT : BASE_RIM);
    }
    DrawCircleV(v2(cx, cy), half * 0.8f, st->stick_active ? KNOB : BASE);
    /* Direction arrows at the arm tips. */
    const float tip = arm - 10.0f * l->scale, w = 12.0f * l->scale, d = 14.0f * l->scale;
    DrawTriangle(v2(cx, cy - tip), v2(cx - w, cy - tip + d), v2(cx + w, cy - tip + d), BAR);
    DrawTriangle(v2(cx + tip, cy), v2(cx + tip - d, cy - w), v2(cx + tip - d, cy + w), BAR);
    DrawTriangle(v2(cx, cy + tip), v2(cx + w, cy + tip - d), v2(cx - w, cy + tip - d), BAR);
    DrawTriangle(v2(cx - tip, cy), v2(cx - tip + d, cy + w), v2(cx - tip + d, cy - w), BAR);
}

static void draw_buttons(const app_game_state_t *st, const app_game_layout_t *l)
{
    const float s = l->scale;
    for (int b = 0; b < 4; ++b) {
        const app_game_circle_t *c = &l->face[b];
        const bool down = held(st, b);
        const float r = down ? c->radius * 0.92f : c->radius;
        if (flashing(st->tick, st->press_tick[b]) && down) {
            ring(c->x, c->y, c->radius + 10.0f * s, 4.0f, Fade(FACE[b], 0.6f));
        }
        if (!down) {
            DrawCircleV(v2(c->x + 2.0f, c->y + 4.0f), r, SHADOW);
        }
        DrawCircleV(v2(c->x, c->y), r, down ? FACE[b] : BASE);
        ring(c->x, c->y, r, 3.0f, FACE[b]);
        text_centered(FACE_LABEL[b], c->x, c->y, (int)(24.0f * s), down ? BAR : FACE[b]);
    }
    for (int p = 0; p < 2; ++p) {
        const app_game_rect_t *r = &l->pill[p];
        const bool down = held(st, APP_GAME_BUTTON_SELECT + p);
        const Rectangle rect = {r->x, r->y, r->w, r->h};
        DrawRectangleRounded(rect, 1.0f, 8, down ? TEXT : BASE);
        DrawRectangleRoundedLines(rect, 1.0f, 8, BASE_RIM);
        text_centered(PILL_LABEL[p], r->x + r->w * 0.5f, r->y + r->h * 0.5f, (int)(12.0f * s), down ? BAR : TEXT_DIM);
    }
}

static void draw_readout(const app_game_state_t *st, const app_game_layout_t *l, int width)
{
    const float s = l->scale;
    char text[40];
    snprintf(text, sizeof(text), "X %+.2f  Y %+.2f", (double)st->axis_x / PAD_AXIS_MAX,
             (double)st->axis_y / PAD_AXIS_MAX);
    DrawText(text, (int)(28.0f * s), (int)(440.0f * s), (int)(14.0f * s), TEXT_DIM);
    snprintf(text, sizeof(text), "HAT %s", HAT_LABEL[(unsigned)st->hat < 9U ? st->hat : 0]);
    DrawText(text, width - (int)(28.0f * s) - MeasureText(text, (int)(14.0f * s)), (int)(440.0f * s),
             (int)(14.0f * s), TEXT_DIM);
}

void game_view_draw(const app_game_state_t *st, const app_game_layout_t *l, const game_view_link_t *link,
                    int width, int height)
{
    if (!st || !l || !link) {
        return;
    }
    DrawRectangleGradientV(0, 0, width, height, BG_TOP, BG_BOTTOM);
    const app_game_rect_t *zone = &l->stick_zone;
    DrawLineEx(v2(zone->x + zone->w, zone->y + 24.0f * l->scale),
               v2(zone->x + zone->w, zone->y + zone->h - 24.0f * l->scale), 1.0f, LINE);
    if (st->mode == APP_GAME_MODE_DPAD) {
        draw_dpad(st, l);
    } else {
        draw_stick(st, l);
    }
    draw_buttons(st, l);
    draw_readout(st, l, width);
    draw_top_bar(st, l, link, width);
    if (st->paused) {
        DrawRectangle(0, 0, width, height, Fade(BAR, 0.7f));
        text_centered("PAUSED", (float)width * 0.5f, (float)height * 0.5f, (int)(36.0f * l->scale), TEXT);
    }
}
