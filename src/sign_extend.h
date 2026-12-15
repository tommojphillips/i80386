/* sign_extend.h
 * Copyright (C) 2025 Thomas J. Armytage
 * https://github.com/tommojphillips/
 *
 * Sign extend helpers
 */

#ifndef SIGN_EXTEND_H
#define SIGN_EXTEND_H

#include <stdint.h>

static uint16_t sign_extend8_16(uint8_t value) {
    uint16_t s = value;
    if (value & 0x80) {
        s |= 0xFF00;
    }
    return s;
}
static uint32_t sign_extend8_32(uint8_t value) {
    uint32_t s = value;
    if (value & 0x80) {
        s |= 0xFFFFFF00;
    }
    return s;
}
static uint32_t sign_extend16_32(uint16_t value) {
    uint32_t s = value;
    if (value & 0x8000) {
        s |= 0xFFFF0000;
    }
    return s;
}

#endif
