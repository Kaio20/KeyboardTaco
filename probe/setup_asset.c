#include "setup.h"

const unsigned char *ktSetupEmbeddedKip(size_t *size) {
#ifdef KT_EMBEDDED_KIP
    extern const unsigned char _binary_k380_hci_kip_start[];
    extern const unsigned char _binary_k380_hci_kip_end[];
    *size = (uintptr_t)_binary_k380_hci_kip_end - (uintptr_t)_binary_k380_hci_kip_start;
    return _binary_k380_hci_kip_start;
#else
    *size = 0;
    return NULL;
#endif
}
