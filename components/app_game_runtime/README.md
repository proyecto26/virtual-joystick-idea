# app_game_runtime

Composes `app_game` with the Engine's native/Host module ABI, input translation,
rendering and diagnostic JSON. The same implementation runs on both platforms.
It depends publicly on `examples_common` for the Engine ABI type, privately on
`app_game` and Raylib Lite. The model never depends back on this adapter.

```c
const raylib_lite_game_module_v1_t *module = app_game_runtime_module();
/* The Engine allocates module->state_size and drives the documented lifecycle. */
```

The getter returns an immutable borrowed descriptor without errors or timeouts.
The Engine allocates zeroed `state_size` bytes per instance and retains them through
shutdown. That storage holds one owned opaque model handle. Shutdown releases it,
including after partial initialization. Callbacks run serially on the owning
loop, never from an ISR or after shutdown. State/input remain valid for each call.

`initialize` borrows nullable `asset_root` for the call (this template has no assets),
returning 0 on success or -1 on model allocation/configuration failure. `render`
returns 0 on a submitted frame, -1 if unavailable. `state_json` borrows output;
capacity counts bytes including NUL, while its result excludes NUL. It returns -1
for NULL output, zero capacity or truncation. Other results follow Engine ABI v1.

Callbacks do not wait on worker tasks. Initialization and rendering use Engine
scheduling with no additional deadline. Its single drawing context permits one
active renderer; model instances remain isolated.

Project identity, viewport pixels and tick frequency (Hz) live in
`private/game_config.h`; this directory is never exported to another component.
After the first rendered frame, `render` asks `app_pad_link` to start the
radio in the background; nothing before the first frame waits on Wi-Fi. Each
`update` encodes the controller state (with `packet_buttons`, the stretched
presses) into the versioned packet from
`app_pad` (one per tick, so the stream doubles as a heartbeat). Pausing releases
every control, sends one neutral packet and stops the stream until resumed.
When the model's `channel` changes (the CH button), `update` hands it to
`app_pad_link_set_channel`, which retunes at once if the radio is up or keeps it
for the start; the status line then shows the link's label with the channel in
use. The state output reports both `channel` (the model) and `link_channel` (the
link).

Keep controller rules in `app_game`, platform translation here and drawing in
`game_view.c`. The view draws only with vector primitives and the Engine's
built-in text: no textures or font assets. It reads the model's state and layout
and never changes them; press, mode and channel feedback is derived from the tick of the
last change, so replays render deterministically.

The current Engine Host runner accepts source lists but cannot declare component
include directories. Source files therefore reference application **public**
headers by relative path, while firmware also declares explicit CMake dependencies.
No private headers cross component boundaries and no third-party runner is patched.
