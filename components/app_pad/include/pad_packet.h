// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Virtual Joystick wire packet, version 1. Byte layout: README.md#packet-protocol
 * at the repository root. */
#define PAD_PACKET_SIZE     16
#define PAD_PACKET_MAGIC_0  0x56   /* 'V' */
#define PAD_PACKET_MAGIC_1  0x4A   /* 'J' */
#define PAD_PACKET_VERSION  1

#define PAD_PACKET_FLAG_DPAD    0x01U   /**< Axes come from the d-pad (digital). */
#define PAD_PACKET_FLAG_ACTIVE  0x02U   /**< A finger is on the stick or d-pad. */

typedef struct {
    uint8_t flags;       /**< PAD_PACKET_FLAG_* bits; others are 0. */
    uint16_t sequence;   /**< Increments per packet, wraps modulo 2^16. */
    int16_t x;           /**< -32767..32767, right positive. */
    int16_t y;           /**< -32767..32767, up positive. */
    uint16_t buttons;    /**< Bit 0 A, 1 B, 2 X, 3 Y, 4 SELECT, 5 START. */
    uint8_t hat;         /**< 0 centered, 1..8 = N, NE, E, SE, S, SW, W, NW. */
} pad_packet_state_t;

typedef enum {
    PAD_PACKET_OK = 0,
    PAD_PACKET_ERR_ARGUMENT,   /**< NULL pointer or output too small. */
    PAD_PACKET_ERR_SIZE,       /**< Fewer than PAD_PACKET_SIZE bytes. */
    PAD_PACKET_ERR_MAGIC,
    PAD_PACKET_ERR_VERSION,
    PAD_PACKET_ERR_CRC,
    PAD_PACKET_ERR_FIELD,      /**< A field is out of its documented range. */
} pad_packet_result_t;

/** Write exactly PAD_PACKET_SIZE bytes; capacity must be at least that. */
pad_packet_result_t pad_packet_encode(const pad_packet_state_t *state, uint8_t *out, size_t capacity);

/** Validate and parse a received packet; *out is written only on PAD_PACKET_OK. */
pad_packet_result_t pad_packet_decode(const uint8_t *data, size_t length, pad_packet_state_t *out);

/** CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final XOR). */
uint16_t pad_packet_crc16(const uint8_t *data, size_t length);

#ifdef __cplusplus
}
#endif
