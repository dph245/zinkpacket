/* SPDX-License-Identifier: MIT */

#include "zephpacket/ax25.h"

#include <string.h>

enum {
    ADDRESS_SIZE = 7,
    FCS_SIZE = 2,
    ADDRESS_END = 0x01,
    ADDRESS_RESERVED = 0x60,
    ADDRESS_FLAG = 0x80,
    POLL_FINAL = 0x10,
    PID_ESCAPE = 0xff,
};

static bool valid_callsign_character(uint8_t character)
{
    return (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9');
}

static bool decode_address(const uint8_t *bytes, ax25_address *address)
{
    const uint8_t flags = bytes[AX25_CALLSIGN_SIZE];
    if ((flags & ADDRESS_RESERVED) != ADDRESS_RESERVED) {
        return false;
    }

    bool padding = false;
    for (size_t i = 0; i < AX25_CALLSIGN_SIZE; ++i) {
        const uint8_t character = bytes[i] >> 1;
        if (bytes[i] & ADDRESS_END) {
            return false;
        }
        if (character == ' ') {
            padding = true;
        } else {
            if (padding || !valid_callsign_character(character)) {
                return false;
            }
            address->callsign[address->callsign_length++] = (char)character;
        }
    }

    address->ssid = (flags >> 1) & 0x0f;
    address->address_flag = (flags & ADDRESS_FLAG) != 0;
    return address->callsign_length != 0;
}

static ax25_result decode_addresses(const uint8_t *data, size_t body_length,
                                    ax25_frame *frame, size_t *offset)
{
    bool last;
    do {
        if (frame->address_count == AX25_MAX_ADDRESSES) {
            return AX25_TOO_MANY_ADDRESSES;
        }
        if (body_length - *offset < ADDRESS_SIZE) {
            return AX25_TRUNCATED;
        }
        last = (data[*offset + ADDRESS_SIZE - 1] & ADDRESS_END) != 0;
        if ((frame->address_count == 0 && last) ||
            !decode_address(data + *offset, &frame->addresses[frame->address_count])) {
            return AX25_BAD_ADDRESS;
        }
        ++frame->address_count;
        *offset += ADDRESS_SIZE;
    } while (!last);
    return AX25_OK;
}

bool ax25_has_valid_addresses(const uint8_t *data, size_t length)
{
    if (data == NULL || length < AX25_MIN_FRAME_SIZE || length > AX25_MAX_FRAME_SIZE) {
        return false;
    }

    ax25_frame frame = {0};
    size_t offset = 0;
    const size_t body_length = length - FCS_SIZE;
    return decode_addresses(data, body_length, &frame, &offset) == AX25_OK &&
           offset < body_length;
}

static bool valid_address(const ax25_address *address)
{
    if (address->callsign_length == 0 || address->callsign_length > AX25_CALLSIGN_SIZE ||
        address->ssid > 15) {
        return false;
    }

    for (size_t i = 0; i < address->callsign_length; ++i) {
        if (!valid_callsign_character((uint8_t)address->callsign[i])) {
            return false;
        }
    }
    return true;
}

static void encode_address(const ax25_address *address, bool last, uint8_t *bytes)
{
    for (size_t i = 0; i < AX25_CALLSIGN_SIZE; ++i) {
        const uint8_t character = i < address->callsign_length
                                      ? (uint8_t)address->callsign[i]
                                      : (uint8_t)' ';
        bytes[i] = (uint8_t)(character << 1);
    }
    bytes[AX25_CALLSIGN_SIZE] = (uint8_t)(ADDRESS_RESERVED | (address->ssid << 1) |
                                        (address->address_flag ? ADDRESS_FLAG : 0) |
                                        (last ? ADDRESS_END : 0));
}

uint16_t ax25_fcs(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const bool low_bit = (crc & 1u) != 0;
            crc >>= 1;
            if (low_bit) {
                crc ^= 0x8408;
            }
        }
    }
    return (uint16_t)(crc ^ 0xffffu);
}

/*
 * Control octets with P/F cleared. For S frames only the low nibble
 * determines the type. Only I and UI carry a PID.
 */
