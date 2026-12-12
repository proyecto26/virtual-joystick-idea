// SPDX-License-Identifier: MIT
/* Which datagrams to trust, who holds which slot and how to report it; see
 * private/pad_rx_core.h and the rules in README.md. */
#include <string.h>
#include "../app_pad/include/pad_packet.h"
#include "private/pad_rx_core.h"

static bool same_mac(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, PAD_RX_MAC_LEN) == 0;
}

static int find_slot(const pad_rx_core_t *core, const uint8_t *mac)
{
    for (int i = 0; i < PAD_RX_MAX_SLOTS; ++i) {
        if (core->slot[i].bound && same_mac(core->slot[i].mac, mac)) {
            return i;
        }
    }
    return -1;
}

/* Free a slot; the players behind it move up, so P2 becomes P1. */
static void free_slot(pad_rx_core_t *core, int index)
{
    for (int i = index; i + 1 < PAD_RX_MAX_SLOTS; ++i) {
        core->slot[i] = core->slot[i + 1];
    }
    memset(&core->slot[PAD_RX_MAX_SLOTS - 1], 0, sizeof(core->slot[0]));
}

/* While joining is open, slots silent for longer than the reservation are freed. */
static void expire_reservations(pad_rx_core_t *core, int64_t now_us)
{
    if (!core->join_open) {
        return;
    }
    for (int i = PAD_RX_MAX_SLOTS - 1; i >= 0; --i) {
        if (core->slot[i].bound && now_us - core->slot[i].last_us >= PAD_RX_RESERVE_US) {
            free_slot(core, i);
        }
    }
}

static void update_slot(pad_rx_core_t *core, int index, const pad_packet_state_t *pad, int64_t now_us)
{
    pad_rx_core_slot_t *s = &core->slot[index];
    const uint16_t went_down = (uint16_t)(pad->buttons & ~s->buttons);
    if (went_down & PAD_RX_BUTTON_SELECT) {
        s->select_since_us = now_us;
    }
    s->consumed &= pad->buttons;               /* A consumed button counts again once released. */
    s->pressed |= (uint16_t)(went_down & ~s->consumed);
    s->buttons = pad->buttons;
    s->x = pad->x;
    s->y = pad->y;
    s->sequence = pad->sequence;
    s->last_us = now_us;
    if (core->join_open && (s->buttons & PAD_RX_BUTTON_SELECT)) {
        /* Only the time held while joining is open counts toward leaving. */
        const int64_t since = s->select_since_us > core->join_opened_us ? s->select_since_us : core->join_opened_us;
        if (now_us - since >= PAD_RX_LEAVE_US) {
            free_slot(core, index);
        }
    }
}

static pad_rx_candidate_t *candidate_for(pad_rx_core_t *core, const uint8_t *mac, int64_t now_us)
{
    pad_rx_candidate_t *oldest = &core->candidate[0];
    for (int i = 0; i < PAD_RX_CANDIDATES; ++i) {
        pad_rx_candidate_t *c = &core->candidate[i];
        if (c->used && same_mac(c->mac, mac)) {
            return c;
        }
        if (!c->used || (oldest->used && c->last_us < oldest->last_us)) {
            oldest = c;
        }
    }
    /* Not watched yet: take a free entry or the one heard least recently. */
    memset(oldest, 0, sizeof(*oldest));
    oldest->used = true;
    oldest->last_us = now_us;
    memcpy(oldest->mac, mac, PAD_RX_MAC_LEN);
    return oldest;
}

