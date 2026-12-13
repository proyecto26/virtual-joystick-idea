// SPDX-License-Identifier: MIT
/* Drives the pad_rx Host stand-in like a game would: one pad_rx_read_slots
 * call per frame, joining opened and closed on fixed frames. run_tests.py sets
 * PAD_RX_SCRIPT to tests/pad_rx_scripts/join_and_play.txt and expects success,
 * then to wrong_player.txt and expects the stand-in to exit with status 1.
 * It also checks the channel setting: default 1, 1..13 kept, others ignored. */
#include <stdio.h>
#include "../components/pad_rx/include/pad_rx.h"

static int s_failures;

#define CHECK(cond) do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: frame %d: CHECK failed: %s\n", __FILE__, __LINE__, frame, #cond); \
            ++s_failures; \
        } \
    } while (0)

int main(void)
{
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    int frame = -1;
    CHECK(pad_rx_channel() == PAD_RX_DEFAULT_CHANNEL && PAD_RX_DEFAULT_CHANNEL == 1);
    pad_rx_set_channel(6);
    CHECK(pad_rx_channel() == 6);
    pad_rx_set_channel(0);                         /* Out of range: ignored. */
    CHECK(pad_rx_channel() == 6);
    pad_rx_set_channel(14);
    CHECK(pad_rx_channel() == 6);
    pad_rx_set_channel(13);
    CHECK(pad_rx_channel() == 13);
    pad_rx_set_channel(11);                        /* Before enabling: used when it starts. */
    CHECK(pad_rx_read_slots(s) == PAD_RX_OFF);   /* Not enabled: no clock yet. */
    for (frame = 0; frame <= 60; ++frame) {
        if (frame == 0) {
            pad_rx_set_enabled(true);
            pad_rx_set_join_open(true);
        } else if (frame == 10) {
            pad_rx_set_join_open(false);
        } else if (frame == 20) {
            pad_rx_set_join_open(true);
        }
        CHECK(pad_rx_read_slots(s) == PAD_RX_WAITING);
        switch (frame) {
        case 0:
            CHECK(s[0].status == PAD_RX_SLOT_EMPTY);
            break;
        case 1:
            CHECK(s[0].status == PAD_RX_SLOT_CONNECTED && s[0].player == 1);
            CHECK(s[0].pressed == 0 && s[0].buttons == 0);   /* Join press consumed. */
            break;
        case 4:
            CHECK(s[1].status == PAD_RX_SLOT_CONNECTED && s[1].player == 2);
            break;
        case 12:
            CHECK(s[0].x == 16000);
            CHECK(s[1].status == PAD_RX_SLOT_RESERVED);
            break;
        case 13:
            CHECK(s[0].pressed == PAD_RX_BUTTON_START);
            break;
        case 30:
            pad_rx_set_channel(1);                 /* While listening: slots are kept. */
            CHECK(pad_rx_channel() == 1);
            break;
        case 51:
            CHECK(s[0].status == PAD_RX_SLOT_CONNECTED && s[0].player == 1 && s[0].x == -9000);
            CHECK(s[1].status == PAD_RX_SLOT_EMPTY);
            break;
        default:
            break;
        }
    }
    if (s_failures) {
        fprintf(stderr, "%d check(s) failed\n", s_failures);
        return 1;
    }
    CHECK(pad_rx_channel() == 1);
    printf("test_pad_rx_host: all checks passed\n");
    return 0;
}
