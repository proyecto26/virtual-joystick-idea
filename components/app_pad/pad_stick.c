// SPDX-License-Identifier: MIT
/* Stick and d-pad math. Pure functions with no state, so the same results come
 * out on Host, firmware and in the unit tests. */
#include <math.h>
#include "include/pad_stick.h"

#define DEAD_ZONE_LIMIT 0.9f
/* tan(22.5 deg): splits each quadrant into a straight and a diagonal sector. */
#define SECTOR_SLOPE 0.41421356f

static int16_t to_axis(float unit)
{
    const float scaled = unit * (float)PAD_AXIS_MAX;
    if (scaled >= (float)PAD_AXIS_MAX) {
        return PAD_AXIS_MAX;
    }
    if (scaled <= -(float)PAD_AXIS_MAX) {
        return -PAD_AXIS_MAX;
    }
    return (int16_t)lroundf(scaled);
}

pad_stick_output_t pad_stick_resolve(const pad_stick_config_t *config, float dx, float dy)
{
    pad_stick_output_t out = {0};
    if (!config || !(config->travel_px > 0.0f)) {
        return out;
    }
    const float distance = sqrtf(dx * dx + dy * dy);
    if (!(distance > 0.0f)) {
        return out;
    }
    const float travel = config->travel_px;
    const float clamp = distance > travel ? travel / distance : 1.0f;
    out.knob_dx = dx * clamp;
    out.knob_dy = dy * clamp;

    float dead = config->dead_zone;
    dead = dead < 0.0f ? 0.0f : (dead > DEAD_ZONE_LIMIT ? DEAD_ZONE_LIMIT : dead);
    const float reach = distance > travel ? 1.0f : distance / travel;
    if (reach <= dead) {
        return out;
    }
    /* Rescale so output starts at zero on the dead zone edge, not with a jump. */
    out.magnitude = (reach - dead) / (1.0f - dead);
    out.x = to_axis(dx / distance * out.magnitude);
    out.y = to_axis(-dy / distance * out.magnitude);
    return out;
}

pad_hat_t pad_hat_from_offset(float dx, float dy, float dead_px)
{
    if (dx * dx + dy * dy <= dead_px * dead_px) {
        return PAD_HAT_CENTER;
    }
    const float ax = fabsf(dx), ay = fabsf(dy);
    if (ay <= ax * SECTOR_SLOPE) {
        return dx > 0.0f ? PAD_HAT_E : PAD_HAT_W;
    }
    if (ax <= ay * SECTOR_SLOPE) {
        return dy < 0.0f ? PAD_HAT_N : PAD_HAT_S;
    }
    if (dy < 0.0f) {
        return dx > 0.0f ? PAD_HAT_NE : PAD_HAT_NW;
    }
    return dx > 0.0f ? PAD_HAT_SE : PAD_HAT_SW;
}

void pad_hat_axes(pad_hat_t hat, int16_t *x, int16_t *y)
{
    /* Index by hat value: {x sign, y sign}, y up. */
    static const int8_t signs[][2] = {
        {0, 0}, {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1},
    };
    const unsigned index = (unsigned)hat < sizeof(signs) / sizeof(signs[0]) ? (unsigned)hat : 0U;
    if (x) {
        *x = (int16_t)(signs[index][0] * PAD_AXIS_MAX);
    }
    if (y) {
        *y = (int16_t)(signs[index][1] * PAD_AXIS_MAX);
    }
}
