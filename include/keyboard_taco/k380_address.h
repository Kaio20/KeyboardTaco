/* SPDX-License-Identifier: 0BSD */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define K380_ADDRESS_FILE "/switch/KeyboardTaco/address.txt"
#define K380_ADDRESS_FILE_LIMIT 64

static inline int k380_address_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static inline int k380_address_space(char c) {
    return c == ' ' || c == '\r' || c == '\n' || c == '\t';
}

static inline uint64_t k380_parse_address(const char *text, size_t size) {
    if (size >= 3 && (unsigned char)text[0] == 0xef &&
        (unsigned char)text[1] == 0xbb && (unsigned char)text[2] == 0xbf) {
        text += 3;
        size -= 3;
    }
    while (size && k380_address_space(*text)) {
        ++text;
        --size;
    }
    while (size && k380_address_space(text[size - 1])) --size;
    if (size != 12 && size != 17) return 0;
    const char separator = size == 17 ? text[2] : 0;
    if (size == 17 && separator != ':' && separator != '-') return 0;

    uint64_t address = 0;
    for (size_t byte = 0; byte < 6; ++byte) {
        const size_t index = byte * (separator ? 3 : 2);
        const int hi = k380_address_hex(text[index]);
        const int lo = k380_address_hex(text[index + 1]);
        if (hi < 0 || lo < 0 || (separator && byte < 5 && text[index + 2] != separator)) return 0;
        address = (address << 8) | (unsigned)((hi << 4) | lo);
    }
    return address == UINT64_C(0xffffffffffff) ? 0 : address;
}
