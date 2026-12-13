// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Multi-slot receiver for Virtual Joystick packets (v1). Process-wide
 * singleton: call from the game loop only. Rules and contracts: ../README.md. */
#define PAD_RX_MAX_SLOTS  2
/** Wi-Fi channel the receiver listens on until pad_rx_set_channel() changes it. */
#define PAD_RX_DEFAULT_CHANNEL  1

/** Radio state, the same for every slot. */
typedef enum {
    PAD_RX_OFF = 0,       /**< Not enabled. */
    PAD_RX_STARTING,      /**< Radio start requested, not ready yet. */
    PAD_RX_WAITING,       /**< Listening; slots report what is heard. */
    PAD_RX_NO_RADIO,      /**< The radio failed to start. */
} pad_rx_radio_t;

typedef enum {
    PAD_RX_SLOT_EMPTY = 0,    /**< No controller holds this slot. */
    PAD_RX_SLOT_CONNECTED,    /**< Its controller's packets are arriving. */
    PAD_RX_SLOT_RESERVED,     /**< Its controller is silent; the slot waits for it. */
} pad_rx_slot_status_t;

typedef struct {
    pad_rx_slot_status_t status;
    uint8_t player;       /**< 1 for P1, 2 for P2; 0 when empty. Index i is player i + 1. */
    int16_t x;            /**< -32767..32767, right positive; 0 unless CONNECTED. */
    int16_t y;            /**< -32767..32767, up positive; 0 unless CONNECTED. */
    uint16_t buttons;     /**< Held: bit 0 A, 1 B, 2 X, 3 Y, 4 SELECT, 5 START. */
    uint16_t pressed;     /**< Buttons that went down since the previous read. */
} pad_rx_slot_t;

#define PAD_RX_BUTTON_A       0x0001U
#define PAD_RX_BUTTON_B       0x0002U
#define PAD_RX_BUTTON_X       0x0004U
#define PAD_RX_BUTTON_Y       0x0008U
#define PAD_RX_BUTTON_SELECT  0x0010U
#define PAD_RX_BUTTON_START   0x0020U

/** Start (once) or stop listening. Starting never blocks: the radio comes up
 * in a background task. Stopping only ignores packets; the radio stays up. */
void pad_rx_set_enabled(bool enabled);
/** Open joining on the title screen, the pause menu and the game over card;
 * close it during play. Closed: unknown controllers are ignored. */
void pad_rx_set_join_open(bool open);
/** Listen on Wi-Fi channel 1..13 (the controller's CH setting); other values
 * are ignored. Takes effect at once if the radio is up, otherwise when it
 * starts. Kept until reboot. Slots follow the usual silence rules. */
void pad_rx_set_channel(uint8_t channel);
/** The channel set with pad_rx_set_channel(), PAD_RX_DEFAULT_CHANNEL by default. */
uint8_t pad_rx_channel(void);
/** Fill out[0] (P1) .. out[PAD_RX_MAX_SLOTS - 1] (P2) and return the radio
 * state. Call once per tick: reading clears `pressed`, so each press is
 * reported exactly once. */
pad_rx_radio_t pad_rx_read_slots(pad_rx_slot_t out[PAD_RX_MAX_SLOTS]);

#ifdef __cplusplus
}
#endif
