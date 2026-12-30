#pragma once

#include "setup_ini.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    KtHekateProfile profile;
    bool install_missioncontrol;
    bool boot_changes;
} KtSetupPlan;

const char *ktSetupPlan(KtSetupPlan *plan);
const char *ktSetupInstall(const KtSetupPlan *approved);
bool ktSetupSaveAddress(uint64_t address);
const unsigned char *ktSetupEmbeddedKip(size_t *size);

#ifdef __cplusplus
}
#endif
