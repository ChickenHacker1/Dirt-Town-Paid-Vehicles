#define NOMINMAX
#include <windows.h>
#include "modloader.h"
#include "native_build.hpp"
#include "native_machines.hpp"
#include "ownership.hpp"
#include "station.hpp"
#include "vehicle_entry.hpp"
#include "framework/session_log.hpp"
#include "package/paid_vehicles/paid_vehicles_api.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <optional>

namespace {
namespace entry {
constexpr char mod_id[] = "paid_vehicles";
constexpr uint32_t driver_rva = 0xD4AE30;
constexpr uint32_t passenger_rva = 0xD4B900;
constexpr uint32_t cycle_candidate_rva = 0xD01AC0;
constexpr uint32_t timed_entry_rva = 0xD4A6E0;
constexpr uint32_t spawn_vehicle_rva = 0x1055A80;
constexpr uint8_t spawn_vehicle_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,
                                           0x48,0x81,0xEC,0x28,0x02,0x00,0x00};
constexpr uint32_t release_spawn_result_rva = 0x1C0E7A0;
constexpr uint8_t release_spawn_result_prologue[]{0xe9,0xdb,0xff,0xff,0xff};
constexpr uint32_t excavator_tool_rva = 0xCB8F80;
constexpr uint8_t excavator_tool_prologue[]{0x48,0x8b,0x89,0x38,0x18,0x01,0x00,0xe9,0xc4,0xda,0xfe,0xff};
constexpr uint32_t work_tool_rva = 0x1A64F00;
constexpr uint8_t work_tool_prologue[]{0x53,0x85,0xd2,0x0f,0x88,0xc2,0x01,0x00,0x00,0x4c,0x8b,0x81,0x10,0x51,0x01,0x00};
constexpr uint32_t fit_excavator_tool_rva = 0x2A3A60;
constexpr uint8_t fit_excavator_tool_prologue[]{0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x81,0xec,0x70,0x02,0x00,0x00};
constexpr uintptr_t fit_work_tool_virtual_offset = 0x48;
constexpr uintptr_t physics_world_offset = 0x4A20;
constexpr uintptr_t terrain_rect_offset = 0x2C58;
constexpr uintptr_t terrain_cell_size_offset = 0x5CE4;
using namespace native_machines;
constexpr uintptr_t entry_ticks_offset = 0x15830;
constexpr uintptr_t entry_target_offset = 0x15834;
constexpr uintptr_t controlled_machine_offset = 0x154EC;
constexpr uintptr_t control_mode_offset = 0x154F0;

using DriverEntry = void (*)(uintptr_t, size_t);
using PassengerEntry = void (*)(uintptr_t, size_t, int);
using CycleCandidate = bool (*)(uintptr_t, size_t);
using TimedEntry = void (*)(uintptr_t);
const MLApi* loader;
const Catalog& (*equipment_catalog)(uintptr_t);
std::atomic<bool> installed{false};
void* original_driver[4];
void* original_passenger;
void* original_candidate[3];
void* original_timed_entry;

struct SpawnString {
    const char* data;
    size_t length;
    char storage[16]{};
};

// Native placement request for a named machine on Dirt Town 25c710534b58.
struct SpawnRequest {
    uintptr_t definition = 0;
    SpawnString model;
    float x, z, yaw;
    SpawnString name;
    uintptr_t reserved[3]{};
    uint64_t placement = 2;
    uintptr_t options[3]{};
};
static_assert(offsetof(SpawnRequest, x) == 0x28);
static_assert(offsetof(SpawnRequest, name) == 0x38);
static_assert(offsetof(SpawnRequest, placement) == 0x70);

struct SpawnResult { uintptr_t first, end, capacity; };

bool spawn_location_valid(uintptr_t site, float x, float z, float yaw) {
    if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(yaw) || std::abs(yaw) > 360.f) return false;
    struct TerrainRect { int x, z, width, depth; };
    const auto& rect = *reinterpret_cast<const TerrainRect*>(site + terrain_rect_offset);
    const auto scale = *reinterpret_cast<const float*>(site + terrain_cell_size_offset);
    if (!(scale > 0.f && scale <= 100.f) || rect.width <= 0 || rect.depth <= 0) return false;
    return x >= static_cast<double>(rect.x) * scale && z >= static_cast<double>(rect.z) * scale &&
           x < (static_cast<double>(rect.x) + rect.width) * scale &&
           z < (static_cast<double>(rect.z) + rect.depth) * scale;
}

