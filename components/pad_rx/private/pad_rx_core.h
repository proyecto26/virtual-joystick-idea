// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../include/pad_rx.h"

/* Platform-free slot state machine, shared by the ESP-NOW backend, the Host
 * stand-in and the unit tests. Times are microseconds from any monotonic
 * clock. Not thread-safe: the caller serializes every call. */
#define PAD_RX_MAC_LEN        6
#define PAD_RX_CONNECTED_US   250000     /* Younger packets mean "connected". */
#define PAD_RX_RESYNC_US      500000     /* After this silence any sequence is accepted. */
#define PAD_RX_LEAVE_US       1000000    /* SELECT held this long while joining is open leaves. */
#define PAD_RX_RESERVE_US     10000000   /* A silent slot is kept this long for its controller. */
#define PAD_RX_CANDIDATES     4          /* Unknown controllers watched for a join press. */

typedef struct {
    bool bound;
    uint8_t mac[PAD_RX_MAC_LEN];
    uint16_t sequence;
    int64_t last_us;
    int16_t x, y;
    uint16_t buttons;         /* Held, as last received. */
    uint16_t consumed;        /* Held buttons hidden from the game until released (the join press). */
    uint16_t pressed;         /* Presses since the previous read. */
    int64_t select_since_us;  /* When SELECT went down; valid while it is held. */
} pad_rx_core_slot_t;

typedef struct {
    bool used;
    bool armed;               /* Seen with A released, recently: the next A press joins. */
    uint8_t mac[PAD_RX_MAC_LEN];
    int64_t last_us;
} pad_rx_candidate_t;

typedef struct {
    bool join_open;
    int64_t join_opened_us;
    pad_rx_core_slot_t slot[PAD_RX_MAX_SLOTS];          /* slot[0] is P1. */
    pad_rx_candidate_t candidate[PAD_RX_CANDIDATES];
} pad_rx_core_t;

/** Zero state: no slots, joining closed. A zeroed struct is also valid. */
void pad_rx_core_init(pad_rx_core_t *core);
/** Offer one received datagram. Returns true when it updated a slot or joined one. */
bool pad_rx_core_receive(pad_rx_core_t *core, const uint8_t mac[PAD_RX_MAC_LEN],
                         const uint8_t *data, size_t length, int64_t now_us);
/** Open or close joining. Opening frees slots silent for PAD_RX_RESERVE_US. */
void pad_rx_core_set_join_open(pad_rx_core_t *core, bool open, int64_t now_us);
/** Sample every slot (index i is player i + 1); clears the pending presses. */
void pad_rx_core_read(pad_rx_core_t *core, int64_t now_us, pad_rx_slot_t out[PAD_RX_MAX_SLOTS]);
/** Drop pending presses (used when the receiver is disabled). */
void pad_rx_core_clear_presses(pad_rx_core_t *core);
/** Player number (1..PAD_RX_MAX_SLOTS) holding this MAC, or 0. */
uint8_t pad_rx_core_player_of(const pad_rx_core_t *core, const uint8_t mac[PAD_RX_MAC_LEN]);
