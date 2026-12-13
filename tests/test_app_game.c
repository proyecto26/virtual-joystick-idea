// SPDX-License-Identifier: MIT
/* Native unit tests for the controller model's tap stretching (what each
 * packet carries when presses are shorter than a tick) and the CH button. Build and run through
 * tests/run_tests.py; no Engine, firmware or graphics dependency. */
#include <stdio.h>
#include "../components/app_game/include/app_game.h"

static int s_failures;

#define CHECK(cond) do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++s_failures; \
        } \
    } while (0)

#define A_BIT (1U << APP_GAME_BUTTON_A)
#define B_BIT (1U << APP_GAME_BUTTON_B)

/* Center of a face button in the 480x480 layout. */
static void touch(app_game_handle_t pad, int32_t track, app_game_button_t button, bool pressed)
{
    const app_game_circle_t *face = &app_game_layout(pad)->face[button];
    app_game_set_pointer(pad, track, (int32_t)face->x, (int32_t)face->y, pressed);
}

/* One tick; returns the buttons the packet of that tick carries. */
static uint16_t tick(app_game_handle_t pad)
{
    app_game_update(pad);
    return app_game_state(pad)->packet_buttons;
}

static app_game_handle_t make_pad(void)
{
    app_game_handle_t pad = NULL;
    const app_game_config_t config = {480, 480};
    CHECK(app_game_create(&config, &pad) == APP_GAME_OK);
    return pad;
}

static void test_tap_between_two_ticks(void)
{
    app_game_handle_t pad = make_pad();
    CHECK(tick(pad) == 0);
    /* Down and up before the next tick: the held state never saw it. */
    touch(pad, 0, APP_GAME_BUTTON_A, true);
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    CHECK(app_game_state(pad)->buttons == 0);
    CHECK(tick(pad) == A_BIT);
    CHECK(tick(pad) == A_BIT);
    CHECK(tick(pad) == 0);
    CHECK(tick(pad) == 0);
    app_game_destroy(&pad);
}

static void test_tap_held_for_one_tick(void)
{
    app_game_handle_t pad = make_pad();
    touch(pad, 0, APP_GAME_BUTTON_A, true);
    CHECK(tick(pad) == A_BIT);
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    CHECK(tick(pad) == A_BIT);        /* Stretched to a second packet. */
    CHECK(tick(pad) == 0);
    app_game_destroy(&pad);
}

static void test_two_rapid_taps(void)
{
    app_game_handle_t pad = make_pad();
    /* Two complete taps between the same two ticks. */
    touch(pad, 0, APP_GAME_BUTTON_A, true);
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    touch(pad, 1, APP_GAME_BUTTON_A, true);
    touch(pad, 1, APP_GAME_BUTTON_A, false);
    const uint16_t expected[] = {A_BIT, A_BIT, 0, A_BIT, A_BIT, 0, 0};
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        CHECK(tick(pad) == expected[i]);
    }
    app_game_destroy(&pad);
}

static void test_second_tap_while_first_is_stretched(void)
{
    app_game_handle_t pad = make_pad();
    touch(pad, 0, APP_GAME_BUTTON_A, true);
    CHECK(tick(pad) == A_BIT);
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    touch(pad, 0, APP_GAME_BUTTON_A, true);   /* Second press, still held. */
    CHECK(tick(pad) == A_BIT);                 /* First press, second packet. */
    CHECK(tick(pad) == 0);                     /* The release between them. */
    CHECK(tick(pad) == A_BIT);
    CHECK(tick(pad) == A_BIT);
    CHECK(tick(pad) == A_BIT);                 /* Still held: no stretching needed. */
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    CHECK(tick(pad) == 0);
    app_game_destroy(&pad);
}

static void test_long_hold_releases_at_once(void)
{
    app_game_handle_t pad = make_pad();
    touch(pad, 0, APP_GAME_BUTTON_B, true);
    for (int i = 0; i < 5; ++i) {
        CHECK(tick(pad) == B_BIT);
    }
    touch(pad, 0, APP_GAME_BUTTON_B, false);
    CHECK(tick(pad) == 0);                     /* No added release latency. */
    app_game_destroy(&pad);
}

static void test_buttons_are_independent(void)
{
    app_game_handle_t pad = make_pad();
    touch(pad, 0, APP_GAME_BUTTON_A, true);
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    CHECK(tick(pad) == A_BIT);
    touch(pad, 1, APP_GAME_BUTTON_B, true);
    touch(pad, 1, APP_GAME_BUTTON_B, false);
    CHECK(tick(pad) == (A_BIT | B_BIT));
    CHECK(tick(pad) == B_BIT);
    CHECK(tick(pad) == 0);
    app_game_destroy(&pad);
}