std::string_view identifier(const char* value) {
    if (!value) return {};
    const auto size = strnlen_s(value, PV_ITEM_ID_MAX + 1);
    if (size > PV_ITEM_ID_MAX) return {};
    const std::string_view id(value, size);
    return framework::valid_station_item_id(id) ? id : std::string_view{};
}

bool has_name(uintptr_t machine, std::string_view name) {
    char actual[PV_ITEM_ID_MAX + 1]{};
    return machine && loader->MachineName && loader->MachineName(machine, actual, sizeof actual) &&
           identifier(actual) == name;
}

std::optional<size_t> find_named_vehicle(uintptr_t site, std::string_view name) {
    const auto machines = roster(site);
    for (size_t index = 0; index < machines.size(); ++index)
        if (has_name(machines.at(index), name)) return index;
    return std::nullopt;
}

std::string_view placed_model(uintptr_t site, size_t index) {
    if (!roster(site).at(index)) return {};
    const auto id = model_id(models(site).at(index), PV_ITEM_ID_MAX);
    return framework::valid_station_item_id(id) ? id : std::string_view{};
}

std::string_view default_attachment(uintptr_t site, std::string_view id) {
    if (id == "large_loader") return "large_bucket";
    if (id == "excavator") return "excavator_bucket";
    // Stock hauler beds and item-defined cargo bodies are built with the chassis.
    if (!equipment_catalog) return {};
    const Quote* match = nullptr;
    for (const auto& quote : equipment_catalog(site).entries) {
        if (quote.item != id) continue;
        if (match) return {};
        match = &quote;
    }
    if (match && match->default_attachment != "none" &&
        framework::valid_station_item_id(match->default_attachment)) return match->default_attachment;
    return {};
}

template<size_t N>
bool native_matches(uint32_t offset, const uint8_t (&signature)[N]) {
    return loader->game && std::memcmp(loader->game + offset, signature, N) == 0;
}

bool fitting_available() {
    return native_matches(excavator_rva, excavator_prologue) &&
           native_matches(excavator_tool_rva, excavator_tool_prologue) &&
           native_matches(work_tool_rva, work_tool_prologue) &&
           native_matches(fit_excavator_tool_rva, fit_excavator_tool_prologue) &&
           native_matches(remove_vehicle_rva, remove_vehicle_prologue);
}

std::optional<size_t> spawn_machine(uintptr_t site, const SpawnRequest& request) {
    SpawnResult result{};
    using Spawn = SpawnResult* (*)(SpawnResult*, uintptr_t, const SpawnRequest*);
    using Release = void (*)(uintptr_t, size_t);
    reinterpret_cast<Spawn>(loader->game + spawn_vehicle_rva)(&result, site, &request);
    std::optional<size_t> first;
    if (result.first) {
        if (result.end > result.first) first = *reinterpret_cast<const size_t*>(result.first);
        reinterpret_cast<Release>(loader->game + release_spawn_result_rva)(result.first, result.capacity - result.first);
    }
    return first;
}

template<typename Function>
Function machine_virtual(uintptr_t machine, uintptr_t offset) {
    const auto vtable = *reinterpret_cast<const uintptr_t*>(machine);
    return *reinterpret_cast<const Function*>(vtable + offset);
}

uintptr_t fitted_tool(uintptr_t machine, uintptr_t excavator) {
    if (excavator) return *reinterpret_cast<const uintptr_t*>(excavator + excavator_payload_offset);
    using Holder = const uintptr_t* (*)(uintptr_t);
    const auto* holder = machine_virtual<Holder>(machine, hitch_holder_virtual_offset)(machine);
    return holder ? *holder : 0;
}

