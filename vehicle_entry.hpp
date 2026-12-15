#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>

struct MLApi;

struct VehicleEntrySession {
    uintptr_t site = 0;
    std::map<std::string, bool, std::less<>> overrides;
    uint64_t next_denial_notice = 0;
    bool reported_unknown_model = false;
};

void observe_vehicle_entry_site(uintptr_t site);
VehicleEntrySession* vehicle_entry_session(uintptr_t site);

bool initialize_vehicle_entry(const MLApi& api);
int32_t get_vehicle_entry_access(uintptr_t site, std::string_view id) noexcept;
int32_t set_vehicle_entry_access(uintptr_t site, std::string_view id, int32_t rule) noexcept;
