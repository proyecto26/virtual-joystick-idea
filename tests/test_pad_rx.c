// SPDX-License-Identifier: MIT
/* Native unit tests for the multi-slot receiver core (no radio), with
 * interleaved controllers. Build and run through tests/run_tests.py. */
#include <stdio.h>
#include "../components/app_pad/include/pad_packet.h"
#include "../components/pad_rx/private/pad_rx_core.h"

static int s_failures;

#define CHECK(cond) do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++s_failures; \
        } \
    } while (0)

#define MS 1000LL
#define A      PAD_RX_BUTTON_A
#define SELECT PAD_RX_BUTTON_SELECT
#define START  PAD_RX_BUTTON_START

typedef struct {
    uint8_t mac[PAD_RX_MAC_LEN];
    uint16_t sequence;
} joystick_t;

static joystick_t joystick(uint8_t last)
{
    return (joystick_t) {
        .mac = {0x02, 0x00, 0x00, 0x00, 0x00, last}, .sequence = 100
    };
}

/* Send the next packet of a controller at time t (ms). */
static bool send_at(pad_rx_core_t *core, joystick_t *j, uint16_t buttons, int16_t x, int64_t t_ms)
{
    const pad_packet_state_t state = {
        .flags = PAD_PACKET_FLAG_ACTIVE, .sequence = ++j->sequence, .x = x, .buttons = buttons
    };
    uint8_t packet[PAD_PACKET_SIZE];
    if (pad_packet_encode(&state, packet, sizeof(packet)) != PAD_PACKET_OK) {
        return false;
    }
    return pad_rx_core_receive(core, j->mac, packet, sizeof(packet), t_ms * MS);
}

/* Release A, then press it: the join gesture. */
static bool join(pad_rx_core_t *core, joystick_t *j, int64_t t_ms)
{
    (void)send_at(core, j, 0, 0, t_ms);
    return send_at(core, j, A, 0, t_ms + 33);
}

static void read_at(pad_rx_core_t *core, int64_t t_ms, pad_rx_slot_t out[PAD_RX_MAX_SLOTS])
{
    pad_rx_core_read(core, t_ms * MS, out);
}

static pad_rx_core_t open_core(void)
{
    pad_rx_core_t core;
    pad_rx_core_init(&core);
    pad_rx_core_set_join_open(&core, true, 0);
    return core;
}

static void test_join_gesture_and_consumed_press(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    read_at(&core, 0, s);
    CHECK(s[0].status == PAD_RX_SLOT_EMPTY && s[0].player == 0);
    CHECK(!send_at(&core, &j1, 0, 500, 10));           /* Heard, A released: not joined yet. */
    read_at(&core, 20, s);
    CHECK(s[0].status == PAD_RX_SLOT_EMPTY);
    CHECK(send_at(&core, &j1, A, 500, 43));            /* Fresh A press joins as P1. */
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 1);
    read_at(&core, 50, s);
    CHECK(s[0].status == PAD_RX_SLOT_CONNECTED && s[0].player == 1 && s[0].x == 500);
    CHECK(s[0].pressed == 0 && s[0].buttons == 0);     /* The join press is consumed. */
    CHECK(send_at(&core, &j1, A, 0, 76));               /* Still the same press. */
    read_at(&core, 80, s);
    CHECK(s[0].pressed == 0 && s[0].buttons == 0);
    CHECK(send_at(&core, &j1, 0, 0, 109));
    CHECK(send_at(&core, &j1, A, 0, 142));              /* A new press counts. */
    read_at(&core, 150, s);
    CHECK(s[0].pressed == A && s[0].buttons == A);
    read_at(&core, 160, s);
    CHECK(s[0].pressed == 0);                           /* Reported once. */
}

static void test_a_held_at_first_packet(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    CHECK(!send_at(&core, &j1, A, 0, 10));
    CHECK(!send_at(&core, &j1, A, 0, 43));             /* Still held: no join. */
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 0);
    CHECK(!send_at(&core, &j1, 0, 0, 76));
    CHECK(send_at(&core, &j1, A, 0, 109));             /* Released, then pressed: joins. */
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 1);
}

static void test_stale_release_does_not_arm(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    CHECK(!send_at(&core, &j1, 0, 0, 10));
    /* Silent past the resync window, then back with A held (a reboot holding A). */
    CHECK(!send_at(&core, &j1, A, 0, 10 + PAD_RX_RESYNC_US / MS));
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 0);
}

