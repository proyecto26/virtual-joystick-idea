# app_pad_link

Sends the encoded controller packet to other devices. Version 1 broadcasts over
ESP-NOW; the BLE HID gamepad transport is tracked in #2. High-Speed USB is not
used: it belongs to ESP-Iris on this product.

```c
/* After the first frame: returns at once, the radio comes up in the background. */
(void)app_pad_link_start(NULL);             /* channel 1, after a 2 s delay */
app_pad_link_send(packet, PAD_PACKET_SIZE); /* once per tick, never blocks */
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
mode, start, power save off, the fixed channel (default 1), then ESP-NOW and the
broadcast peer `FF:FF:FF:FF:FF:FF`. It logs the free internal heap before and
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

## Host: simulator stand-in

`game.sim.json` compiles `pad_link_host.c` instead. It accepts every packet,
counts it and reports the label `SIMULATOR`, so replays can check the stream
without a radio. The firmware CMake file never compiles it.

## Contracts

The radio is one per chip, so the link is a process-wide singleton owned by
the game runtime. `start`, `stop`, `send`, `stats` and `label` are called from
the game loop only. The start task fills the channel, label and radio handles
and then publishes the status with release ordering; the game loop reads the
status with acquire ordering before using them. The ESP-NOW send callback runs
in the Wi-Fi task and only updates atomic counters. The runtime requests the
start after its first rendered frame and stops the link from `shutdown`; stop
cancels a pending start and waits up to 3 s for a start in progress. The status
bar label is `STARTING` until the task finishes, then `ESP-NOW CH 1` or
`NO RADIO`.