static const struct {
    ax25_frame_type type;
    uint8_t code;
} control_codes[] = {
    {AX25_RR,   0x01},
    {AX25_RNR,  0x05},
    {AX25_REJ,  0x09},
    {AX25_SREJ, 0x0d},
    {AX25_UI,   0x03},
    {AX25_SABM, 0x2f},
    {AX25_SABME,0x6f},
    {AX25_DISC, 0x43},
    {AX25_DM,   0x0f},
    {AX25_UA,   0x63},
    {AX25_TEST, 0xe3},
    {AX25_FRMR, 0x87},
    {AX25_XID,  0xaf},
};

static bool has_pid(ax25_frame_type type)
{
    return type == AX25_I || type == AX25_UI;
}

static bool decode_control(uint8_t byte, ax25_control *control)
{
    control->poll_final = (byte & POLL_FINAL) != 0;
    if ((byte & 1u) == 0) {
        control->type = AX25_I;
        control->send_sequence = (byte >> 1) & 7u;
        control->receive_sequence = byte >> 5;
        return true;
    }

    const bool supervisory = (byte & 3u) == 1;
    const uint8_t code = (uint8_t)(byte & (supervisory ? 0x0fu : 0xefu));
    for (size_t i = 0; i < sizeof(control_codes) / sizeof(control_codes[0]); ++i) {
        if (control_codes[i].code == code) {
            control->type = control_codes[i].type;
            control->receive_sequence = supervisory ? byte >> 5 : 0;
            return true;
        }
    }
    return false;
}

static ax25_result encode_control(const ax25_control *control, uint8_t *byte)
{
    if (control->send_sequence > 7 || control->receive_sequence > 7) {
        return AX25_BAD_CONTROL;
    }

    const uint8_t poll_final = control->poll_final ? POLL_FINAL : 0;
    if (control->type == AX25_I) {
        *byte = (uint8_t)(poll_final | (control->send_sequence << 1) |
                          (control->receive_sequence << 5));
        return AX25_OK;
    }

    for (size_t i = 0; i < sizeof(control_codes) / sizeof(control_codes[0]); ++i) {
        if (control_codes[i].type == control->type) {
            const uint8_t code = control_codes[i].code;
            const bool supervisory = (code & 3u) == 1;
            if (control->send_sequence != 0 || (!supervisory && control->receive_sequence != 0)) {
                return AX25_BAD_CONTROL;
            }
            *byte = (uint8_t)(poll_final | code | (control->receive_sequence << 5));
            return AX25_OK;
        }
    }
    return AX25_UNSUPPORTED_CONTROL;
}

static bool valid_information(ax25_frame_type type, size_t length)
{
    switch (type) {
    case AX25_I:
    case AX25_UI:
    case AX25_TEST:
        return true;
    case AX25_FRMR:
        return length == 3 || length == 5;
    case AX25_XID:
        return length >= 4;
    default:
        return length == 0;
    }
}

