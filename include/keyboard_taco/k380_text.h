#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "k380_input.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct K380TextInput K380TextInput;
enum { K380_TEXT_PREVIEW_CAPACITY = 161 };

/* Printable UTF-8 for the German K380 layout, or an empty string. */
const char *k380KeyText(uint8_t usage, uint8_t modifiers, bool caps);

K380TextInput *k380TextCreate(void);
void k380TextDestroy(K380TextInput *input);
bool k380TextReport(K380TextInput *input, const uint8_t *report, size_t size);
void k380TextReleaseKeys(K380TextInput *input);
unsigned k380TextPresses(const K380TextInput *input);
const char *k380TextPreview(const K380TextInput *input);
const char *k380TextLastKey(const K380TextInput *input);
const char *k380TextLastCode(const K380TextInput *input);
size_t k380TextConsolePreview(const K380TextInput *input, char *output, size_t capacity);

#ifdef __cplusplus
}
#endif
