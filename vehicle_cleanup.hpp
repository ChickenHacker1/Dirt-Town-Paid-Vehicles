#pragma once

#include <cstdint>

struct MLApi;
bool initialize_vehicle_cleanup(const MLApi& api);
void track_vehicle_cleanup_frame(const MLApi& api, uintptr_t site);
bool remove_stale_linked_vehicle(uintptr_t site, uint32_t slot);
