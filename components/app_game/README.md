# app_game

The controller model: control layout, touch track ownership, stick/d-pad state,
buttons, mode, pause/reset and the fixed tick. It is pure C with no Engine, RTOS,
display or radio dependency. Its only dependency is the stateless math in
`app_pad`. The private instance is defined only in `app_game.c`;
`include/app_game.h` exports an opaque handle, the layout and the state.

```c
app_game_handle_t pad = NULL;
const app_game_config_t config = {480, 480}; /* pixels */
if (app_game_create(&config, &pad) == APP_GAME_OK) {
    app_game_set_pointer(pad, 0, 120, 300, true);   /* track 0 grabs the stick */
    app_game_set_pointer(pad, 1, 356, 356, true);   /* track 1 holds A */
    app_game_update(pad);                           /* one fixed tick */
    const app_game_state_t *st = app_game_state(pad);
    (void)st->axis_x; (void)st->buttons;
    app_game_destroy(&pad);
}
```

## Touch ownership

Each touch track is assigned on touch-down to the first control it hits, in this
order: MODE, a button, the stick zone. It keeps that control until it is
released, so a stick finger that drifts over a button never presses it and a
second finger landing in the stick zone does not steal the stick. Up to
`APP_GAME_MAX_TRACKS` tracks are followed; extra tracks are ignored. The
ESP-Mosaico touch Board reports two contacts, which covers the stick plus one
button.

- Stick mode: the origin floats to the touch-down point, kept 1.2 times
  the travel radius inside the zone so the base ring stays on screen, and
  returns home on release.
- D-pad mode: the origin stays at the home position and the axes are digital.
  The hat is reported in both modes, so a receiver that only wants eight
  directions can read it from either.
- Buttons: a held button stays pressed while its finger is within 1.3 times its
  radius (or the matching margin around a pill) and releases when the finger
  slides further away or lifts. `press_tick` records the tick of each press for
  visual feedback.
- MODE toggles on touch-down and recenters the stick.

## Contracts

The creator owns the handle and serializes every call on one loop. Config is
copied; `app_game_state()` and `app_game_layout()` borrow memory owned by the
model until destroy. Calls are synchronous with no locks, waits or deadlines;
only create/destroy use the allocator. Creation reports invalid arguments or
allocation failure; other operations treat a NULL handle as a no-op. Pausing
releases every touch and ignores pointer input until resumed. Reset releases
every touch and returns to stick mode with the tick at zero. Ticks wrap modulo
2^32. Coordinates are viewport pixels and are clamped; the layout scales with
`min(width, height) / 480`.

Rendering and transports read the state and layout and never reach into the
private struct. Behavior is covered by the Host replays in `tests/replays/`.
