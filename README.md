# virtual_joystick

A minimal Raylib Lite game: the first frame is an empty black canvas. No example
gameplay, atlas, sounds, asset generation pipeline or game resource partition is
included. The shared native launcher presents the RGB565 frame through the selected
ESP-Mosaico Board and supplies touch, Iris and first-frame health handling.

From the workspace root:

```sh
python mosaico.py game sim --project projects/virtual_joystick
python mosaico.py game sim --project projects/virtual_joystick --headless --frames 120
python mosaico.py game build --project projects/virtual_joystick
python mosaico.py iris system-update --project projects/virtual_joystick
```

Run `python mosaico.py recover` before first installation on a blank or unverified
device. New applications, changed layouts or external resources use
`iris system-update`. The immutable Vibe Mode partitions and OTA routing are
already configured; the engine starts Iris and accepts the image after its first
frame. USB High-Speed remains owned by Iris. Physical input/display behavior
still requires device validation after Host checks.

To add an Iris UART link, run from the generated project directory with ESP-IDF
activated:

```sh
idf.py -B build-uart -D SDKCONFIG_DEFAULTS=sdkconfig.uart.defaults build
```

For USB Serial/JTAG, replace `uart` with `usj` in the build directory and overlay
filename. The game CMake helper loads its base defaults before the selected
overlay. These optional overlays retain the default transports. UART uses the
UART0 console pins at 115200 baud. Separate build directories keep each generated
`sdkconfig` independent; changing defaults does not override an existing config.

## Transport

The firmware broadcasts one packet per update tick (30 Hz) over ESP-NOW on
Wi-Fi channel 1, unencrypted, to `FF:FF:FF:FF:FF:FF`. Any ESP32 with ESP-NOW on
the same channel can receive it; filter on the sender MAC address to follow a
single controller. Treat about 250 ms without a packet as a released controller.
The Host simulator replaces the radio with a counter. Details live in
`components/app_pad_link/README.md`.

## Packet protocol

The controller state travels in a 16-byte packet, version 1. Multi-byte fields
are little-endian. `components/app_pad/pad_packet.c` is the reference encoder
and decoder, and `tests/test_app_pad.c` checks it against the example below.

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| 0 | 2 | magic | `0x56 0x4A` (ASCII `VJ`) |
| 2 | 1 | version | `1` |
| 3 | 1 | flags | bit 0: d-pad mode (digital axes); bit 1: a finger is on the stick or d-pad; other bits 0 |
| 4 | 2 | sequence | `uint16`, +1 per packet, wraps |
| 6 | 2 | x | `int16`, -32767..32767, right positive |
| 8 | 2 | y | `int16`, -32767..32767, **up** positive |
| 10 | 2 | buttons | `uint16` bitmask: bit 0 A, 1 B, 2 X, 3 Y, 4 SELECT, 5 START |
| 12 | 1 | hat | 0 centered, 1..8 = N, NE, E, SE, S, SW, W, NW |
| 13 | 1 | reserved | 0 |
| 14 | 2 | crc | CRC-16/CCITT-FALSE of bytes 0..13 (poly `0x1021`, init `0xFFFF`, no reflection, no final XOR) |

Example: stick active, sequence `0x0102`, x = +0.5, y = full down, A and START
held, hat E:

```
56 4A 01 02 02 01 00 40 01 80 21 00 03 00 53 AC
```

A receiver drops packets with a wrong magic, version or CRC, or with a hat
above 8 or an axis of -32768. A future layout change bumps the version byte, so
a version 1 receiver rejects it instead of misreading it. The stick axes are 0
inside the dead zone and rescaled outside it; in d-pad mode they are -32767, 0
or 32767. The hat is filled in both modes.

- `components/app_game`: pure C state and gameplay rules, no graphics dependency.
- `components/app_game_runtime`: Engine input/lifecycle adapter, rendering and JSON.
- `components/app_pad`: pure C stick/d-pad math and the packet encoder/decoder.
- `components/app_pad_link`: ESP-NOW broadcast on firmware, a counting stand-in on Host.
- `components/app_game_runtime/private/game_config.h`: identity, pixel dimensions
  and tick frequency; never included by another component.
- `main/game_entry.c`: selects the adapter for the unchanged Engine module ABI.
- `game.sim.json`: explicit list of the same sources used by the Host module.

Dependencies flow `main -> app_game_runtime -> app_game`, with the Engine as a
platform dependency of the runtime. The model never depends on its caller or on
rendering. Public headers live under each component's `include/`; internal state
and configuration stay private. Component READMEs document contracts and usage.

Keep new application components cohesive and prefixed `app_`; keep dependencies
acyclic and entry points limited to composition/startup. Exchange handles and
value snapshots, never extern business globals or private structures. Keep public
API comments within three lines; put detailed contracts in the component README
and document units/ranges beside fields. Add an
abstraction only when a concrete independent responsibility requires it.
Third-party code retains upstream names. Pins and workspace overrides live in
`main/idf_component.yml` and the root CMake configuration. Apply local patches in
a dedicated dependency checkout selected by `override_path`; never edit
`managed_components/` in place. The prefix hook checks naming;
code review and behavior tests establish architectural and API correctness.

Git, editor and hook entry files stay at the root; format rules, project policy
and hook setup instructions live in `tools/quality/`.

Host state exposes `phase`, `tick`, `mode`, `stick_active`, `axis_x`, `axis_y`,
`hat`, `buttons`, `tracks`, the stick origin/knob positions, the last encoded
`packet` (hex) with its `sequence` and the `packets` count, and `state_hash` for
automation. Every touch track is forwarded to the controller model, which
assigns it to a control. Run `python3 tests/run_tests.py` from this directory
for the native unit tests and the replay checks in `tests/replays/`.

Host needs a C compiler and Pillow, and uses the same C renderer as firmware.
Firmware needs the pinned workspace ESP-IDF and initialized BSP and utils.
The CLI downloads the pinned Engine tools and Registry runtime on demand, and
prepares missing Board Manager code before compiling; no manual `idf.py bmgr`
step is needed. Existing product Board configurations are checked and preserved.
Before using any other Raylib API, check the engine's supported public headers.
