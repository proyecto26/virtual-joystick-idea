// SPDX-License-Identifier: MIT
/* Native unit tests for the pure controller logic. Build and run through
 * tests/run_tests.py; no Engine, firmware or graphics dependency. */
#include <stdio.h>
#include <stdlib.h>
#include "../components/app_pad/include/pad_stick.h"

static int s_failures;

#define CHECK(cond) do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++s_failures; \
        } \
    } while (0)

static const pad_stick_config_t STICK = {.travel_px = 100.0f, .dead_zone = 0.1f};

static void test_stick_dead_zone(void)
{
    pad_stick_output_t out = pad_stick_resolve(&STICK, 6.0f, -6.0f);
    CHECK(out.x == 0 && out.y == 0);
    CHECK(out.magnitude == 0.0f);
    /* The knob still follows the finger inside the dead zone. */
    CHECK(out.knob_dx == 6.0f && out.knob_dy == -6.0f);

    /* Just past the edge the output starts near zero, without a jump. */
    out = pad_stick_resolve(&STICK, 11.0f, 0.0f);
    CHECK(out.x > 0 && out.x < 600);
}

static void test_stick_directions(void)
{
    pad_stick_output_t out = pad_stick_resolve(&STICK, 100.0f, 0.0f);
    CHECK(out.x == PAD_AXIS_MAX && out.y == 0);
    out = pad_stick_resolve(&STICK, 0.0f, -100.0f);
    CHECK(out.x == 0 && out.y == PAD_AXIS_MAX);   /* screen up is +y */
    out = pad_stick_resolve(&STICK, -55.0f, 0.0f);
    CHECK(out.x == -16384);                        /* (0.55 - 0.1) / 0.9 = 0.5 */
}

static void test_stick_clamp(void)
{
    pad_stick_output_t out = pad_stick_resolve(&STICK, 300.0f, 400.0f);
    CHECK(abs((int)out.knob_dx - 60) <= 1 && abs((int)out.knob_dy - 80) <= 1);
    CHECK(out.magnitude == 1.0f);
    CHECK(abs(out.x - 19660) <= 1 && abs(out.y + 26214) <= 1);
}

static void test_stick_invalid(void)
{
    const pad_stick_config_t zero = {.travel_px = 0.0f, .dead_zone = 0.1f};
    pad_stick_output_t out = pad_stick_resolve(&zero, 50.0f, 50.0f);
    CHECK(out.x == 0 && out.y == 0 && out.knob_dx == 0.0f);
    out = pad_stick_resolve(NULL, 50.0f, 50.0f);
    CHECK(out.x == 0 && out.y == 0);
    out = pad_stick_resolve(&STICK, 0.0f, 0.0f);
    CHECK(out.x == 0 && out.y == 0);
}

static void test_hat(void)
{
    CHECK(pad_hat_from_offset(3.0f, 3.0f, 10.0f) == PAD_HAT_CENTER);
    CHECK(pad_hat_from_offset(0.0f, -50.0f, 10.0f) == PAD_HAT_N);
    CHECK(pad_hat_from_offset(50.0f, -45.0f, 10.0f) == PAD_HAT_NE);
    CHECK(pad_hat_from_offset(50.0f, 15.0f, 10.0f) == PAD_HAT_E);
    CHECK(pad_hat_from_offset(40.0f, 40.0f, 10.0f) == PAD_HAT_SE);
    CHECK(pad_hat_from_offset(-10.0f, 60.0f, 10.0f) == PAD_HAT_S);
    CHECK(pad_hat_from_offset(-40.0f, 40.0f, 10.0f) == PAD_HAT_SW);
    CHECK(pad_hat_from_offset(-60.0f, 0.0f, 10.0f) == PAD_HAT_W);
    CHECK(pad_hat_from_offset(-40.0f, -40.0f, 10.0f) == PAD_HAT_NW);

    int16_t x = 1, y = 1;
    pad_hat_axes(PAD_HAT_CENTER, &x, &y);
    CHECK(x == 0 && y == 0);
    pad_hat_axes(PAD_HAT_SW, &x, &y);
    CHECK(x == -PAD_AXIS_MAX && y == -PAD_AXIS_MAX);
    pad_hat_axes(PAD_HAT_N, &x, &y);
    CHECK(x == 0 && y == PAD_AXIS_MAX);
    pad_hat_axes((pad_hat_t)42, &x, &y);
    CHECK(x == 0 && y == 0);
}

int main(void)
{
    test_stick_dead_zone();
    test_stick_directions();
    test_stick_clamp();
    test_stick_invalid();
    test_hat();
    if (s_failures) {
        fprintf(stderr, "%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("test_app_pad: all checks passed\n");
    return 0;
}
