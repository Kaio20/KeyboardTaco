#pragma once

#include <stdint.h>

#define K380_INPUT_SERVICE "ktaco:in"
#define K380_INPUT_VERSION 1u
#define K380_INPUT_EXTENDED_VERSION 2u
#define K380_INPUT_DIAGNOSTIC_VERSION 3u

enum {
    K380_INPUT_START = 0,
    K380_INPUT_READ = 1,
    K380_INPUT_START_EXTENDED = 2,
    K380_INPUT_START_DIAGNOSTIC = 3,
    K380_INPUT_SCAN_BEGIN = 4,
    K380_INPUT_SCAN_READ = 5,
    K380_INPUT_REFRESH_ADDRESS = 6,
    K380_SCAN_CAPACITY = 32,
    K380_KEYBOARD_REPORT_ID = 1,
    K380_KEYBOARD_REPORT_SIZE = 9,
    K380_CONSUMER_REPORT_ID = 2,
    K380_CONSUMER_REPORT_SIZE = 3,
    K380_DEVICE_STATUS_REPORT_ID = 3,
    K380_DEVICE_STATUS_REPORT_SIZE = 8,
    K380_SYSTEM_REPORT_ID = 4,
    K380_SYSTEM_REPORT_SIZE = 2,
};

enum {
    K380_INPUT_EMPTY = 0,
    K380_INPUT_REPORT = 1,
    K380_INPUT_RESET = 2,
    K380_INPUT_UNKNOWN_REPORT = 3,
};

typedef struct {
    uint32_t dropped;
    uint8_t kind;
    uint8_t channel_open;
    uint8_t report[K380_KEYBOARD_REPORT_SIZE];
    uint8_t report_size;
} K380InputFrame;

typedef struct {
    uint8_t address[6];
    uint8_t present;
    uint8_t complete_name;
    char name[64];
} K380ScanDevice;

static inline uint8_t k380InputReportSize(uint8_t id) {
    switch (id) {
        case K380_KEYBOARD_REPORT_ID: return K380_KEYBOARD_REPORT_SIZE;
        case K380_CONSUMER_REPORT_ID: return K380_CONSUMER_REPORT_SIZE;
        case K380_DEVICE_STATUS_REPORT_ID: return K380_DEVICE_STATUS_REPORT_SIZE;
        case K380_SYSTEM_REPORT_ID: return K380_SYSTEM_REPORT_SIZE;
        default: return 0;
    }
}
