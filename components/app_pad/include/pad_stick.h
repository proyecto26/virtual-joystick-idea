// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Full-scale axis value; axes span -PAD_AXIS_MAX..PAD_AXIS_MAX. */
#define PAD_AXIS_MAX 32767

typedef struct {
    float travel_px;   /**< Knob travel radius in pixels, > 0. */
    float dead_zone;   /**< Radial dead zone as a fraction of travel, 0..0.9. */
} pad_stick_config_t;

typedef struct {
    int16_t x;         /**< Right is positive, -PAD_AXIS_MAX..PAD_AXIS_MAX. */
    int16_t y;         /**< Up is positive, -PAD_AXIS_MAX..PAD_AXIS_MAX. */
    float knob_dx;     /**< Knob offset from the origin in screen pixels, clamped to travel. */
    float knob_dy;     /**< Screen pixels, down is positive. */
    float magnitude;   /**< Deflection after the dead zone, 0..1. */
} pad_stick_output_t;

/** 8-way direction, numbered clockwise from north; 0 means centered. */
typedef enum {
    PAD_HAT_CENTER = 0,
    PAD_HAT_N, PAD_HAT_NE, PAD_HAT_E, PAD_HAT_SE,
    PAD_HAT_S, PAD_HAT_SW, PAD_HAT_W, PAD_HAT_NW,
} pad_hat_t;

/** Resolve a finger offset (screen pixels, y down) into stick axes.
 * NULL config or non-positive travel returns a centered output. */
pad_stick_output_t pad_stick_resolve(const pad_stick_config_t *config, float dx, float dy);

/** Map a finger offset (screen pixels, y down) to an 8-way direction.
 * Offsets within dead_px of the origin return PAD_HAT_CENTER. */
pad_hat_t pad_hat_from_offset(float dx, float dy, float dead_px);

/** Full-scale digital axes for a direction (up positive); out-of-range is centered. */
void pad_hat_axes(pad_hat_t hat, int16_t *x, int16_t *y);

#ifdef __cplusplus
}
#endif
