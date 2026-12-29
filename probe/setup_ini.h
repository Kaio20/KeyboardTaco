#pragma once

#include <stdbool.h>
#include <stddef.h>

#define KT_HCI_KIP_SD_PATH "switch/KeyboardTaco/k380-hci.kip"
#define KT_HEKATE_KIP "kip1=" KT_HCI_KIP_SD_PATH

typedef struct {
    char name[64];
    size_t insert_at;
    bool crlf;
    bool has_kip;
} KtHekateProfile;

bool ktHekateProfile(const char *ini, size_t length, KtHekateProfile *profile);