static void test_capacity_and_interleaving(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1), j2 = joystick(2), j3 = joystick(3);
    /* Interleaved: j2 releases first, j1 presses first. */
    (void)send_at(&core, &j2, 0, 0, 0);
    (void)send_at(&core, &j1, 0, 0, 5);
    (void)send_at(&core, &j3, 0, 0, 7);
    CHECK(send_at(&core, &j1, A, 100, 20));
    CHECK(send_at(&core, &j2, A, 200, 25));
    CHECK(!send_at(&core, &j3, A, 300, 30));           /* Full: a third controller is ignored. */
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 1);
    CHECK(pad_rx_core_player_of(&core, j2.mac) == 2);
    CHECK(pad_rx_core_player_of(&core, j3.mac) == 0);
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    CHECK(send_at(&core, &j2, START, -7, 40));
    CHECK(send_at(&core, &j1, 0, 9, 45));
    read_at(&core, 50, s);
    CHECK(s[0].x == 9 && s[0].pressed == 0);
    CHECK(s[1].x == -7 && s[1].pressed == START && s[1].player == 2);
}

static void test_unknown_controller_during_play(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1), j2 = joystick(2);
    CHECK(join(&core, &j1, 0));
    pad_rx_core_set_join_open(&core, false, 100 * MS);
    CHECK(!send_at(&core, &j2, 0, 0, 110));
    CHECK(!send_at(&core, &j2, A, 0, 143));            /* Ignored while joining is closed. */
    CHECK(pad_rx_core_player_of(&core, j2.mac) == 0);
    CHECK(send_at(&core, &j1, A, 50, 150));             /* The joined controller still plays. */
    /* Joining opens with j2 holding A: it must release first. */
    pad_rx_core_set_join_open(&core, true, 200 * MS);
    CHECK(!send_at(&core, &j2, A, 0, 210));
    CHECK(!send_at(&core, &j2, 0, 0, 243));
    CHECK(send_at(&core, &j2, A, 0, 276));
    CHECK(pad_rx_core_player_of(&core, j2.mac) == 2);
}

static void test_silence_and_resync(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    CHECK(join(&core, &j1, 0));
    CHECK(send_at(&core, &j1, START, 1234, 66));
    const uint16_t last = j1.sequence;
    /* Duplicates and late packets are dropped. */
    j1.sequence = (uint16_t)(last - 1);
    CHECK(!send_at(&core, &j1, 0, 0, 80));             /* Same sequence again. */
    j1.sequence = (uint16_t)(last - 2);
    CHECK(!send_at(&core, &j1, 0, 0, 90));             /* Older. */
    read_at(&core, 100, s);
    CHECK(s[0].x == 1234);
    /* 250 ms of silence: neutral, slot reserved. */
    read_at(&core, 66 + PAD_RX_CONNECTED_US / MS, s);
    CHECK(s[0].status == PAD_RX_SLOT_RESERVED && s[0].player == 1);
    CHECK(s[0].x == 0 && s[0].buttons == 0 && s[0].pressed == 0);
    /* Restarted controller (sequence back to 0): too soon looks like a replay. */
    j1.sequence = 0xFFFF;
    CHECK(!send_at(&core, &j1, 0, 7, 400));
    j1.sequence = 0xFFFF;
    CHECK(send_at(&core, &j1, 0, 7, 66 + PAD_RX_RESYNC_US / MS));
    read_at(&core, 600, s);
    CHECK(s[0].status == PAD_RX_SLOT_CONNECTED && s[0].x == 7);
}

static void test_press_between_reads(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    CHECK(join(&core, &j1, 0));
    CHECK(send_at(&core, &j1, 0, 0, 66));
    CHECK(send_at(&core, &j1, START, 0, 99));
    CHECK(send_at(&core, &j1, 0, 0, 132));
    read_at(&core, 140, s);
    CHECK(s[0].pressed == START && s[0].buttons == 0);
    /* Coming back with START still held after a silence is not a new press. */
    CHECK(send_at(&core, &j1, START, 0, 170));
    read_at(&core, 180, s);
    CHECK(s[0].pressed == START);
    CHECK(send_at(&core, &j1, START, 0, 1500));
    read_at(&core, 1500, s);
    CHECK(s[0].pressed == 0 && s[0].buttons == START);
    /* Disabling drops pending presses. */
    CHECK(send_at(&core, &j1, 0, 0, 1533));
    CHECK(send_at(&core, &j1, A, 0, 1566));
    pad_rx_core_clear_presses(&core);
    read_at(&core, 1570, s);
    CHECK(s[0].pressed == 0);
}

