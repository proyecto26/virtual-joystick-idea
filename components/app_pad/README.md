# app_pad

Pure C controller math shared by the firmware, the Host simulator and the unit
tests. It has no Engine, RTOS, display or other application dependency, and no
state: every function is a pure computation on its arguments.

- `pad_stick.h`: analog stick resolution with a radial dead zone, and the 8-way
  d-pad direction (hat) with its digital axes.

```c
const pad_stick_config_t stick = {.travel_px = 84.0f, .dead_zone = 0.12f};
pad_stick_output_t out = pad_stick_resolve(&stick, finger_x - origin_x, finger_y - origin_y);
/* out.x / out.y: -32767..32767, right and up positive. out.knob_dx/dy: where to draw the knob. */
pad_hat_t hat = pad_hat_from_offset(dx, dy, 20.0f);
```

Inputs are offsets in screen pixels from the stick origin, with y growing
downwards like the touch panel. Outputs use gamepad conventions instead: up is
positive. Inside the dead zone the axes are 0; outside it the magnitude is
rescaled so it grows from 0 at the dead zone edge to 1 at the travel radius,
which avoids a jump when the finger leaves the dead zone. Past the travel radius
the knob is clamped to the ring and the direction is kept.

The hat splits the circle into eight 45 degree sectors centered on the compass
directions. Diagonals report both axes at full scale, as a physical d-pad does.

All functions are reentrant and allocation-free. Invalid configuration (NULL or
non-positive travel) yields a centered output instead of an error. Tests live in
`tests/test_app_pad.c` and run with a native C compiler.