bool remove_delivery_machine(uintptr_t site, size_t slot) {
    using Remove = bool (*)(uintptr_t, uint32_t);
    return reinterpret_cast<Remove>(loader->game + remove_vehicle_rva)(site, static_cast<uint32_t>(slot));
}

bool fit_default_attachment(uintptr_t site, uintptr_t machine, const SpawnRequest& vehicle, std::string_view id) {
    using Lookup = uintptr_t (*)(uintptr_t, uintptr_t);
    const auto excavator = reinterpret_cast<Lookup>(loader->game + excavator_rva)(site, machine);
    if (fitted_tool(machine, excavator)) return true;
    const SpawnRequest tool{0, {id.data(), id.size()}, vehicle.x, vehicle.z, vehicle.yaw, {}};
    const auto slot = spawn_machine(site, tool);
    if (!slot || !roster(site).at(*slot)) return false;

    // The native restore path pins the registered tool directly onto its host.
    // The excavator uses a separate coupler interface from other vehicles.
    using Fit = void (*)(uintptr_t, uintptr_t, uintptr_t);
    const auto world = site + physics_world_offset;
    if (excavator) {
        const auto endpoint = reinterpret_cast<Lookup>(loader->game + excavator_tool_rva)(site, roster(site).at(*slot));
        if (endpoint) reinterpret_cast<Fit>(loader->game + fit_excavator_tool_rva)(excavator, world, endpoint);
    } else {
        using WorkTool = uintptr_t (*)(uintptr_t, int32_t);
        const auto endpoint = reinterpret_cast<WorkTool>(loader->game + work_tool_rva)(site, static_cast<int32_t>(*slot));
        if (endpoint) machine_virtual<Fit>(machine, fit_work_tool_virtual_offset)(machine, world, endpoint);
    }
    if (fitted_tool(machine, excavator)) return true;
    if (!remove_delivery_machine(site, *slot))
        framework::log(framework::LogLevel::warning, "vehicle delivery", "Could not remove an unfitted attachment.");
    return false;
}

std::optional<bool> model_access_override(const VehicleEntrySession& session, std::string_view id) {
    const auto found = session.overrides.find(id);
    if (found == session.overrides.end()) return std::nullopt;
    return found->second;
}

bool effective_access(const VehicleEntrySession& session, std::string_view id) {
    if (const auto rule = model_access_override(session, id)) return *rule;
    return !session.restrict_unowned || owns_vehicle(session.site, id);
}

VehicleEntrySession* active_session(uintptr_t site) {
    return installed ? vehicle_entry_session(site) : nullptr;
}

struct EntryPermission {
    bool allowed = true;
    std::string_view claim_model{};
};

EntryPermission entry_permission(uintptr_t site, size_t index, bool notify) noexcept {
    auto* session = active_session(site);
    if (!session) return {};
    const auto id = placed_model(site, index);
    try {
        switch (station_equipment_kind(id)) {
        case EquipmentKind::vehicle:
            if (!stale_linked_vehicle(site, index)) {
                const auto machine = roster(site).at(index);
                auto rule = model_access_override(*session, id);
                for (const auto& [key, allowed] : session->placed_overrides) {
                    if (key.first != id || !has_name(machine, key.second)) continue;
                    rule = allowed;
                    break;
                }
                if (rule) {
                    if (*rule) return {};
                } else if (!session->restrict_unowned) {
                    return {true, id};
                } else if (owns_vehicle(site, id)) {
                    return {};
                }
            }
            if (notify && loader->Toast) {
                const auto now = GetTickCount64();
                if (now >= session->next_denial_notice) {
                    session->next_denial_notice = now + 1500;
                    loader->Toast("You don't have access to this vehicle.");
                }
            }
            return {false};
        case EquipmentKind::none:
            if (notify && !session->reported_unknown_model) {
                session->reported_unknown_model = true;
                framework::log(framework::LogLevel::warning, "vehicle entry",
                               "No supported catalog model for placed machine %zu. Using native entry.", index);
            }
            return {};
        default:
            return {};
        }
    } catch (const std::exception&) {
        if (notify && !session->reported_unknown_model) {
            session->reported_unknown_model = true;
            framework::log(framework::LogLevel::warning, "vehicle entry", "Cannot read model catalog. Using native entry.");
        }
        return {};
    }
}

