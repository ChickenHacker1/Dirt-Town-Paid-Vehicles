#pragma once

#include <cstdint>
#include <map>
#include <utility>
#include <string>
#include <string_view>

struct MLApi;
struct Catalog;

struct VehicleEntrySession {
    uintptr_t site = 0;
    bool restrict_unowned = false;
    std::map<std::string, bool, std::less<>> overrides;
    std::map<std::pair<std::string, std::string>, bool> placed_overrides;
    uint64_t next_denial_notice = 0;
    bool reported_unknown_model = false;
};

void observe_vehicle_entry_site(uintptr_t site);
VehicleEntrySession* vehicle_entry_session(uintptr_t site);

bool initialize_vehicle_entry(const MLApi& api, const Catalog& (*catalog)(uintptr_t));
int32_t get_vehicle_entry_access(uintptr_t site, std::string_view id) noexcept;
int32_t set_vehicle_entry_access(uintptr_t site, std::string_view id, int32_t rule) noexcept;
int32_t placed_vehicle_api_available(uintptr_t site) noexcept;
int32_t validate_placed_vehicle(uintptr_t site, const char* id, const char* name, int32_t spawn,
                                float x, float z, float yaw) noexcept;
int32_t spawn_placed_vehicle(uintptr_t site, const char* id, const char* name, float x, float z, float yaw) noexcept;
int32_t set_placed_vehicle_access(uintptr_t site, const char* id, const char* name, int32_t rule) noexcept;
