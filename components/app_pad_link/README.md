# app_pad_link

Sends the encoded controller packet to other devices. Version 1 broadcasts over
ESP-NOW; the BLE HID gamepad transport is tracked in #2. High-Speed USB is not
used: it belongs to ESP-Iris on this product.

```c
/* After the first frame: returns at once, the radio comes up in the background. */
(void)app_pad_link_start(NULL);             /* channel 1, after a 2 s delay */
app_pad_link_send(packet, PAD_PACKET_SIZE); /* once per tick, never blocks */
(void)app_pad_link_set_channel(6);          /* the CH button: 1, 6 or 11 */
app_pad_link_stats_t stats = app_pad_link_stats();
app_pad_link_stop();
```

## Firmware: ESP-NOW broadcast

`pad_link_espnow.c` brings the radio up in a low-priority task
(`pad_link_start`), after `start_delay_ms` (2 s by default), so `start` never
blocks the game loop and ESP-Iris can accept the image on the first frame before
Wi-Fi allocates memory or calibrates the PHY. The start follows the same order as
the BSP's `mosaico_peer_link`: NVS, `esp_netif_init`, the default event loop, the
default STA netif (reused if one exists), `esp_wifi_init`, RAM storage, station
mode, start, power save off, the channel (default 1), then ESP-NOW and the
broadcast peer `FF:FF:FF:FF:FF:FF` on channel 0, which follows the station's
channel. It logs the free internal heap before and
after. Packets are sent unencrypted to every ESP-NOW receiver on that channel. A
receiver that wants a single controller filters on the sender MAC address. It
needs only ESP-IDF components (`esp_wifi`, `esp_netif`, `esp_event`,
`nvs_flash`); there is no third-party dependency.

On this product build `esp_wifi_init` and `esp_now_*` link from the native
ESP32-S31 Wi-Fi libraries. The `CONFIG_ESP_WIFI_REMOTE_*` options only add an
optional secondary remote interface whose functions are weak stubs; no ESP-Hosted
backend is linked, so ESP-NOW does not go over a co-processor.

Wi-Fi stores PHY calibration in the application's own `nvs` partition, so start
initializes it. Start never erases NVS and never touches the retained `sysmeta`
partition. If any step fails, the task rolls back what it acquired (including a
netif it created) and reports `APP_PAD_LINK_ERROR`; `send` then does nothing.

`send` hands the packet to ESP-NOW without waiting. When the ESP-NOW queue is
full the packet is dropped and counted in `failed`; the next tick sends the
current state again. `sent` counts packets the radio reported as transmitted. Every 150 sends (about
5 s) the link logs `tx: sent=N failed=M` at info level, which is the on-device
evidence that packets leave the radio.

## Channel

`app_pad_link_set_channel()` picks the Wi-Fi channel, 1..13, and returns false
for other values. The choice lasts until reboot; nothing is stored in NVS.

- `READY`: the game loop retunes the station with `esp_wifi_set_channel` at
  once and the label changes to the new `ESP-NOW CH <n>`. Because the broadcast
  peer follows the station channel, nothing else changes. If the radio refuses,
  the call returns false, the error is logged once and the old channel stays.
- `STARTING`: the value is stored. The start task reads the newest value right
  before it tunes, so a change made during the 2 s delay is used directly. A
  change made after the task tuned is applied on the game loop by the next
  `send` or `label` after `READY`.
- Stopped or `ERROR`: stored for the next `start`. A non-zero `channel` in the
  `start` configuration replaces it.

`stats().channel` and the label always show the channel the radio is on (or
will start on), never a wanted channel that hasn't been applied yet.

## Host: simulator stand-in

`game.sim.json` compiles `pad_link_host.c` instead. It accepts every packet,
counts it and reports the label `SIMULATOR`, so replays can check the stream
without a radio. `set_channel` changes `stats().channel` at once while ready. The firmware CMake file never compiles it.

## Contracts

The radio is one per chip, so the link is a process-wide singleton owned by
the game runtime. `start`, `stop`, `set_channel`, `send`, `stats` and `label`
are called from the game loop only.

- Ownership: while a start task exists (`worker_active`), it owns the Wi-Fi,
  netif and ESP-NOW handles; once it exits, the game loop owns them. The task
  fills the tuned channel and label, publishes the status with release ordering, then
  clears `worker_active` and gives `start_done` exactly once. `start` drains
  any old completion token before creating a task, so `stop` only waits for the
  current one.
- Cancel: `stop` sets a cancel flag and waits up to 3 s. The start task checks
  the flag after every init step, and if it is set it releases whatever it
  acquired and publishes `OFF` itself, even after `stop` gave up waiting. A
  timed-out stop shows `STOPPING`, logs a warning and counts `stop_timeouts`.
  `start` refuses to run while an earlier task is still alive.
- Failure: if the semaphore or the task cannot be created, `start` publishes
  `ERROR` and the label shows `NO RADIO`.
- Channel: the wanted channel is an atomic written by the game loop and read
  by the start task once, before tuning. After `READY` only the game loop
  retunes and rewrites the label.
- Labels: `STARTING`, `ESP-NOW CH 1` (or the channel in use), `NO RADIO` or `STOPPING`. The runtime adds
  `ESP-NOW TX FAILING` when a whole second of sends failed with none
  succeeding, and pulses the status dot with confirmed sends only.

The ESP-NOW send callback runs in the Wi-Fi task and only updates atomic
counters. The runtime requests the start after its first rendered frame and
stops the link from `shutdown`. See `docs/hardware-acceptance.md` for the
on-board gate this design requires.
