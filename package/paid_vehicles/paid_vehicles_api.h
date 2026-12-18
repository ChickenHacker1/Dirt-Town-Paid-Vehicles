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

#define PV_PLACED_VEHICLE_API_V1 1u

enum PVPlacedVehicleResult {
    PV_PLACED_VEHICLE_OK = 0,
    PV_PLACED_VEHICLE_UNAVAILABLE = -1,
    PV_PLACED_VEHICLE_INVALID = -2,
    PV_PLACED_VEHICLE_MISSING = -3,
    PV_PLACED_VEHICLE_REFUSED = -4
};

typedef struct PVPlacedVehicleApi {
    uint32_t version;
    uint32_t size;
    int32_t (*available)(uintptr_t site);
    /* Check a delivery (spawn = 1) or a named vehicle already on the site (spawn = 0). */
    int32_t (*validate)(uintptr_t site, const char* model_id, const char* name, int32_t spawn,
                        float x, float z, float yaw_degrees);
    /* Main-thread gameplay callbacks only. A matching named vehicle already on site counts as success. */
    int32_t (*spawn)(uintptr_t site, const char* model_id, const char* name, float x, float z, float yaw_degrees);
    /* Temporary access for one named vehicle of the specified model. Pass FOLLOW_OWNERSHIP to clear it. */
    int32_t (*set_access)(uintptr_t site, const char* model_id, const char* name, int32_t rule);
} PVPlacedVehicleApi;

typedef const PVPlacedVehicleApi* (*PVGetPlacedVehicleApiFn)(uint32_t version);

#ifdef __cplusplus
}
#endif

#endif
