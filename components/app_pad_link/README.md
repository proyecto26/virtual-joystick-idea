# app_pad_link

Sends the encoded controller packet to other devices. Version 1 broadcasts over
ESP-NOW; the BLE HID gamepad transport is tracked in #2. High-Speed USB is not
used: it belongs to ESP-Iris on this product.

```c
if (!app_pad_link_start(NULL)) {            /* channel 1 */
    /* The controller keeps working on screen; the status bar shows NO RADIO. */
}
app_pad_link_send(packet, PAD_PACKET_SIZE); /* once per tick, never blocks */
app_pad_link_stats_t stats = app_pad_link_stats();
app_pad_link_stop();
```

## Firmware: ESP-NOW broadcast

`pad_link_espnow.c` brings Wi-Fi up in station mode without connecting to an
access point, fixes the channel (default 1), turns Wi-Fi power save off for
latency and adds the broadcast peer `FF:FF:FF:FF:FF:FF`. Packets are sent
unencrypted to every ESP-NOW receiver on that channel. A receiver that wants a
single controller filters on the sender MAC address. It needs only ESP-IDF
components (`esp_wifi`, `esp_event`, `nvs_flash`); there is no third-party
dependency.

Wi-Fi stores PHY calibration in the application's own `nvs` partition, so start
initializes it. Start never erases NVS and never touches the retained `sysmeta`
partition. If NVS, Wi-Fi or ESP-NOW fails, start rolls back what it acquired,
reports `APP_PAD_LINK_ERROR` and returns false; `send` then does nothing.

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
the game loop only; the ESP-NOW send callback runs in the Wi-Fi task and only
updates atomic counters. `start` can take a few hundred milliseconds while Wi-Fi
starts and is called once from the runtime's `initialize`; `stop` is called from
`shutdown`. The label is a borrowed string valid until the next `start`.