/* An unknown controller while joining is open: a fresh A press takes the first free slot. */
static bool offer_join(pad_rx_core_t *core, const uint8_t *mac, const pad_packet_state_t *pad, int64_t now_us)
{
    pad_rx_candidate_t *c = candidate_for(core, mac, now_us);
    if (now_us - c->last_us >= PAD_RX_RESYNC_US) {
        c->armed = false;                      /* Silent too long: A must be seen released again. */
    }
    c->last_us = now_us;
    if (!(pad->buttons & PAD_RX_BUTTON_A)) {
        c->armed = true;
        return false;
    }
    int free_index = -1;
    for (int i = 0; i < PAD_RX_MAX_SLOTS && free_index < 0; ++i) {
        free_index = core->slot[i].bound ? -1 : i;
    }
    if (!c->armed || free_index < 0) {
        return false;                          /* A held from the start, or the game is full. */
    }
    memset(c, 0, sizeof(*c));
    pad_rx_core_slot_t *s = &core->slot[free_index];
    *s = (pad_rx_core_slot_t) {
        .bound = true,
        .sequence = pad->sequence,
        .last_us = now_us,
        .x = pad->x,
        .y = pad->y,
        .buttons = pad->buttons,
        .consumed = PAD_RX_BUTTON_A,           /* The join press does not also start a run. */
        .select_since_us = now_us,
    };
    memcpy(s->mac, mac, PAD_RX_MAC_LEN);
    return true;
}

void pad_rx_core_init(pad_rx_core_t *core)
{
    if (core) {
        memset(core, 0, sizeof(*core));
    }
}

bool pad_rx_core_receive(pad_rx_core_t *core, const uint8_t mac[PAD_RX_MAC_LEN],
                         const uint8_t *data, size_t length, int64_t now_us)
{
    pad_packet_state_t pad;
    if (!core || !mac || !data || pad_packet_decode(data, length, &pad) != PAD_PACKET_OK) {
        return false;
    }
    expire_reservations(core, now_us);
    const int index = find_slot(core, mac);
    if (index < 0) {
        return core->join_open && offer_join(core, mac, &pad, now_us);
    }
    const pad_rx_core_slot_t *s = &core->slot[index];
    if (now_us - s->last_us < PAD_RX_RESYNC_US && (int16_t)(pad.sequence - s->sequence) <= 0) {
        return false;                          /* Duplicate or late packet (wrap-safe). */
    }
    update_slot(core, index, &pad, now_us);
    return true;
}

void pad_rx_core_set_join_open(pad_rx_core_t *core, bool open, int64_t now_us)
{
    if (!core || core->join_open == open) {
        return;
    }
    core->join_open = open;
    core->join_opened_us = now_us;
    /* Each opening starts clean: a controller must show A released again. */
    memset(core->candidate, 0, sizeof(core->candidate));
    expire_reservations(core, now_us);
}

void pad_rx_core_read(pad_rx_core_t *core, int64_t now_us, pad_rx_slot_t out[PAD_RX_MAX_SLOTS])
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(out[0]) * PAD_RX_MAX_SLOTS);
    if (!core) {
        return;
    }
    expire_reservations(core, now_us);
    for (int i = 0; i < PAD_RX_MAX_SLOTS; ++i) {
        pad_rx_core_slot_t *s = &core->slot[i];
        if (!s->bound) {
            continue;
        }
        out[i].player = (uint8_t)(i + 1);
        if (now_us - s->last_us < PAD_RX_CONNECTED_US) {
            out[i].status = PAD_RX_SLOT_CONNECTED;
            out[i].x = s->x;
            out[i].y = s->y;
            out[i].buttons = (uint16_t)(s->buttons & ~s->consumed);
            out[i].pressed = s->pressed;
        } else {
            out[i].status = PAD_RX_SLOT_RESERVED;
        }
        s->pressed = 0;
    }
}

void pad_rx_core_clear_presses(pad_rx_core_t *core)
{
    for (int i = 0; core && i < PAD_RX_MAX_SLOTS; ++i) {
        core->slot[i].pressed = 0;
    }
}

uint8_t pad_rx_core_player_of(const pad_rx_core_t *core, const uint8_t mac[PAD_RX_MAC_LEN])
{
    const int index = core && mac ? find_slot(core, mac) : -1;
    return (uint8_t)(index + 1);
}
