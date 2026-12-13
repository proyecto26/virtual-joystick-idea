// SPDX-License-Identifier: MIT
/* Host simulator stand-in for the receiver. There is no radio: when the
 * environment variable PAD_RX_SCRIPT names a packet script, its packets are fed
 * to the same core the firmware uses, on a frame clock this file advances
 * itself (one frame per pad_rx_read_slots call, so it keeps counting while the
 * game is paused). Without a script an enabled receiver waits forever.
 * The channel setting is only stored: every scripted packet is heard, as if
 * all its controllers used the receiver's channel.
 * Script format: README.md#packet-script. A malformed script or a failed slot
 * assertion prints the line and exits with status 1, so replays fail loudly. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app_pad/include/pad_packet.h"
#include "include/pad_rx.h"
#include "private/pad_rx_core.h"

#define SCRIPT_ENV       "PAD_RX_SCRIPT"
#define DEFAULT_HZ       30
#define LINE_MAX_CHARS   256
#define NO_CHECK         (-1)
#define MAX_CHANNEL      13

typedef struct {
    uint32_t frame;
    uint8_t mac[PAD_RX_MAC_LEN];
    uint8_t packet[PAD_PACKET_SIZE];
    int expect_player;      /* NO_CHECK, or 0..PAD_RX_MAX_SLOTS after this packet. */
    unsigned line;
} script_entry_t;

static struct {
    bool loaded;
    bool enabled;
    pad_rx_core_t core;
    uint32_t frame;         /* Frames read since the first enable. */
    uint32_t hz;
    uint8_t channel;
    const char *path;
    script_entry_t *entries;
    size_t count, next;
} s_host = {.channel = PAD_RX_DEFAULT_CHANNEL};

static void fail(unsigned line, const char *why)
{
    fprintf(stderr, "pad_rx script %s:%u: %s\n", s_host.path, line, why);
    exit(EXIT_FAILURE);
}

static int64_t frame_us(uint32_t frame)
{
    return s_host.hz ? (int64_t)frame * 1000000LL / (int64_t)s_host.hz : 0;
}

static long parse_number(const char *token, long lo, long hi, unsigned line)
{
    char *end = NULL;
    const long value = token ? strtol(token, &end, 0) : 0;
    if (!token || *end != '\0' || value < lo || value > hi) {
        fail(line, "number missing or out of range");
    }
    return value;
}

static void parse_mac(const char *token, uint8_t mac[PAD_RX_MAC_LEN], unsigned line)
{
    unsigned b[PAD_RX_MAC_LEN];
    char extra;
    if (!token || sscanf(token, "%2x:%2x:%2x:%2x:%2x:%2x%c", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &extra) != 6) {
        fail(line, "MAC must look like 02:00:00:00:00:01");
    }
    for (int i = 0; i < PAD_RX_MAC_LEN; ++i) {
        mac[i] = (uint8_t)b[i];
    }
}

