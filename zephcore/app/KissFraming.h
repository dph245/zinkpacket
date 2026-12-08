/* SPDX-License-Identifier: MIT */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define KISS_FEND  0xC0
#define KISS_FESC  0xDB
#define KISS_TFEND 0xDC
#define KISS_TFESC 0xDD

inline uint16_t kissAppendEscapedByte(uint8_t* dest, uint16_t idx, uint16_t max_len, uint8_t b) {
  if (b == KISS_FEND || b == KISS_FESC) {
    if (idx + 2 > max_len) {
      return 0;
    }
    dest[idx++] = KISS_FESC;
    dest[idx++] = (b == KISS_FEND) ? KISS_TFEND : KISS_TFESC;
    return idx;
  }
  if (idx + 1 > max_len) {
    return 0;
  }
  dest[idx++] = b;
  return idx;
}

inline uint16_t kissEncodeFrame(uint8_t type, const uint8_t* data, uint16_t len, uint8_t* dest, uint16_t max_len) {
  if (max_len < 2) {
    return 0;
  }

  uint16_t idx = 0;
  dest[idx++] = KISS_FEND;

  idx = kissAppendEscapedByte(dest, idx, max_len, type);
  if (idx == 0) {
    return 0;
  }

  for (uint16_t i = 0; i < len; i++) {
    idx = kissAppendEscapedByte(dest, idx, max_len, data[i]);
    if (idx == 0) {
      return 0;
    }
  }

  if (idx + 1 > max_len) {
    return 0;
  }
  dest[idx++] = KISS_FEND;
  return idx;
}

/* A bad escape or overflow discards the frame up to the next delimiter. */
template<size_t Capacity>
class KissDecoder {
public:
  void reset() {
    state = State::Wait;
    length = 0;
  }

  size_t push(uint8_t byte) {
    if (byte == KISS_FEND) {
      size_t complete = state == State::Data ? length : 0;
      state = State::Data;
      length = 0;
      return complete;
    }
    if (state == State::Wait) return 0;
    if (state == State::Escape) {
      if (byte == KISS_TFEND) {
        byte = KISS_FEND;
      } else if (byte == KISS_TFESC) {
        byte = KISS_FESC;
      } else {
        state = State::Wait;
        return 0;
      }
      state = State::Data;
    } else if (byte == KISS_FESC) {
      state = State::Escape;
      return 0;
    }
    if (length == Capacity) {
      state = State::Wait;
      return 0;
    }
    buffer[length++] = byte;
    return 0;
  }

  // A complete frame remains readable until the next byte is pushed.
  const uint8_t* data() const { return buffer; }

private:
  enum class State { Wait, Data, Escape };
  State state = State::Wait;
  size_t length = 0;
  uint8_t buffer[Capacity];
};
