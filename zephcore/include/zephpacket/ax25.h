/* SPDX-License-Identifier: MIT */

#ifndef ZEPHPACKET_AX25_H
#define ZEPHPACKET_AX25_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    AX25_CALLSIGN_SIZE = 6,
    AX25_MAX_VIA = 6,
    AX25_MAX_ADDRESSES = 2 + AX25_MAX_VIA,
    AX25_MIN_FRAME_SIZE = 17,
    AX25_MAX_FRAME_SIZE = 255,
#ifdef CONFIG_ZEPHCORE_HYBRID_REPEATER
    AX25_LINK_CONTEXTS = 4,
    AX25_DIGI_CONTEXTS = 4,
#else
    AX25_LINK_CONTEXTS = 8,
    AX25_DIGI_CONTEXTS = 8,
#endif
    AX25_DIGI_SEGMENTS = 2 * AX25_DIGI_CONTEXTS,
    AX25_DIGI_REPLY_BASE = AX25_LINK_CONTEXTS + AX25_DIGI_SEGMENTS,
    AX25_DIGI_REFUSAL_SLOT = AX25_DIGI_REPLY_BASE + AX25_DIGI_SEGMENTS,
    AX25_TX_CONTEXTS = AX25_DIGI_REFUSAL_SLOT + 1,
};

typedef enum {
    AX25_OK = 0,
    AX25_INVALID_ARGUMENT,
    AX25_TRUNCATED,
    AX25_FRAME_TOO_LARGE,
    AX25_BAD_FCS,
    AX25_BAD_ADDRESS,
    AX25_TOO_MANY_ADDRESSES,
    AX25_UNSUPPORTED_CONTROL,
    AX25_BAD_CONTROL,
    AX25_BAD_PID,
    AX25_UNEXPECTED_INFORMATION,
    AX25_BUFFER_TOO_SMALL,
} ax25_result;

typedef struct {
    char callsign[AX25_CALLSIGN_SIZE]; /* Unpadded bytes, no terminator required. */
    uint8_t callsign_length;
    uint8_t ssid;
    bool address_flag; /* C on destination/source, H on Via addresses. */
} ax25_address;

typedef enum {
    AX25_I,
    AX25_RR,
    AX25_RNR,
    AX25_REJ,
    AX25_UI,
    AX25_SABM,
    AX25_DISC,
    AX25_DM,
    AX25_UA,
    AX25_TEST,
    AX25_SREJ,
    AX25_SABME,
    AX25_FRMR,
    AX25_XID,
} ax25_frame_type;

typedef struct {
    ax25_frame_type type;
    uint8_t send_sequence;     /* N(S), zero in S and U frames. */
    uint8_t receive_sequence;  /* N(R), zero in U frames. */
    bool poll_final;
} ax25_control;

typedef struct {
    ax25_address addresses[AX25_MAX_ADDRESSES]; /* Destination, source, then Via. */
    uint8_t address_count;
    ax25_control control;
    uint8_t pid[2];
    uint8_t pid_length; /* Zero for frames without PID, two for the 0xff escape. */
    const uint8_t *information;
    size_t information_length;
} ax25_frame;

/* CRC-16/IBM-SDLC. data may be null only when length is zero. */
uint16_t ax25_fcs(const uint8_t *data, size_t length);

/*
 * Decode an entire frame including the low-byte-first FCS. On success
 * information points into data, which the caller must keep alive. An empty
 * information field is represented by a null pointer. On failure frame is
 * unchanged. The frame object must not overlap data.
 */
ax25_result ax25_decode(const uint8_t *data, size_t length, ax25_frame *frame);

/* Decode modulo-128 I/S framing for transparent transport. U framing is unchanged. */
ax25_result ax25_decode_extended(const uint8_t *data, size_t length, ax25_frame *frame);

/* Test the full address chain independently of the trailing FCS. */
bool ax25_has_valid_addresses(const uint8_t *data, size_t length);

/*
 * Encode an entire frame including the FCS. output and written are unchanged
 * on failure. The information bytes may overlap output, including for
 * in-place re-encoding. The frame and written objects must be separate from
 * output.
 */
ax25_result ax25_encode(const ax25_frame *frame, uint8_t *output, size_t capacity,
                        size_t *written);

#ifdef __cplusplus
}
#endif

#endif
