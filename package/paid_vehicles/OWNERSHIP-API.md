# Paid Vehicles ownership API

Native code mods can use this API in Paid Vehicles 0.1.15 and later. For example, a mission can check whether the player owns an excavator or grant one for completing a job. The API operates on the active single-player save when Paid Vehicles ownership is enabled.

## Connect to Paid Vehicles

Include [paid_vehicles_api.h](paid_vehicles_api.h). Resolve the `PVGetOwnershipApi` export on the loaded DLL and request version 1. Try from a game callback, after the mod loader has initialized code mods. A missing DLL, export, or API version means the integration is unavailable.

```cpp
#include <windows.h>
#include "paid_vehicles_api.h"

const PVOwnershipApi* find_paid_vehicles_api() {
    HMODULE module = GetModuleHandleW(L"paid_vehicles.dll");
    if (!module) module = GetModuleHandleW(L"paid_vehicles.1.dll");
    if (!module) return nullptr;

    const auto get_api = reinterpret_cast<PVGetOwnershipApiFn>(
        GetProcAddress(module, "PVGetOwnershipApi"));
    return get_api ? get_api(PV_OWNERSHIP_API_V1) : nullptr;
}

int32_t award_crawler_dozer(uintptr_t site) {
    const auto* api = find_paid_vehicles_api();
    return api ? api->set_owned(site, "dozer", 1) : PV_OWNERSHIP_UNAVAILABLE;
}
```

The second DLL name covers the loader's initial copy in developer hot-reload mode. Call these methods from a main-thread `ML_TICK` or `ML_FRAME` callback and pass that callback's `site` value. Get a fresh `site` from the loader each time.

## Read or set ownership

Use the built-in catalog ID for stock equipment and the manifest item ID for official mods. IDs refer to currently loaded vehicles, attachments, and trailers. Display names and individual spawned copies use their own names.

| Call | Effect |
| --- | --- |
| `get_owned(site, item_id)` | Read the model's ownership in the current save. |
| `set_owned(site, item_id, 1)` | Grant one unit of the model for dispatch. |
| `set_owned(site, item_id, 0)` | Revoke the model's Paid Vehicles dispatch access. Existing equipment stays on the site. |

The setter is idempotent. Ownership is recorded in the player profile on ordinary sites and in the active terrain save on sites with **Map-only ownership**. Grants and revocations carry no charge or refund.

## Read shop prices and affordability

Paid Vehicles 0.1.17 extends the same version 1 table with `visit_vehicles`. Check that the returned `size` covers the extended table before calling it. The visitor receives loaded vehicle model IDs, shop categories, current prices, ownership and affordability for the active save. Copy any strings needed after the callback. An unowned vehicle is affordable when the player can buy one at its current shop price. The query makes no purchase and returns `PV_VISIT_OK` on success or `PV_OWNERSHIP_UNAVAILABLE` when the active vehicle economy cannot be read.

Read offers again when you need the current price or affordability. The visitor uses the active site's [map pricing and player fallback mode](PRICING.md) even before opening the Shop. Since 0.3.7, the visitor lists only vehicles the game allows the Forward Station to dispatch.

Paid Vehicles uses Cash Control's active map wallet when available. The prerelease `PVGetCashGroup` and `PVGetLinkedRun` compatibility exports return `0` in this single-map release.

| Result | Meaning |
| --- | --- |
| `PV_OWNERSHIP_OWNED` | The model is owned. |
| `PV_OWNERSHIP_UNOWNED` | The model is unowned. |
| `PV_OWNERSHIP_UNKNOWN_ITEM` | The ID did not match a supported catalog item. |
| `PV_OWNERSHIP_UNAVAILABLE` | The ownership system was inactive, the input state was invalid, or the change could not be applied. |

## Lend or lock a placed vehicle

Paid Vehicles 0.1.27 adds the separate `PVGetVehicleAccessApi` export. `PVGetOwnershipApi` version 1 remains compatible with existing callers. Use the same stock or manifest model ID as the Shop. An override applies to every placed copy of that model on the active site, including modded vehicles. Since 0.3.3, the map's **Restrict access to unowned vehicles** setting governs entry by default. When it is off, taking control of a placed vehicle records ownership in the current fleet.

