# Virtual Joystick

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![ESP-Mosaico](https://img.shields.io/badge/ESP--Mosaico-Idea-e7352c)](https://github.com/esp-mosaico/esp-mosaico-vibe)
[![Raylib Lite](https://img.shields.io/badge/Raylib_Lite-0.1.1-blue)](https://github.com/espressif2022/raylib-lite-engine)
[![ESP-NOW](https://img.shields.io/badge/Transport-ESP--NOW-brightgreen)](#packet-protocol)

<p align="center">
  <img src="docs/demo.gif" width="360" alt="Virtual Joystick running in the Host simulator: the stick circles while A and B are pressed, then the d-pad points east while X is held">
</p>

**Turn an ESP-Mosaico into a game controller.** The 480x480 touch screen becomes an analog stick (or an 8-way d-pad) with A, B, X, Y, SELECT and START, and the board broadcasts its state over ESP-NOW 30 times a second in a small, versioned packet. Drive a game on a second ESP-Mosaico, steer an ESP32 robot, or bridge it to a computer.

---

## Games that support it

| Game | With the joystick |
| --- | --- |
| [Snowline](https://github.com/proyecto26/snowline-idea): downhill slalom with ramps, spins and avalanches | The stick steers, A starts a run, jumps and spins off ramps, START pauses |
| [Wake Rider](https://github.com/proyecto26/wake-rider-idea): boat towing a water skier through buoys, rocks and fins | The stick steers the boat, A starts a run or resumes, START pauses |

Run the game on one ESP-Mosaico and Virtual Joystick on another, then turn on
PAD on the game's title screen or in its pause menu. The game's HUD shows a
green dot while a joystick is connected. Both games keep working with touch and
tilt: a finger on the game board wins over the joystick, and the joystick wins
over tilt.

Two-player co-op with two joysticks and the [`pad_rx`](#receivers-in-games)
receiver is in review for both games:
[Snowline](https://github.com/proyecto26/snowline-idea/pull/26) (P1 steers,
P2 jumps and spins) and
[Wake Rider](https://github.com/proyecto26/wake-rider-idea/pull/19) (P1
drives the boat, P2 makes the skier hop).

---

## Quick Start

This project is an ESP-Mosaico Idea built inside an
[esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) workspace. Clone it to
`projects/virtual_joystick` and run everything from the workspace root, with the
workspace's pinned ESP-IDF activated for firmware builds:

```sh
git clone https://github.com/proyecto26/virtual-joystick-idea.git projects/virtual_joystick

# Browser simulator (touch with the mouse; two pointers work for stick + button)
python mosaico.py game sim --project projects/virtual_joystick

# Unit tests and Host replay checks
python projects/virtual_joystick/tests/run_tests.py

# Firmware: System Update bundle for ESP-Iris
python mosaico.py game build --project projects/virtual_joystick --target iris

# Install on an ESP-Mosaico in Vibe Mode
python mosaico.py iris system-update --project projects/virtual_joystick
```

Run `python mosaico.py recover` once before the first installation on a blank or
unverified board. High-Speed USB stays owned by ESP-Iris; the controller uses
only the radio.

To regenerate the animation above, run `python projects/virtual_joystick/tools/make_demo_gif.py`.

Before sharing a build that changes the radio or memory use, run the on-board
[hardware acceptance](docs/hardware-acceptance.md) gate; it also documents how to
get a board back if a build ever drops off USB.

---

## Controls

<p align="center">
  <img src="docs/screenshot.png" width="320" alt="Stick mode with the A button held">
</p>

| Control | Where | Behavior |
| --- | --- | --- |
| Analog stick | Left half | The base appears under your thumb and returns home on release. 12% radial dead zone, output rescaled from its edge to full deflection. |
| D-pad | Left half, after MODE | Fixed 8-way pad. Axes are -1, 0 or +1 and the hat reports the direction. |
| A, B, X, Y | Right half | Held while the finger stays on the button; slide away to release. |
| SELECT, START | Bottom center | Same as the face buttons. |
| CH | Top bar, left of MODE | Cycles the Wi-Fi channel 1, 6, 11, 1. The radio switches at once and the status line shows the new channel. Kept until the board restarts. |
| MODE | Top right | Switches between STICK and D-PAD and recenters the stick. |

Each finger keeps the control it touched first, so the stick thumb never presses
a button by sliding over it. The board tracks two touches: the stick plus one
button. The status line under the title shows `STARTING` while the radio comes
up in the background after the first frame, then `ESP-NOW CH 1` (or the channel
picked with CH) with a dot that pulses while packets go out, or `NO RADIO` if
Wi-Fi failed to start.

### Channels

A channel separates sessions, not players. Two games at two tables in the same
room put their joysticks and receivers on different channels (for example 1 and
6) so they don't hear each other. The players of one game share its channel and
get a slot each (P1, P2): a receiver listens on one channel at a time. Set the
same channel with CH on every joystick and in the game's controls settings.

---

## Packet protocol

The firmware broadcasts one packet per update tick (30 Hz) over ESP-NOW on
Wi-Fi channel 1 (or the one picked with CH), unencrypted, to `FF:FF:FF:FF:FF:FF`. Any ESP32 with ESP-NOW on
the same channel can receive it; filter on the sender MAC address to follow a
single controller. Treat about 250 ms without a packet as a released
controller. Pausing sends one neutral packet before the stream stops.

Broadcast has no retries, so every button press is held in the sent state for
at least 2 consecutive packets (about 66 ms), even a tap shorter than one tick.
Two quick taps arrive as two presses with a released packet between them. A
receiver that latches presses (bit went from 0 to 1) sees each tap once.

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

A receiver on another ESP32 can reuse the decoder from `components/app_pad`:

```c
#include "esp_now.h"
#include "pad_packet.h"

static void on_receive(const esp_now_recv_info_t *info, const uint8_t *data, int length)
{
    pad_packet_state_t pad;
    if (length > 0 && pad_packet_decode(data, (size_t)length, &pad) == PAD_PACKET_OK) {
        /* pad.x, pad.y: -32767..32767 (up is +y); pad.buttons; pad.hat */
    }
}
/* After Wi-Fi is started in STA mode on the joystick's channel (1 by default): esp_now_init(); esp_now_register_recv_cb(on_receive); */
```

A Bluetooth LE HID gamepad transport is planned in
[#2](https://github.com/proyecto26/virtual-joystick-idea/issues/2).

---

## Receivers in games

Games that follow one or two joysticks use the `pad_rx` component in
[`components/pad_rx/`](components/pad_rx/README.md) instead of writing their
own receiver. It decodes with the same `pad_packet.c` as the controller and
gives each joystick a player slot:

- Joining is open only when the game opens it (title screen, pause menu, game
  over card). During play, joysticks that don't hold a slot are ignored.
- A joystick joins with a fresh A press (seen with A released first). The join
  press is consumed, so it doesn't also start a run. The first one to join is
  P1, the second P2, and more are ignored.
- Input goes neutral after 250 ms of silence and the sequence resyncs after
  500 ms. A silent slot stays reserved for its joystick for 10 s, so a reboot
  gets the slot back; after that it is freed the next time joining is open.
- Holding SELECT for 1 s while joining is open leaves the slot. If P1 leaves
  and P2 stays, P2 becomes P1.
- Each slot reads as empty, connected or reserved, so games can show it.

- The game listens on one Wi-Fi channel, 1 by default. `pad_rx_set_channel()`
  switches it (1..13, other values are ignored) and `pad_rx_channel()` returns
  it for the game's status line. It lasts until reboot. Joysticks left on the
  old channel go silent and their slots follow the silence rules above.

```c
void pad_rx_set_enabled(bool enabled);
void pad_rx_set_join_open(bool open);
void pad_rx_set_channel(uint8_t channel);  /* match the joysticks' CH */
uint8_t pad_rx_channel(void);              /* PAD_RX_DEFAULT_CHANNEL (1) until set */
pad_rx_radio_t pad_rx_read_slots(pad_rx_slot_t out[PAD_RX_MAX_SLOTS]);  /* OFF, STARTING, WAITING, NO_RADIO */
```

In the Host simulator, `pad_rx_host.c` replays a packet script named by the
`PAD_RX_SCRIPT` environment variable (one packet per line: frame, MAC,
sequence, flags, x, y, buttons and an optional expected player), so replays can
drive joining and play. Games vendor the component at a release tag, copying
the files listed in `components/pad_rx/pad_rx.sha256` unchanged and checking
them with `shasum -a 256 -c components/pad_rx/pad_rx.sha256`. The
[component README](components/pad_rx/README.md) has the full rules, the API,
the script format and the vendoring steps.

---

## Project Structure

```
virtual_joystick/
├── main/
│   └── game_entry.c                 # Selects the runtime module for the Engine launcher
├── components/
│   ├── app_pad/                     # Pure C: stick/d-pad math, packet encode/decode + CRC
│   ├── app_game/                    # Controller model: layout, touch ownership, buttons, mode
│   ├── app_game_runtime/            # Engine adapter, per-tick packet, vector drawing (game_view.c)
│   ├── app_pad_link/                # ESP-NOW broadcast (firmware) / counting stand-in (Host)
│   └── pad_rx/                      # Multi-slot receiver that games vendor (not used by the controller)
├── tests/
│   ├── test_app_pad.c               # Native unit tests for the math and the packet
│   ├── test_app_game.c              # Native unit tests for tap stretching and the CH button
│   ├── test_pad_link_host.c         # Native checks for the link stand-in's channel setting
│   ├── test_pad_rx.c                # Native unit tests for the receiver slots
│   ├── test_pad_rx_host.c           # Runs the receiver's Host stand-in on a packet script
│   ├── pad_rx_scripts/              # Packet scripts for the stand-in
│   ├── replays/                     # Host replays with state checkpoints
│   └── run_tests.py                 # Builds the unit tests and runs every replay
├── tools/
│   ├── make_demo_gif.py             # Renders docs/demo.gif from the Host simulator
│   └── quality/                     # Formatter, lint and hook configuration
├── docs/                            # README media
├── game.sim.json                    # Sources compiled by the Host simulator
├── partitions.csv                   # Retained Vibe Mode layout (do not reshape)
├── LICENSE
└── README.md
```

Dependencies flow `main -> app_game_runtime -> app_game -> app_pad`, with
`app_pad_link` used only by the runtime. `pad_rx` depends only on `app_pad` and
nothing in the controller calls it. Each component README documents its
contracts. The Host simulator compiles `pad_link_host.c` in place of the ESP-NOW
link and reports `mode`, `channel`, `link_channel`, `axis_x`, `axis_y`, `hat`, `buttons`, `packet_buttons`,
`tracks`, the last `packet` and the `link_sent` count in its state output. On-device touch latency,
radio range and two-board play still need checking on hardware.

For an Iris UART link, build with
`idf.py -B build-uart -D SDKCONFIG_DEFAULTS=sdkconfig.uart.defaults build` from
the project directory (use `usj` for USB Serial/JTAG). Quality hooks are
described in `tools/quality/README.md`.

---

## 💜 Sponsors

This project is free and open source. Sponsors help keep it maintained and growing.

[**Become a Sponsor**](https://github.com/sponsors/proyecto26) | [Sponsorship Program](https://proyecto26.com/sponsors/)

## 🤝 Contribution

When contributing to this repository, please first discuss the change you wish to make via issue,
email, or any other method with the owners of this repository before making a change.

Contributions are what make the open-source community such an amazing place to learn, inspire, and create. Any contributions you make are **greatly appreciated** ❤️.

You can learn more about how you can contribute to this project in the [contribution guide](https://github.com/proyecto26/.github/blob/master/CONTRIBUTING.md).

## ⚖️ License

This repository is available under the [MIT License](./LICENSE).

Files that come from the ESP-Mosaico blank game template keep their
`SPDX-License-Identifier: Apache-2.0` header and stay under the Apache License 2.0
of that template. Files written for this project carry
`SPDX-License-Identifier: MIT`.

## Happy vibe coding 💯

Made with ❤️ by [Proyecto 26](https://proyecto26.com) - Changing the world with small contributions.

One hand can accomplish great things, but many can take you into space and beyond! 🌌

Together we do more, together we are more ❤️ <img width="150px" src="https://avatars0.githubusercontent.com/u/28855608?s=200&v=4" align="right">