bool controlling_vehicle(uintptr_t site, size_t index) {
    constexpr int32_t drive_mode = 2;
    const auto machine = *reinterpret_cast<const int32_t*>(site + controlled_machine_offset);
    return machine >= 0 && static_cast<size_t>(machine) == index &&
           *reinterpret_cast<const int32_t*>(site + control_mode_offset) == drive_mode;
}

void claim_entered_vehicle(uintptr_t site, size_t index, std::string_view model) noexcept {
    if (model.empty() || !controlling_vehicle(site, index) || placed_model(site, index) != model) return;
    try {
        if (!owns_vehicle(site, model) && !set_vehicle_owned(site, model, true))
            framework::log(framework::LogLevel::warning, "vehicle entry", "Could not record ownership of %.*s",
                           static_cast<int>(model.size()), model.data());
    } catch (const std::exception& error) {
        framework::log(framework::LogLevel::warning, "vehicle entry", "Could not record vehicle ownership: %s", error.what());
    }
}

template<size_t caller>
void enter_driver(uintptr_t site, size_t index) {
    const auto permission = entry_permission(site, index, true);
    if (!permission.allowed) return;
    const bool claim = !permission.claim_model.empty() && !controlling_vehicle(site, index);
    reinterpret_cast<DriverEntry>(original_driver[caller])(site, index);
    if (claim) claim_entered_vehicle(site, index, permission.claim_model);
}

void enter_passenger(uintptr_t site, size_t index, int seat) {
    if (entry_permission(site, index, true).allowed)
        reinterpret_cast<PassengerEntry>(original_passenger)(site, index, seat);
}

template<size_t caller>
bool cycle_candidate(uintptr_t site, size_t index) {
    return reinterpret_cast<CycleCandidate>(original_candidate[caller])(site, index) &&
           entry_permission(site, index, false).allowed;
}

void advance_timed_entry(uintptr_t site) {
    std::string_view claim;
    size_t index = 0;
    if (active_session(site)) {
        auto& remaining = *reinterpret_cast<int32_t*>(site + entry_ticks_offset);
        auto& target = *reinterpret_cast<int32_t*>(site + entry_target_offset);
        if (remaining > 0 && target >= 0) {
            index = static_cast<size_t>(target);
            const auto permission = entry_permission(site, index, true);
            if (!permission.allowed) {
                // Use the native cancellation state before the approach or control transition.
                remaining = 0;
                target = -1;
                return;
            }
            if (!permission.claim_model.empty() && !controlling_vehicle(site, index)) claim = permission.claim_model;
        }
    }
    reinterpret_cast<TimedEntry>(original_timed_entry)(site);
    claim_entered_vehicle(site, index, claim);
}
bool install(const MLApi& api) {
    if (!native_build::supported(api)) return false;
    constexpr uint8_t driver_prologue[]{0x41,0x57,0x41,0x56,0x57,0x56,0x53,0x48,0x83,0xEC,0x30};
    constexpr uint8_t passenger_prologue[]{0x57,0x56,0x53,0x48,0x81,0xEC,0x90,0x01,0x00,0x00};
    constexpr uint8_t cycle_candidate_prologue[]{0x56,0x53,0x48,0x83,0xEC,0x28,0x48,0x8B,0x81,0x10,0x51,0x01,0x00};
    constexpr uint8_t timed_entry_prologue[]{0x41,0x57,0x41,0x56,0x55,0x57,0x56,0x53,0x48,0x81,0xEC,0x18,0x01,0x00,0x00};
    if (std::memcmp(api.game + driver_rva, driver_prologue, sizeof driver_prologue) ||
        std::memcmp(api.game + passenger_rva, passenger_prologue, sizeof passenger_prologue) ||
        std::memcmp(api.game + cycle_candidate_rva, cycle_candidate_prologue, sizeof cycle_candidate_prologue) ||
        std::memcmp(api.game + timed_entry_rva, timed_entry_prologue, sizeof timed_entry_prologue)) return false;

    loader = &api;
    // The local action dispatcher distinguishes Enter (8), Board (9), and Exit (1).
    // The three input shortcuts call the same driver action directly.
    installed = api.HookCall(mod_id, 0x11FC757, driver_rva, reinterpret_cast<void*>(&enter_driver<0>), &original_driver[0]) &&
        api.HookCall(mod_id, 0x907445, driver_rva, reinterpret_cast<void*>(&enter_driver<1>), &original_driver[1]) &&
        api.HookCall(mod_id, 0x9075CE, driver_rva, reinterpret_cast<void*>(&enter_driver<2>), &original_driver[2]) &&
        api.HookCall(mod_id, 0x9075DB, driver_rva, reinterpret_cast<void*>(&enter_driver<3>), &original_driver[3]) &&
        api.HookCall(mod_id, 0x11FC77B, passenger_rva, reinterpret_cast<void*>(&enter_passenger), &original_passenger) &&
        api.HookCall(mod_id, 0x9071F0, cycle_candidate_rva, reinterpret_cast<void*>(&cycle_candidate<0>), &original_candidate[0]) &&
        api.HookCall(mod_id, 0x9074B0, cycle_candidate_rva, reinterpret_cast<void*>(&cycle_candidate<1>), &original_candidate[1]) &&
        api.HookCall(mod_id, 0x907587, cycle_candidate_rva, reinterpret_cast<void*>(&cycle_candidate<2>), &original_candidate[2]) &&
        api.HookCall(mod_id, 0x1161A9C, timed_entry_rva, reinterpret_cast<void*>(&advance_timed_entry), &original_timed_entry);
    return installed;
}
} // namespace entry
} // namespace