| Call or rule | Effect |
| --- | --- |
| `get_access(site, model_id)` | Returns whether entry is currently allowed. |
| `PV_VEHICLE_ACCESS_FORCE_ALLOW` | Lets the player enter a placed vehicle, including an unowned model. |
| `PV_VEHICLE_ACCESS_FORCE_DENY` | Blocks entry, including to an owned model. A player already aboard can leave normally. |
| `PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP` | Clears the override and restores the map's normal entry rules. |

Both functions return `PV_VEHICLE_ACCESS_ALLOWED` or `PV_VEHICLE_ACCESS_DENIED` on success. `PV_VEHICLE_ACCESS_UNKNOWN_MODEL` means the ID is absent from the loaded vehicle catalog or belongs to equipment such as an attachment. `PV_VEHICLE_ACCESS_UNAVAILABLE` covers inactive ownership or entry hooks, a different site, an invalid rule, and calls from outside the active gameplay thread. Call from main-thread `ML_FRAME` or `ML_TICK` after Paid Vehicles sees the active site's first gameplay frame. Pass the current callback's site each time.

Overrides affect driver entry, passenger boarding, vehicle switching, and timed entry into an existing vehicle. A force-allow override grants temporary access only. Overrides expire when the site closes or a save is loaded. Save restoration and scripted direct seating continue to use the game's own rules. If a placed vehicle has no recognized model ID, Paid Vehicles leaves its entry to the game and logs the first unresolved attempt in the session.

```cpp
int32_t allow_mission_dozer(uintptr_t site) {
    HMODULE module = GetModuleHandleW(L"paid_vehicles.dll");
    if (!module) module = GetModuleHandleW(L"paid_vehicles.1.dll");
    if (!module) return PV_VEHICLE_ACCESS_UNAVAILABLE;

    const auto get_access = reinterpret_cast<PVGetVehicleAccessApiFn>(
        GetProcAddress(module, "PVGetVehicleAccessApi"));
    const auto* api = get_access ? get_access(PV_VEHICLE_ACCESS_API_V1) : nullptr;
    if (!api || api->size < sizeof(PVVehicleAccessApi)) return PV_VEHICLE_ACCESS_UNAVAILABLE;
    return api->set_access(site, "dozer", PV_VEHICLE_ACCESS_FORCE_ALLOW);
}
```

When the mission finishes, call `set_access` with `PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP` to end the loan, or with `PV_VEHICLE_ACCESS_FORCE_DENY` to prevent re-entry even if the player owns the model.

## Spawn or lend one named vehicle

Paid Vehicles 0.3.1 exports `PVGetPlacedVehicleApi`. Request `PV_PLACED_VEHICLE_API_V1` and check the table size. Use the main gameplay thread with the current site. `available` reports whether the site's entry system is ready. `validate` checks a model and its named instance before delivery or an entry grant.

`spawn` places the vehicle on the terrain at the supplied X and Z in metres, with yaw in degrees. Give it a stable instance name of up to 15 letters, digits, underscores, or hyphens. A vehicle already present with that name and model counts as success. A different model with the same name is invalid. Spawn leaves Paid Vehicles ownership and cash intact.

Since 0.3.2, new deliveries fit the stock wheel loader and excavator buckets and any compatible starting attachment declared by a Workshop vehicle in `[bracket].start`. Built-in equipment, including cargo beds, arrives with its vehicle.

`set_access` targets the pair of model ID and instance name. Its rules take precedence over ownership and model-wide overrides for that vehicle. Use `FOLLOW_OWNERSHIP` to remove the individual rule and restore the usual entry checks. Individual rules expire on site close or load. The calling mod can reapply its active loans after loading a save.

Calls return `PV_PLACED_VEHICLE_OK` on success or one of the negative `PVPlacedVehicleResult` codes in the header. `UNAVAILABLE` allows a retry when the active gameplay session or station is ready. `REFUSED` means the native factory did not deliver the vehicle.
