# pad_rx

Receives the Virtual Joystick packet (v1, ESP-NOW, Wi-Fi channel 1 unless the
game picks 6 or 11) on a game board and gives up to two controllers a player slot each (P1, P2). Games don't
copy the code into their own receiver: they vendor this component at a release
tag (see [Vendoring](#vendoring)).

```c
pad_rx_set_channel(6);                           /* the joysticks' CH; 1 if never set */
pad_rx_set_enabled(true);                        /* once, from the game loop */
pad_rx_set_join_open(phase != PHASE_PLAYING);    /* title, pause menu, game over */

pad_rx_slot_t pads[PAD_RX_MAX_SLOTS];            /* once per tick */
const pad_rx_radio_t radio = pad_rx_read_slots(pads);
if (pads[0].status == PAD_RX_SLOT_CONNECTED && (pads[0].pressed & PAD_RX_BUTTON_A)) {
    /* P1 pressed A */
}
```

## API

```c
#define PAD_RX_MAX_SLOTS 2
#define PAD_RX_DEFAULT_CHANNEL 1

typedef enum { PAD_RX_OFF, PAD_RX_STARTING, PAD_RX_WAITING, PAD_RX_NO_RADIO } pad_rx_radio_t;
typedef enum { PAD_RX_SLOT_EMPTY, PAD_RX_SLOT_CONNECTED, PAD_RX_SLOT_RESERVED } pad_rx_slot_status_t;

typedef struct {
    pad_rx_slot_status_t status;
    uint8_t player;      /* 1 for P1, 2 for P2, 0 when empty */
    int16_t x, y;        /* -32767..32767, right and up positive; 0 unless CONNECTED */
    uint16_t buttons;    /* held: bit 0 A, 1 B, 2 X, 3 Y, 4 SELECT, 5 START */
    uint16_t pressed;    /* went down since the previous read */
} pad_rx_slot_t;

void pad_rx_set_enabled(bool enabled);
void pad_rx_set_join_open(bool open);
void pad_rx_set_channel(uint8_t channel);
uint8_t pad_rx_channel(void);
pad_rx_radio_t pad_rx_read_slots(pad_rx_slot_t out[PAD_RX_MAX_SLOTS]);
```

- `pad_rx_set_enabled(true)` starts the radio the first time, in a one-shot
  low-priority task, and never blocks. `false` only ignores packets and drops
  pending presses; the radio stays up until reboot.
- `pad_rx_set_join_open()` opens joining on the title screen, the pause menu
  and the game over card, and closes it during play.
- `pad_rx_set_channel()` picks the Wi-Fi channel to listen on, 1..13 (other
  values are ignored). It must match the CH setting of the joysticks. If the
  radio is up it switches at once; otherwise the radio starts on it. The value
  lasts until reboot; the game decides whether to store it. `pad_rx_channel()`
  returns it (`PAD_RX_DEFAULT_CHANNEL`, 1, until changed), so the game can show
  it, for example "PAD CH 6".
- `pad_rx_read_slots()` fills `out[0]` (P1) and `out[1]` (P2) and returns the
  radio state: `OFF` (not enabled), `STARTING`, `WAITING` (listening) or
  `NO_RADIO`. Call it once per tick, also while the game is paused: reading
  clears `pressed`, so each press is reported once, even a press that started
  and ended between two reads.
- A slot is `EMPTY`, `CONNECTED` (packets younger than 250 ms) or `RESERVED`
  (its controller has gone silent and the slot waits for it). Games can show
  all three, for example "P2 ●", "P2 ○" and "P2 press A".

## Rules

1. Joining is open only while the game says so. With joining closed, packets
   from controllers that don't hold a slot are ignored.
2. A controller joins with a fresh A press: the receiver must have seen it with
   A released first, within the last 500 ms. A controller whose first packet
   already holds A doesn't join until it releases A and presses it again.
3. The join press is consumed: it is not reported in `pressed`, and A stays out
   of `buttons` until it is released, so it doesn't also start a run.
4. The first controller to join is P1, the second P2. While both slots are
   taken, other controllers are ignored.
5. Input goes neutral after 250 ms of silence (status `RESERVED`, axes and
   buttons 0). Sequence numbers are compared modulo 2^16 per slot; duplicates
   and late packets are dropped, and after 500 ms of silence any sequence is
   accepted, so a controller that restarts is followed again.
6. A slot stays reserved for its controller for 10 s of silence, so a
   controller that reboots gets its slot back, even during play. After 10 s the
   slot is freed the next time joining is open (when it opens, or while it
   stays open).
7. Holding SELECT for 1 s while joining is open leaves the slot. Only the time
   held while joining is open counts, so holding SELECT during play and then
   pausing doesn't leave at once.
8. When P1's slot is freed (leaving or an expired reservation) and P2 still
   holds a slot, P2 becomes P1. The controller that left can join again with a
   fresh A press.
9. A held button that was already held before a silence is not a new press
   when the same controller comes back.

There is no authentication: any nearby controller on the same channel can join
while joining is open.

## Channels

A channel separates sessions, not players: two games at two tables in the same
room pick different channels (1, 6 or 11) so they don't hear each other's
joysticks. The players of one game always share its channel and take slots, since
the radio listens on one channel at a time.

Changing the channel doesn't touch the slots. Joysticks still on the old
channel go silent and follow rules 5 and 6: input goes neutral after 250 ms,
and the slot is freed after 10 s the next time joining is open. A joystick
switched to the new channel within 10 s keeps its slot.

## Threads and radio ownership

Every function runs on the game loop. None of them waits for the radio to
start; switching channels while the radio is up calls `esp_wifi_set_channel`
from the game loop, outside the spinlock. The start task reads the wanted
channel right before tuning and publishes the channel it used together with
`WAITING`; if the game changed it meanwhile, the next `pad_rx_read_slots()`
switches. The ESP-NOW receive callback runs in the Wi-Fi
task and only feeds packets to the core. Shared state is guarded by a spinlock;
every critical section is a few copies.

The receiver must be the only Wi-Fi and ESP-NOW user in the application (the
game never joins a network; ESP-Iris uses USB). NVS, netif and the default
event loop are borrowed when they already exist. If the Wi-Fi driver or ESP-NOW
is already initialized by another component, the receiver reports `NO_RADIO`
instead of reconfiguring it. Only what it created is released when a later step
fails, and NVS is never erased.

## Files

| File | Built by | Role |
| --- | --- | --- |
| `include/pad_rx.h` | all | Public API above. |
| `private/pad_rx_core.h`, `pad_rx_core.c` | all | Platform-free slot rules. Time is passed in, no locks, no UI, no persistence. |
| `pad_rx_espnow.c` | firmware | Radio start task, receive callback, spinlock, `esp_timer` clock. |
| `pad_rx_host.c` | Host simulator | Stand-in that replays a packet script into the core. |
| `../app_pad/pad_packet.c` | all | The packet decoder, shared with the controller. |

`CMakeLists.txt` builds `pad_rx_espnow.c` and `pad_rx_core.c` for firmware
and needs the `app_pad` component for the decoder. The Host simulator can't
take include directories, so sources include each other by relative path
(`../app_pad/include/pad_packet.h`); keep the two folders side by side.

The Virtual Joystick controller doesn't call the receiver. Its firmware build
still compiles this component (every folder in `components/` is a component),
so a change that breaks the ESP-NOW backend breaks the controller build too;
the linker drops the unused code.

## Packet script

`pad_rx_host.c` reads a packet script when the environment variable
`PAD_RX_SCRIPT` names one (an absolute path, or relative to the simulator's
working directory, which is the workspace root under `mosaico.py`). Without it,
an enabled receiver waits forever, as before. The stand-in only stores the
channel: every scripted packet is heard.

```text
# frame  mac                sequence  flags  x      y  buttons  player
hz 30
0        02:00:00:00:00:01  1         0x02   0      0  0x0000   0
1        02:00:00:00:00:01  2         0x02   0      0  0x0001   1   # joins as P1
12       02:00:00:00:00:01  3         0x02   16000  0  0x0020   -
```

- One packet per line, fields separated by spaces or tabs. `#` starts a comment.
- `hz N` (optional, before the first packet) sets the frame rate used to turn
  frames into time; the default is 30.
- `frame`: the frame the packet arrives on, counted from 0. Frames must not go
  backwards; several packets can share a frame.
- `mac`: the sender, as six hex bytes separated by colons.
- `sequence` (0..65535), `flags` (0..255), `x` and `y` (-32767..32767) and
  `buttons` (0..65535) are the packet fields from the
  [packet protocol](../../README.md#packet-protocol). Numbers are decimal, or
  hex with `0x`.
- `player` (optional): an assertion checked right after the packet is fed:
  `1` or `2` for the slot this MAC must hold, `0` for none, `-` or nothing for
  no check.

The stand-in keeps its own frame clock: each `pad_rx_read_slots()` call after
the first enable is one frame, so packets for frame `F` are fed just before the
`F`-th read (counting from 0) returns. The clock keeps counting while the game
is paused, as long as the game keeps reading once per tick. Joining follows the
game's own `pad_rx_set_join_open()` calls. A malformed line or a failed `player`
assertion prints `pad_rx script <path>:<line>: <reason>` and exits the
simulator with status 1, so a replay can't pass by accident.

A game's replay runner sets the variable per replay, for example:

```python
env = dict(os.environ, PAD_RX_SCRIPT=str(project / "tests/pad_rx_scripts/two_players.txt"))
subprocess.run([sys.executable, "mosaico.py", "game", "sim", "--project", str(project),
                "--headless", "--frames", "120", "--scenario", str(scenario)], env=env, check=True)
```

## Tests

`tests/test_pad_rx.c` drives the core with interleaved controllers: the join
gesture, A held at the first packet, a stale release that doesn't arm a join,
the consumed join press, capacity, an unknown controller during play, silence
and resync, presses between reads, reconnecting within 10 s, a reservation
kept during play and freed when joining opens, leaving with SELECT (and a
short SELECT that doesn't), P2 promoted when P1 leaves, sequence wrap per
slot, the bounded table of joining candidates and corrupt datagrams.
`tests/test_pad_rx_host.c` checks the channel setting (default 1, 1..13 kept,
other values ignored, set before and after enabling) and runs the stand-in on
`tests/pad_rx_scripts/join_and_play.txt` and checks that
`wrong_player.txt` stops the run. `tests/run_tests.py` builds and runs both,
and checks `pad_rx.sha256` against the files.

## Vendoring

Games copy these files, unchanged and at the same paths, from a release tag of
[virtual-joystick-idea](https://github.com/proyecto26/virtual-joystick-idea):

```text
components/pad_rx/CMakeLists.txt
components/pad_rx/README.md
components/pad_rx/include/pad_rx.h
components/pad_rx/private/pad_rx_core.h
components/pad_rx/pad_rx_core.c
components/pad_rx/pad_rx_espnow.c
components/pad_rx/pad_rx_host.c
components/pad_rx/pad_rx.sha256
components/app_pad/CMakeLists.txt
components/app_pad/README.md
components/app_pad/include/pad_packet.h
components/app_pad/include/pad_stick.h
components/app_pad/pad_packet.c
components/app_pad/pad_stick.c
```

`app_pad` comes whole because its `CMakeLists.txt` builds both of its sources;
the stick math is small and unused by games.

1. Pick the tag, for example `v0.2.0`, the first one that carries `pad_rx`.
2. From the game's project folder, copy the files from a checkout of that tag:

   ```sh
   VJ=../virtual_joystick   # a checkout of the tag
   for f in $(awk '{print $2}' "$VJ/components/pad_rx/pad_rx.sha256") components/pad_rx/pad_rx.sha256; do
       mkdir -p "$(dirname "$f")" && cp "$VJ/$f" "$f"
   done
   ```

3. Check that every copied file matches the recorded SHA-256 (run it in the
   game's tests too, so a local edit is caught):

   ```sh
   shasum -a 256 -c components/pad_rx/pad_rx.sha256
   ```

4. Record the tag and its commit in the game's README, next to the receiver.
5. In the game, include `../pad_rx/include/pad_rx.h` from the runtime, add
   `pad_rx` to its `PRIV_REQUIRES`, and list
   `components/pad_rx/pad_rx_host.c`, `components/pad_rx/pad_rx_core.c` and
   `components/app_pad/pad_packet.c` in `game.sim.json`.

`pad_rx.sha256` lists every file above except itself. After changing any of
them here, regenerate it from the project folder (`run_tests.py` fails until
you do):

```sh
shasum -a 256 $(awk '{print $2}' components/pad_rx/pad_rx.sha256) > components/pad_rx/pad_rx.sha256.new \
    && mv components/pad_rx/pad_rx.sha256.new components/pad_rx/pad_rx.sha256
```