bool initialize_vehicle_entry(const MLApi& api, const Catalog& (*catalog)(uintptr_t)) {
    entry::equipment_catalog = catalog;
    return entry::install(api);
}

int32_t get_vehicle_entry_access(uintptr_t site, std::string_view id) noexcept {
    const auto* session = entry::active_session(site);
    if (!session) return PV_VEHICLE_ACCESS_UNAVAILABLE;
    try {
        if (!framework::valid_station_item_id(id) || station_equipment_kind(id) != EquipmentKind::vehicle)
            return PV_VEHICLE_ACCESS_UNKNOWN_MODEL;
        return entry::effective_access(*session, id) ? PV_VEHICLE_ACCESS_ALLOWED : PV_VEHICLE_ACCESS_DENIED;
    } catch (const std::exception&) {
        return PV_VEHICLE_ACCESS_UNAVAILABLE;
    }
}

int32_t set_vehicle_entry_access(uintptr_t site, std::string_view id, int32_t rule) noexcept {
    auto* session = entry::active_session(site);
    if (!session || rule < PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP || rule > PV_VEHICLE_ACCESS_FORCE_DENY)
        return PV_VEHICLE_ACCESS_UNAVAILABLE;
    try {
        if (!framework::valid_station_item_id(id) || station_equipment_kind(id) != EquipmentKind::vehicle)
            return PV_VEHICLE_ACCESS_UNKNOWN_MODEL;
        if (rule == PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) {
            const auto old = session->overrides.find(id);
            if (old != session->overrides.end()) session->overrides.erase(old);
        } else {
            session->overrides.insert_or_assign(std::string(id), rule == PV_VEHICLE_ACCESS_FORCE_ALLOW);
        }
        return entry::effective_access(*session, id) ? PV_VEHICLE_ACCESS_ALLOWED : PV_VEHICLE_ACCESS_DENIED;
    } catch (const std::exception&) {
        return PV_VEHICLE_ACCESS_UNAVAILABLE;
    }
}

int32_t placed_vehicle_api_available(uintptr_t site) noexcept {
    return entry::active_session(site) && entry::loader->MachineName;
}

