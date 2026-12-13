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

The setter is idempotent. The game records changes the next time it saves. Grants and revocations carry no charge or refund.

| Result | Meaning |
| --- | --- |
| `PV_OWNERSHIP_OWNED` | The model is owned. |
| `PV_OWNERSHIP_UNOWNED` | The model is unowned. |
| `PV_OWNERSHIP_UNKNOWN_ITEM` | The ID did not match a supported catalog item. |
| `PV_OWNERSHIP_UNAVAILABLE` | The ownership system was inactive, the input state was invalid, or the change could not be applied. |