static void test_reconnect_within_reservation(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1), j2 = joystick(2), j3 = joystick(3);
    CHECK(join(&core, &j1, 0));
    CHECK(join(&core, &j2, 100));
    pad_rx_core_set_join_open(&core, false, 200 * MS);
    /* j1 reboots: silent for 9 s, then back with a fresh sequence. */
    j1.sequence = 0;
    const int64_t back = 133 + PAD_RX_RESERVE_US / MS - 1000;
    CHECK(send_at(&core, &j1, 0, 11, back));
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 1);
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    read_at(&core, back, s);
    CHECK(s[0].status == PAD_RX_SLOT_CONNECTED && s[0].x == 11);
    CHECK(s[1].status == PAD_RX_SLOT_RESERVED);
    /* Joining opens while j2 has been silent under 10 s: its slot is kept. */
    pad_rx_core_set_join_open(&core, true, back * MS);
    CHECK(!join(&core, &j3, back));
    CHECK(pad_rx_core_player_of(&core, j2.mac) == 2);
}

static void test_reservation_freed_only_when_joining_opens(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1), j2 = joystick(2), j3 = joystick(3);
    CHECK(join(&core, &j1, 0));
    CHECK(join(&core, &j2, 100));
    pad_rx_core_set_join_open(&core, false, 200 * MS);
    /* During play j2 goes silent for 30 s while j1 keeps playing. */
    for (int64_t t = 300; t < 30000; t += 100) {
        (void)send_at(&core, &j1, 0, 0, t);
    }
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    read_at(&core, 30000, s);
    CHECK(s[1].status == PAD_RX_SLOT_RESERVED && s[1].player == 2);
    /* Joining opens: the expired reservation is freed and j3 can join. */
    pad_rx_core_set_join_open(&core, true, 30000 * MS);
    read_at(&core, 30000, s);
    CHECK(s[1].status == PAD_RX_SLOT_EMPTY);
    CHECK(join(&core, &j3, 30050));
    CHECK(pad_rx_core_player_of(&core, j3.mac) == 2);
    /* j2 comes back too late: it is an unknown controller now. */
    CHECK(!send_at(&core, &j2, A, 0, 30100));
    CHECK(pad_rx_core_player_of(&core, j2.mac) == 0);
}

static void test_reservation_freed_while_open(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    CHECK(join(&core, &j1, 0));
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    read_at(&core, 33 + PAD_RX_RESERVE_US / MS - 1, s);
    CHECK(s[0].status == PAD_RX_SLOT_RESERVED);
    read_at(&core, 33 + PAD_RX_RESERVE_US / MS, s);
    CHECK(s[0].status == PAD_RX_SLOT_EMPTY);
}

static void test_leave_with_select_and_promotion(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1), j2 = joystick(2);
    CHECK(join(&core, &j1, 0));
    CHECK(join(&core, &j2, 10));
    /* SELECT held during play does not count toward leaving. */
    pad_rx_core_set_join_open(&core, false, 100 * MS);
    int64_t t = 100;
    for (; t <= 2000; t += 33) {
        CHECK(send_at(&core, &j1, SELECT, 0, t));
        (void)send_at(&core, &j2, 0, 5, t + 1);
    }
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 1);
    /* Joining opens with SELECT still held: the second counts from the opening. */
    const int64_t opened = t;
    pad_rx_core_set_join_open(&core, true, opened * MS);
    for (; t < opened + PAD_RX_LEAVE_US / MS; t += 33) {
        (void)send_at(&core, &j1, SELECT, 0, t);
        (void)send_at(&core, &j2, 0, 5, t + 1);
        CHECK(pad_rx_core_player_of(&core, j1.mac) == 1);
    }
    CHECK(send_at(&core, &j1, SELECT, 0, t));           /* 1 s held: accepted, and left. */
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 0);
    CHECK(pad_rx_core_player_of(&core, j2.mac) == 1);   /* P2 became P1. */
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    read_at(&core, t + 1, s);
    CHECK(s[0].status == PAD_RX_SLOT_CONNECTED && s[0].player == 1 && s[0].x == 5);
    CHECK(s[1].status == PAD_RX_SLOT_EMPTY && s[1].player == 0);
    /* The controller that left can join again, now as P2. */
    CHECK(join(&core, &j1, t + 100));
    CHECK(pad_rx_core_player_of(&core, j1.mac) == 2);
}

