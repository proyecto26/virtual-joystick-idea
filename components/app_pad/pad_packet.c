// SPDX-License-Identifier: MIT
/* Encoder/decoder for the versioned 16-byte controller packet. Fields are
 * written byte by byte in little-endian order, so the result does not depend
 * on the host's endianness or struct packing. */
#include "include/pad_packet.h"

#define OFFSET_FLAGS    3
#define OFFSET_SEQUENCE 4
#define OFFSET_X        6
#define OFFSET_Y        8
#define OFFSET_BUTTONS  10
#define OFFSET_HAT      12
#define OFFSET_CRC      14
#define HAT_MAX         8
#define AXIS_MIN        (-32767)

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

uint16_t pad_packet_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;
    for (size_t i = 0; data && i < length; ++i) {
        crc ^= (uint16_t)(data[i] << 8);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

pad_packet_result_t pad_packet_encode(const pad_packet_state_t *state, uint8_t *out, size_t capacity)
{
    if (!state || !out || capacity < PAD_PACKET_SIZE) {
        return PAD_PACKET_ERR_ARGUMENT;
    }
    if (state->hat > HAT_MAX || state->x < AXIS_MIN || state->y < AXIS_MIN) {
        return PAD_PACKET_ERR_FIELD;
    }
    out[0] = PAD_PACKET_MAGIC_0;
    out[1] = PAD_PACKET_MAGIC_1;
    out[2] = PAD_PACKET_VERSION;
    out[OFFSET_FLAGS] = state->flags;
    put_u16(&out[OFFSET_SEQUENCE], state->sequence);
    put_u16(&out[OFFSET_X], (uint16_t)state->x);
    put_u16(&out[OFFSET_Y], (uint16_t)state->y);
    put_u16(&out[OFFSET_BUTTONS], state->buttons);
    out[OFFSET_HAT] = state->hat;
    out[OFFSET_HAT + 1] = 0;   /* Reserved. */
    put_u16(&out[OFFSET_CRC], pad_packet_crc16(out, OFFSET_CRC));
    return PAD_PACKET_OK;
}

pad_packet_result_t pad_packet_decode(const uint8_t *data, size_t length, pad_packet_state_t *out)
{
    if (!data || !out) {
        return PAD_PACKET_ERR_ARGUMENT;
    }
    if (length < PAD_PACKET_SIZE) {
        return PAD_PACKET_ERR_SIZE;
    }
    if (data[0] != PAD_PACKET_MAGIC_0 || data[1] != PAD_PACKET_MAGIC_1) {
        return PAD_PACKET_ERR_MAGIC;
    }
    if (data[2] != PAD_PACKET_VERSION) {
        return PAD_PACKET_ERR_VERSION;
    }
    if (get_u16(&data[OFFSET_CRC]) != pad_packet_crc16(data, OFFSET_CRC)) {
        return PAD_PACKET_ERR_CRC;
    }
    const pad_packet_state_t parsed = {
        .flags = data[OFFSET_FLAGS],
        .sequence = get_u16(&data[OFFSET_SEQUENCE]),
        .x = (int16_t)get_u16(&data[OFFSET_X]),
        .y = (int16_t)get_u16(&data[OFFSET_Y]),
        .buttons = get_u16(&data[OFFSET_BUTTONS]),
        .hat = data[OFFSET_HAT],
    };
    if (parsed.hat > HAT_MAX || parsed.x < AXIS_MIN || parsed.y < AXIS_MIN) {
        return PAD_PACKET_ERR_FIELD;
    }
    *out = parsed;
    return PAD_PACKET_OK;
}
