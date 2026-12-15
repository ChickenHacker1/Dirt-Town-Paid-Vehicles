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

typedef struct PVVehicleOffer {
    const char* item_id;
    const char* category;
    int32_t price;
    int32_t owned;
    int32_t affordable;
    int32_t stock;
} PVVehicleOffer;

typedef void (*PVVehicleOfferVisitor)(const PVVehicleOffer* offer, void* user);

#define PV_VISIT_OK 0

typedef struct PVOwnershipApi {
    uint32_t version;
    uint32_t size;
    /* Call from a main-thread ML_TICK or ML_FRAME with that callback's site. */
    int32_t (*get_owned)(uintptr_t site, const char* item_id);
    /* Set owned to 0 or 1. Returns the resulting ownership or a negative error. */
    int32_t (*set_owned)(uintptr_t site, const char* item_id, int32_t owned);
    /* Visits loaded shop vehicles with current prices and access. Callback data is borrowed. */
    /* Returns PV_VISIT_OK or PV_OWNERSHIP_UNAVAILABLE. Performs no purchases. */
    int32_t (*visit_vehicles)(uintptr_t site, PVVehicleOfferVisitor visitor, void* user);
} PVOwnershipApi;

/* Resolve the PVGetOwnershipApi export on the loaded Paid Vehicles module. */
typedef const PVOwnershipApi* (*PVGetOwnershipApiFn)(uint32_t version);

#define PV_VEHICLE_ACCESS_API_V1 1u

enum PVVehicleAccessResult {
    PV_VEHICLE_ACCESS_UNAVAILABLE = -2,
    PV_VEHICLE_ACCESS_UNKNOWN_MODEL = -1,
    PV_VEHICLE_ACCESS_DENIED = 0,
    PV_VEHICLE_ACCESS_ALLOWED = 1
};

enum PVVehicleAccessRule {
    PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP = 0,
    PV_VEHICLE_ACCESS_FORCE_ALLOW = 1,
    PV_VEHICLE_ACCESS_FORCE_DENY = 2
};

typedef struct PVVehicleAccessApi {
    uint32_t version;
    uint32_t size;
    /* Call from a main-thread ML_TICK or ML_FRAME with that callback's site. */
    int32_t (*get_access)(uintptr_t site, const char* model_id);
    /* Takes a PVVehicleAccessRule and returns the resulting effective access or a negative error. */
    int32_t (*set_access)(uintptr_t site, const char* model_id, int32_t rule);
} PVVehicleAccessApi;

/* Resolve the PVGetVehicleAccessApi export on the loaded Paid Vehicles module. */
typedef const PVVehicleAccessApi* (*PVGetVehicleAccessApiFn)(uint32_t version);

#ifdef __cplusplus
}
#endif

#endif