static void test_short_select_does_not_leave(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    CHECK(join(&core, &j1, 0));
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    CHECK(send_at(&core, &j1, SELECT, 0, 66));
    CHECK(send_at(&core, &j1, SELECT, 0, 900));
    CHECK(send_at(&core, &j1, 0, 0, 933));
    CHECK(send_at(&core, &j1, SELECT, 0, 966));
    CHECK(send_at(&core, &j1, SELECT, 0, 1900));        /* Re-pressed: under 1 s again. */
    read_at(&core, 1900, s);
    CHECK(s[0].status == PAD_RX_SLOT_CONNECTED && (s[0].pressed & SELECT));
}

static void test_sequence_wrap_per_slot(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1), j2 = joystick(2);
    j1.sequence = 65530;
    j2.sequence = 10;
    CHECK(join(&core, &j1, 0));
    CHECK(join(&core, &j2, 5));
    for (int64_t t = 100; t < 400; t += 33) {
        CHECK(send_at(&core, &j1, 0, 1, t));            /* Wraps 65535 -> 0 in here. */
        CHECK(send_at(&core, &j2, 0, 2, t + 2));
    }
    CHECK(j1.sequence < 100);
    /* An old j1 sequence stays old even though j2 is far from it. */
    const uint16_t keep = j1.sequence;
    j1.sequence = 65533;
    CHECK(!send_at(&core, &j1, 0, 3, 420));
    j1.sequence = keep;
    CHECK(send_at(&core, &j1, 0, 4, 430));
    pad_rx_slot_t s[PAD_RX_MAX_SLOTS];
    read_at(&core, 431, s);
    CHECK(s[0].x == 4 && s[1].x == 2);
}

static void test_candidate_table_is_bounded(void)
{
    pad_rx_core_t core = open_core();
    joystick_t many[PAD_RX_CANDIDATES + 3];
    for (int i = 0; i < PAD_RX_CANDIDATES + 3; ++i) {
        many[i] = joystick((uint8_t)(10 + i));
        (void)send_at(&core, &many[i], 0, 0, i);
    }
    /* The newest still joins; the oldest was dropped and must release again. */
    CHECK(send_at(&core, &many[PAD_RX_CANDIDATES + 2], A, 0, 50));
    CHECK(!send_at(&core, &many[0], A, 0, 60));
}

static void test_corrupt_datagrams(void)
{
    pad_rx_core_t core = open_core();
    joystick_t j1 = joystick(1);
    const uint8_t junk[PAD_PACKET_SIZE] = {0x56, 0x4A, 0x01};
    CHECK(!pad_rx_core_receive(&core, j1.mac, junk, sizeof(junk), 0));
    CHECK(!pad_rx_core_receive(&core, j1.mac, junk, 3, 0));
    CHECK(!pad_rx_core_receive(NULL, j1.mac, junk, sizeof(junk), 0));
    pad_rx_core_read(NULL, 0, NULL);
}

int main(void)
{
    test_join_gesture_and_consumed_press();
    test_a_held_at_first_packet();
    test_stale_release_does_not_arm();
    test_capacity_and_interleaving();
    test_unknown_controller_during_play();
    test_silence_and_resync();
    test_press_between_reads();
    test_reconnect_within_reservation();
    test_reservation_freed_only_when_joining_opens();
    test_reservation_freed_while_open();
    test_leave_with_select_and_promotion();
    test_short_select_does_not_leave();
    test_sequence_wrap_per_slot();
    test_candidate_table_is_bounded();
    test_corrupt_datagrams();
    if (s_failures) {
        fprintf(stderr, "%d check(s) failed\n", s_failures);
        return 1;
    }
    printf("test_pad_rx: all checks passed\n");
    return 0;
}