int32_t validate_placed_vehicle(uintptr_t site, const char* model, const char* name, int32_t spawn,
                                float x, float z, float yaw) noexcept {
    using namespace entry;
    if (!placed_vehicle_api_available(site)) return PV_PLACED_VEHICLE_UNAVAILABLE;
    try {
        const auto id = identifier(model);
        const auto instance = identifier(name);
        if (id.empty() || instance.empty() || (spawn != 0 && spawn != 1) ||
            station_equipment_kind(id) != EquipmentKind::vehicle ||
            (spawn && (instance.size() > 15 || !spawn_location_valid(site, x, z, yaw))))
            return PV_PLACED_VEHICLE_INVALID;
        if (const auto existing = find_named_vehicle(site, instance))
            return placed_model(site, *existing) == id ? PV_PLACED_VEHICLE_OK : PV_PLACED_VEHICLE_INVALID;
        if (!spawn) return PV_PLACED_VEHICLE_MISSING;
        if (!native_matches(spawn_vehicle_rva, spawn_vehicle_prologue) ||
            !native_matches(release_spawn_result_rva, release_spawn_result_prologue) ||
            (!default_attachment(site, id).empty() && !fitting_available()))
            return PV_PLACED_VEHICLE_UNAVAILABLE;
        return PV_PLACED_VEHICLE_OK;
    } catch (...) {
        return PV_PLACED_VEHICLE_UNAVAILABLE;
    }
}

int32_t spawn_placed_vehicle(uintptr_t site, const char* model, const char* name,
                            float x, float z, float yaw) noexcept {
    using namespace entry;
    const auto status = validate_placed_vehicle(site, model, name, 1, x, z, yaw);
    if (status != PV_PLACED_VEHICLE_OK) return status;
    try {
        const auto id = identifier(model);
        const auto instance = identifier(name);
        if (find_named_vehicle(site, instance)) return PV_PLACED_VEHICLE_OK;
        if (station_dispatch_active(site)) return PV_PLACED_VEHICLE_UNAVAILABLE;
        const auto tool = default_attachment(site, id);
        const SpawnRequest request{0, {id.data(), id.size()}, x, z, yaw, {instance.data(), instance.size()}};
        spawn_machine(site, request);
        const auto spawned = find_named_vehicle(site, instance);
        if (!spawned || placed_model(site, *spawned) != id) return PV_PLACED_VEHICLE_REFUSED;
        if (tool.empty() || fit_default_attachment(site, roster(site).at(*spawned), request, tool))
            return PV_PLACED_VEHICLE_OK;
        const bool removed = remove_delivery_machine(site, *spawned);
        framework::log(framework::LogLevel::warning, "vehicle delivery", "Could not fit %s to %s%s.", tool.data(),
                       name, removed ? "" : " or remove the incomplete delivery");
        return PV_PLACED_VEHICLE_REFUSED;
    } catch (...) {
        return PV_PLACED_VEHICLE_UNAVAILABLE;
    }
}

int32_t set_placed_vehicle_access(uintptr_t site, const char* model, const char* name, int32_t rule) noexcept {
    using namespace entry;
    auto* session = active_session(site);
    if (!session || !loader->MachineName) return PV_PLACED_VEHICLE_UNAVAILABLE;
    try {
        const auto id = identifier(model);
        const auto instance = identifier(name);
        if (id.empty() || instance.empty() || rule < PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP ||
            rule > PV_VEHICLE_ACCESS_FORCE_DENY) return PV_PLACED_VEHICLE_INVALID;
        const auto key = std::make_pair(std::string(id), std::string(instance));
        if (rule == PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) {
            session->placed_overrides.erase(key);
            return PV_PLACED_VEHICLE_OK;
        }
        if (station_equipment_kind(id) != EquipmentKind::vehicle) return PV_PLACED_VEHICLE_INVALID;
        const auto index = find_named_vehicle(site, instance);
        if (!index) return PV_PLACED_VEHICLE_MISSING;
        if (placed_model(site, *index) != id) return PV_PLACED_VEHICLE_INVALID;
        session->placed_overrides.insert_or_assign(key, rule == PV_VEHICLE_ACCESS_FORCE_ALLOW);
        return PV_PLACED_VEHICLE_OK;
    } catch (...) {
        return PV_PLACED_VEHICLE_UNAVAILABLE;
    }
}
