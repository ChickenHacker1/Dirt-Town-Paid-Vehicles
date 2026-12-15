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
#include <cstring>
#include <exception>

namespace {
namespace entry {
constexpr char mod_id[] = "paid_vehicles";
constexpr uint32_t driver_rva = 0xD4AE30;
constexpr uint32_t passenger_rva = 0xD4B900;
constexpr uint32_t cycle_candidate_rva = 0xD01AC0;
constexpr uint32_t timed_entry_rva = 0xD4A6E0;
using namespace native_machines;
constexpr uintptr_t entry_ticks_offset = 0x15830;
constexpr uintptr_t entry_target_offset = 0x15834;

using DriverEntry = void (*)(uintptr_t, size_t);
using PassengerEntry = void (*)(uintptr_t, size_t, int);
using CycleCandidate = bool (*)(uintptr_t, size_t);
using TimedEntry = void (*)(uintptr_t);
const MLApi* loader;
std::atomic<bool> installed{false};
void* original_driver[4];
void* original_passenger;
void* original_candidate[3];
void* original_timed_entry;

std::string_view placed_model(uintptr_t site, size_t index) {
    if (!roster(site).at(index)) return {};
    const auto id = model_id(models(site).at(index), PV_ITEM_ID_MAX);
    return framework::valid_station_item_id(id) ? id : std::string_view{};
}

bool effective_access(const VehicleEntrySession& session, std::string_view id) {
    const auto found = session.overrides.find(id);
    return found == session.overrides.end() ? owns_vehicle(session.site, id) : found->second;
}

VehicleEntrySession* active_session(uintptr_t site) {
    return installed ? vehicle_entry_session(site) : nullptr;
}

bool entry_allowed(uintptr_t site, size_t index, bool notify) noexcept {
    auto* session = active_session(site);
    if (!session) return true;
    const auto id = placed_model(site, index);
    try {
        switch (station_equipment_kind(id)) {
        case EquipmentKind::vehicle:
            if (!stale_linked_vehicle(site, index) && effective_access(*session, id)) return true;
            if (notify && loader->Toast) {
                const auto now = GetTickCount64();
                if (now >= session->next_denial_notice) {
                    session->next_denial_notice = now + 1500;
                    loader->Toast("You don't have access to this vehicle.");
                }
            }
            return false;
        case EquipmentKind::none:
            if (notify && !session->reported_unknown_model) {
                session->reported_unknown_model = true;
                framework::log(framework::LogLevel::warning, "vehicle entry",
                               "No supported catalog model for placed machine %zu. Using native entry.", index);
            }
            return true;
        default:
            return true;
        }
    } catch (const std::exception&) {
        if (notify && !session->reported_unknown_model) {
            session->reported_unknown_model = true;
            framework::log(framework::LogLevel::warning, "vehicle entry", "Cannot read model catalog. Using native entry.");
        }
        return true;
    }
}

template<size_t caller>
void enter_driver(uintptr_t site, size_t index) {
    if (entry_allowed(site, index, true)) reinterpret_cast<DriverEntry>(original_driver[caller])(site, index);
}

void enter_passenger(uintptr_t site, size_t index, int seat) {
    if (entry_allowed(site, index, true)) reinterpret_cast<PassengerEntry>(original_passenger)(site, index, seat);
}

template<size_t caller>
bool cycle_candidate(uintptr_t site, size_t index) {
    return reinterpret_cast<CycleCandidate>(original_candidate[caller])(site, index) && entry_allowed(site, index, false);
}

void advance_timed_entry(uintptr_t site) {
    if (active_session(site)) {
        auto& remaining = *reinterpret_cast<int32_t*>(site + entry_ticks_offset);
        auto& target = *reinterpret_cast<int32_t*>(site + entry_target_offset);
        if (remaining > 0 && target >= 0 && !entry_allowed(site, static_cast<size_t>(target), true)) {
            // Use the native cancellation state before the approach or seat/control transition.
            remaining = 0;
            target = -1;
            return;
        }
    }
    reinterpret_cast<TimedEntry>(original_timed_entry)(site);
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

bool initialize_vehicle_entry(const MLApi& api) {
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
