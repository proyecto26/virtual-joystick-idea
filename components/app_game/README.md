# app_game

The controller model: control layout, touch track ownership, stick/d-pad state,
buttons, mode, channel, pause/reset and the fixed tick. It is pure C with no Engine, RTOS,
display or radio dependency. Its only dependency is the stateless math in
`app_pad`. The private instance is defined only in `app_game.c`;
`include/app_game.h` exports an opaque handle, the layout and the state.

```c
app_game_handle_t pad = NULL;
const app_game_config_t config = {480, 480}; /* pixels */
if (app_game_create(&config, &pad) == APP_GAME_OK) {
    app_game_set_pointer(pad, 0, 120, 300, true);   /* track 0 grabs the stick */
    app_game_set_pointer(pad, 1, 356, 304, true);   /* track 1 holds A */
    app_game_update(pad);                           /* one fixed tick */
    const app_game_state_t *st = app_game_state(pad);
    (void)st->axis_x; (void)st->buttons;
    app_game_destroy(&pad);
}
```

## Touch ownership

Each touch track is assigned on touch-down to the first control it hits, in this
order: CH, MODE, a button, the stick zone. It keeps that control until it is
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
- CH cycles `channel` 1 -> 6 -> 11 -> 1 on touch-down and records
  `channel_tick` for feedback. It keeps every other touch, so a stick held
  with one finger stays held while another taps CH. The model only stores the
  choice; the runtime hands it to the radio link.

## Tap stretching

`buttons` is what the fingers hold right now, for the view. `packet_buttons` is
what the packet of the current tick carries, resolved by `app_game_update()`:

- A press is counted when the touch changes, not when the tick samples the
  state, so a tap that starts and ends between two ticks is still sent.
- Each press stays in `packet_buttons` for at least `APP_GAME_PRESS_MIN_TICKS`
  (2) packets, about 66 ms at 30 Hz, so one lost packet can't hide it. A longer
  hold stays down while the finger does and releases on the first tick after it
  lifts, with no added delay.
- A second press of the same button while the first is still being sent waits
  for one released packet, so two quick taps arrive as two presses. Up to
  `APP_GAME_PRESS_QUEUE` presses per button are remembered between ticks.
- Pausing and reset drop presses that were not sent, so the packet sent on
  pause stays neutral.

## Contracts

The creator owns the handle and serializes every call on one loop. Config is
copied; `app_game_state()` and `app_game_layout()` borrow memory owned by the
model until destroy. Calls are synchronous with no locks, waits or deadlines;
only create/destroy use the allocator. Creation reports invalid arguments or
allocation failure; other operations treat a NULL handle as a no-op. Pausing
releases every touch and ignores pointer input until resumed. Reset releases
every touch and returns to stick mode with the tick at zero; it keeps the
channel, which lasts until the board restarts (it is not stored). Ticks wrap modulo
2^32. Coordinates are viewport pixels and are clamped; the layout scales with
`min(width, height) / 480`.

Rendering and transports read the state and layout and never reach into the
private struct. Behavior is covered by `tests/test_app_game.c` and the Host replays in
`tests/replays/`.