static void test_pause_drops_unsent_presses(void)
{
    app_game_handle_t pad = make_pad();
    touch(pad, 0, APP_GAME_BUTTON_A, true);
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    app_game_set_paused(pad, true);
    CHECK(app_game_state(pad)->packet_buttons == 0);   /* The neutral packet. */
    app_game_set_paused(pad, false);
    CHECK(tick(pad) == 0);
    app_game_destroy(&pad);
}

static void test_queue_is_bounded(void)
{
    app_game_handle_t pad = make_pad();
    for (int i = 0; i < APP_GAME_PRESS_QUEUE + 2; ++i) {
        touch(pad, 0, APP_GAME_BUTTON_A, true);
        touch(pad, 0, APP_GAME_BUTTON_A, false);
    }
    int presses = 0;
    uint16_t previous = 0;
    for (int i = 0; i < 20; ++i) {
        const uint16_t now = tick(pad);
        presses += (now & A_BIT) && !(previous & A_BIT);
        previous = now;
    }
    CHECK(presses == APP_GAME_PRESS_QUEUE);
    app_game_destroy(&pad);
}

/* Center of the CH button. */
static void touch_channel(app_game_handle_t pad, int32_t track, bool pressed)
{
    const app_game_rect_t *ch = &app_game_layout(pad)->channel_button;
    app_game_set_pointer(pad, track, (int32_t)(ch->x + ch->w * 0.5f), (int32_t)(ch->y + ch->h * 0.5f), pressed);
}

static void test_channel_cycles(void)
{
    app_game_handle_t pad = make_pad();
    CHECK(app_game_state(pad)->channel == APP_GAME_DEFAULT_CHANNEL && APP_GAME_DEFAULT_CHANNEL == 1);
    const uint8_t expected[] = {6, 11, 1, 6};
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        tick(pad);
        touch_channel(pad, 0, true);
        touch_channel(pad, 0, false);
        CHECK(app_game_state(pad)->channel == expected[i]);
        CHECK(app_game_state(pad)->channel_tick == app_game_state(pad)->tick);
    }
    app_game_cycle_channel(pad);
    CHECK(app_game_state(pad)->channel == 11);
    app_game_reset(pad);                       /* Kept until the board restarts. */
    CHECK(app_game_state(pad)->channel == 11);
    app_game_cycle_channel(NULL);
    app_game_destroy(&pad);
}

static void test_channel_touch_ownership(void)
{
    app_game_handle_t pad = make_pad();
    const app_game_layout_t *l = app_game_layout(pad);
    /* A finger on CH that slides onto A and MODE presses neither. */
    touch_channel(pad, 0, true);
    CHECK(app_game_state(pad)->channel == 6);
    touch(pad, 0, APP_GAME_BUTTON_A, true);
    app_game_set_pointer(pad, 0, (int32_t)(l->mode_button.x + 4.0f), (int32_t)(l->mode_button.y + 4.0f), true);
    CHECK(app_game_state(pad)->buttons == 0 && app_game_state(pad)->mode == APP_GAME_MODE_STICK);
    CHECK(app_game_state(pad)->channel == 6);  /* Holding doesn't cycle again. */
    CHECK(tick(pad) == 0);
    touch(pad, 0, APP_GAME_BUTTON_A, false);
    /* A stick finger keeps the stick when a second finger taps CH, and a
     * button finger sliding onto CH doesn't change the channel. */
    app_game_set_pointer(pad, 1, 128, 240, true);
    CHECK(app_game_state(pad)->stick_active);
    touch_channel(pad, 2, true);
    touch_channel(pad, 2, false);
    CHECK(app_game_state(pad)->stick_active && app_game_state(pad)->channel == 11);
    touch(pad, 3, APP_GAME_BUTTON_B, true);
    touch_channel(pad, 3, true);
    CHECK(app_game_state(pad)->channel == 11);
    app_game_set_pointer(pad, 1, 128, 240, false);
    touch_channel(pad, 3, false);
    /* The stick finger sliding onto CH doesn't cycle it either. */
    app_game_set_pointer(pad, 1, 128, 240, true);
    touch_channel(pad, 1, true);
    CHECK(app_game_state(pad)->stick_active && app_game_state(pad)->channel == 11);
    app_game_destroy(&pad);
}

int main(void)
{
    test_tap_between_two_ticks();
    test_tap_held_for_one_tick();
    test_two_rapid_taps();
    test_second_tap_while_first_is_stretched();
    test_long_hold_releases_at_once();
    test_buttons_are_independent();
    test_pause_drops_unsent_presses();
    test_queue_is_bounded();
    test_channel_cycles();
    test_channel_touch_ownership();
    if (s_failures) {
        fprintf(stderr, "%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("test_app_game: all checks passed\n");
    return 0;
}