static void parse_line(char *text, unsigned line)
{
    char *hash = strchr(text, '#');
    if (hash) {
        *hash = '\0';
    }
    char *field[9] = {0};
    int count = 0;
    for (char *token = strtok(text, " \t\r\n"); token; token = strtok(NULL, " \t\r\n")) {
        if (count == 9) {
            fail(line, "too many fields");
        }
        field[count++] = token;
    }
    if (count == 0) {
        return;
    }
    if (strcmp(field[0], "hz") == 0) {
        if (count != 2 || s_host.count) {
            fail(line, "hz takes one value and must come before the packets");
        }
        s_host.hz = (uint32_t)parse_number(field[1], 1, 1000, line);
        return;
    }
    if (count < 7) {
        fail(line, "expected: frame mac sequence flags x y buttons [player]");
    }
    script_entry_t entry = {.line = line, .expect_player = NO_CHECK};
    entry.frame = (uint32_t)parse_number(field[0], 0, 0x7FFFFFFFL, line);
    if (s_host.count && entry.frame < s_host.entries[s_host.count - 1].frame) {
        fail(line, "frames must not go backwards");
    }
    parse_mac(field[1], entry.mac, line);
    const pad_packet_state_t state = {
        .sequence = (uint16_t)parse_number(field[2], 0, 0xFFFF, line),
        .flags = (uint8_t)parse_number(field[3], 0, 0xFF, line),
        .x = (int16_t)parse_number(field[4], -32767, 32767, line),
        .y = (int16_t)parse_number(field[5], -32767, 32767, line),
        .buttons = (uint16_t)parse_number(field[6], 0, 0xFFFF, line),
    };
    if (count == 8 && strcmp(field[7], "-") != 0) {
        entry.expect_player = (int)parse_number(field[7], 0, PAD_RX_MAX_SLOTS, line);
    }
    if (count > 8) {
        fail(line, "too many fields");
    }
    (void)pad_packet_encode(&state, entry.packet, sizeof(entry.packet));
    script_entry_t *grown = realloc(s_host.entries, (s_host.count + 1) * sizeof(*grown));
    if (!grown) {
        fail(line, "out of memory");
    }
    s_host.entries = grown;
    s_host.entries[s_host.count++] = entry;
}

static void load_script(void)
{
    s_host.loaded = true;
    s_host.hz = DEFAULT_HZ;
    s_host.path = getenv(SCRIPT_ENV);
    if (!s_host.path || !*s_host.path) {
        return;
    }
    FILE *file = fopen(s_host.path, "r");
    if (!file) {
        fail(0, "cannot open");
    }
    char text[LINE_MAX_CHARS];
    unsigned line = 0;
    while (fgets(text, sizeof(text), file)) {
        ++line;
        if (!strchr(text, '\n') && !feof(file)) {
            fail(line, "line too long");
        }
        parse_line(text, line);
    }
    fclose(file);
}

/* Feed every packet scheduled up to the current frame, checking assertions. */
static void deliver(void)
{
    for (; s_host.next < s_host.count && s_host.entries[s_host.next].frame <= s_host.frame; ++s_host.next) {
        const script_entry_t *e = &s_host.entries[s_host.next];
        if (s_host.enabled) {
            (void)pad_rx_core_receive(&s_host.core, e->mac, e->packet, sizeof(e->packet), frame_us(s_host.frame));
        }
        if (e->expect_player != NO_CHECK) {
            const int player = pad_rx_core_player_of(&s_host.core, e->mac);
            if (player != e->expect_player) {
                char why[64];
                snprintf(why, sizeof(why), "expected player %d, got %d", e->expect_player, player);
                fail(e->line, why);
            }
        }
    }
}

void pad_rx_set_enabled(bool enabled)
{
    if (enabled && !s_host.loaded) {
        load_script();
    }
    s_host.enabled = enabled;
    if (!enabled) {
        pad_rx_core_clear_presses(&s_host.core);
    }
}

void pad_rx_set_channel(uint8_t channel)
{
    if (channel >= 1 && channel <= MAX_CHANNEL) {
        s_host.channel = channel;
    }
}

uint8_t pad_rx_channel(void)
{
    return s_host.channel;
}

void pad_rx_set_join_open(bool open)
{
    pad_rx_core_set_join_open(&s_host.core, open, frame_us(s_host.frame));
}

pad_rx_radio_t pad_rx_read_slots(pad_rx_slot_t out[PAD_RX_MAX_SLOTS])
{
    if (!s_host.loaded) {
        pad_rx_core_read(&s_host.core, 0, out);
        return PAD_RX_OFF;                     /* Never enabled: the clock has not started. */
    }
    deliver();
    pad_rx_core_read(&s_host.core, frame_us(s_host.frame), out);
    ++s_host.frame;
    return s_host.enabled ? PAD_RX_WAITING : PAD_RX_OFF;
}