static ax25_result decode_frame(const uint8_t *data, size_t length, ax25_frame *frame, bool extended)
{
    if (data == NULL || frame == NULL) {
        return AX25_INVALID_ARGUMENT;
    }
    if (length < AX25_MIN_FRAME_SIZE) {
        return AX25_TRUNCATED;
    }
    if (length > AX25_MAX_FRAME_SIZE) {
        return AX25_FRAME_TOO_LARGE;
    }

    const size_t body_length = length - FCS_SIZE;
    const uint16_t fcs = (uint16_t)(data[body_length] |
                                  ((uint16_t)data[body_length + 1] << 8));
    if (ax25_fcs(data, body_length) != fcs) {
        return AX25_BAD_FCS;
    }

    ax25_frame decoded = {0};
    size_t offset = 0;
    const ax25_result result = decode_addresses(data, body_length, &decoded, &offset);
    if (result != AX25_OK) {
        return result;
    }

    if (offset == body_length) {
        return AX25_TRUNCATED;
    }
    const uint8_t control = data[offset++];
    if (!decode_control(control, &decoded.control)) {
        return AX25_UNSUPPORTED_CONTROL;
    }
    if (extended && (control & 3u) != 3u) {
        const bool information = decoded.control.type == AX25_I;
        if (!information && (control & 0xf0u) != 0) {
            return AX25_BAD_CONTROL;
        }
        if (offset == body_length) {
            return AX25_TRUNCATED;
        }
        const uint8_t sequence = data[offset++];
        decoded.control.poll_final = (sequence & 1u) != 0;
        decoded.control.send_sequence = information ? control >> 1 : 0;
        decoded.control.receive_sequence = sequence >> 1;
    }

    if (has_pid(decoded.control.type)) {
        if (offset == body_length) {
            return AX25_TRUNCATED;
        }
        decoded.pid[0] = data[offset++];
        decoded.pid_length = 1;
        if (decoded.pid[0] == PID_ESCAPE) {
            if (offset == body_length) {
                return AX25_TRUNCATED;
            }
            decoded.pid[1] = data[offset++];
            decoded.pid_length = 2;
        }
    }

    decoded.information_length = body_length - offset;
    if (!valid_information(decoded.control.type, decoded.information_length)) {
        return AX25_UNEXPECTED_INFORMATION;
    }
    if (decoded.information_length) {
        decoded.information = data + offset;
    }

    *frame = decoded;
    return AX25_OK;
}

ax25_result ax25_decode(const uint8_t *data, size_t length, ax25_frame *frame)
{
    return decode_frame(data, length, frame, false);
}

ax25_result ax25_decode_extended(const uint8_t *data, size_t length, ax25_frame *frame)
{
    return decode_frame(data, length, frame, true);
}

ax25_result ax25_encode(const ax25_frame *frame, uint8_t *output, size_t capacity,
                        size_t *written)
{
    if (frame == NULL || output == NULL || written == NULL ||
        (frame->information_length != 0 && frame->information == NULL)) {
        return AX25_INVALID_ARGUMENT;
    }
    if (frame->address_count < 2) {
        return AX25_BAD_ADDRESS;
    }
    if (frame->address_count > AX25_MAX_ADDRESSES) {
        return AX25_TOO_MANY_ADDRESSES;
    }
    for (size_t i = 0; i < frame->address_count; ++i) {
        if (!valid_address(&frame->addresses[i])) {
            return AX25_BAD_ADDRESS;
        }
    }

    uint8_t control;
    const ax25_result control_result = encode_control(&frame->control, &control);
    if (control_result != AX25_OK) {
        return control_result;
    }
    const uint8_t pid_length = has_pid(frame->control.type)
                                   ? (frame->pid[0] == PID_ESCAPE ? 2 : 1)
                                   : 0;
    if (frame->pid_length != pid_length) {
        return AX25_BAD_PID;
    }
    if (!valid_information(frame->control.type, frame->information_length)) {
        return AX25_UNEXPECTED_INFORMATION;
    }

    const size_t header_length = (size_t)frame->address_count * ADDRESS_SIZE + 1u + pid_length;
    if (frame->information_length > AX25_MAX_FRAME_SIZE - FCS_SIZE - header_length) {
        return AX25_FRAME_TOO_LARGE;
    }
    const size_t body_length = header_length + frame->information_length;
    if (capacity < body_length + FCS_SIZE) {
        return AX25_BUFFER_TOO_SMALL;
    }

    if (frame->information_length != 0) {
        memmove(output + header_length, frame->information, frame->information_length);
    }
    size_t offset = 0;
    for (size_t i = 0; i < frame->address_count; ++i) {
        encode_address(&frame->addresses[i], i + 1 == frame->address_count, output + offset);
        offset += ADDRESS_SIZE;
    }
    output[offset++] = control;
    memcpy(output + offset, frame->pid, pid_length);

    const uint16_t fcs = ax25_fcs(output, body_length);
    output[body_length] = (uint8_t)fcs;
    output[body_length + 1] = (uint8_t)(fcs >> 8);
    *written = body_length + FCS_SIZE;
    return AX25_OK;
}
