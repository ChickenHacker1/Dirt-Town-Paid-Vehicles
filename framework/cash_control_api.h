#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CC_CASH_API_V1 = 1,
    CC_CASH_UNAVAILABLE = -1,
    CC_CASH_UNMANAGED = 0,
    CC_CASH_ACTIVE = 1
};

typedef struct CCCashApi {
    uint32_t version;
    uint32_t size;
    // Borrow the game's live balance for an immediate main-thread transaction.
    // The pointer expires when the current site session or callback ends.
    int32_t (*balance_slot)(uintptr_t site, double** balance);
} CCCashApi;

typedef const CCCashApi* (*CCGetCashApiFn)(uint32_t version);

#ifdef __cplusplus
}
#endif
