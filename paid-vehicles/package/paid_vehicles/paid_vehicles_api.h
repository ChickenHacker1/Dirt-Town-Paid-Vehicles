#ifndef PAID_VEHICLES_API_H
#define PAID_VEHICLES_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PV_OWNERSHIP_API_V1 1u
#define PV_ITEM_ID_MAX 128u

enum PVOwnershipResult {
    PV_OWNERSHIP_UNAVAILABLE = -2,
    PV_OWNERSHIP_UNKNOWN_ITEM = -1,
    PV_OWNERSHIP_UNOWNED = 0,
    PV_OWNERSHIP_OWNED = 1
};

typedef struct PVOwnershipApi {
    uint32_t version;
    uint32_t size;
    /* Call from a main-thread ML_TICK or ML_FRAME with that callback's site. */
    int32_t (*get_owned)(uintptr_t site, const char* item_id);
    /* Set owned to 0 or 1. Returns the resulting ownership or a negative error. */
    int32_t (*set_owned)(uintptr_t site, const char* item_id, int32_t owned);
} PVOwnershipApi;

/* Resolve the PVGetOwnershipApi export on the loaded Paid Vehicles module. */
typedef const PVOwnershipApi* (*PVGetOwnershipApiFn)(uint32_t version);

#ifdef __cplusplus
}
#endif

#endif
