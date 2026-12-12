# Hardware acceptance

The firmware starts the radio about 2 s after ESP-Iris has accepted the image on
the first frame. That keeps Wi-Fi from delaying acceptance, but it also means a
radio problem that appears later is no longer caught by the automatic rollback:
the image is already marked healthy. Run this gate on one board before sharing a
build that changes the radio, Wi-Fi configuration or memory use.

All commands run from `projects/virtual_joystick` in the esp-mosaico-vibe
workspace with the pinned ESP-IDF environment active. Always pass the board's
`--device-id`.

## Before installing

1. Keep a known-good bundle outside any build directory, for example the last
   release that passed this gate, and note its absolute path.
2. Build the candidate: `python ../../mosaico.py game build --project . --target iris`
   and copy the printed `.irisfw` next to the known-good one.

## Install

```sh
python ../../mosaico.py iris test enter-recovery --device-id <id>
python ../../mosaico.py iris system-update --bundle <candidate.irisfw> --device-id <id>
```

Expect `validation: target firmware and system partitions are healthy`.

## Checks

1. Wait at least 60 s with the radio up, then run
   `python ../../mosaico.py iris device-status --device-id <id> --json`.
   Pass: `project_name` is `virtual_joystick`, `firmware_mode` is `normal`,
   `crash_count` is 0, and the command reaches the board over USB.
2. `python ../../mosaico.py iris logs --device-id <id> --snapshot` shows
   `pad_link: radio start ESP_OK; internal heap A -> B bytes` and then
   `pad_link: tx: sent=N failed=0` every 5 s with N growing.
3. `python ../../mosaico.py iris screenshot --device-id <id> <out.png>` shows the
   controller with `ESP-NOW CH 1` in the status line.
4. Run `python ../../mosaico.py iris restart --device-id <id>` three times. After
   each boot wait 60 s and repeat checks 1 and 2 (a new Boot ID each time).

The build fails the gate if any check fails, the board leaves USB, or the
status line shows `NO RADIO` or `ESP-NOW TX FAILING`.

## If a build drops USB

Do not retry writes while the board is absent. Power the board off, hold the
**AI** button while powering it on to enter Vibe Mode, confirm it with
`iris device-status` (`firmware_mode` is `recovery`), then install the
known-good bundle with `iris system-update --bundle <known-good.irisfw>`.
Never use `recover` for this: it rewrites the base firmware.
