#include <windows.h>
#include "modloader.h"
#include "ownership.hpp"
#include "vehicle_entry.hpp"
#include "package/paid_vehicles/paid_vehicles_api.h"
#include "framework/session_log.hpp"
#include "native_build.hpp"
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using framework::LogLevel;
using native_build::online_offset;
constexpr char mod_id[] = "paid_vehicles";
constexpr uintptr_t native_owned_offset = 0x10F88;
constexpr uintptr_t money_offset = 0x10FE8;
constexpr uintptr_t loaded_strings_offset = 0x3A8;
constexpr uintptr_t collected_strings_offset = 0x3C8;
constexpr uint32_t find_rva = 0xCAB3D0;
constexpr uint32_t insert_rva = 0xCB2E10;
constexpr uint32_t append_rva = 0x1BBBA00;
constexpr uint32_t destroy_string_rva = 0x1BC7B70;
constexpr uint32_t delete_rva = 0x1C0E7A0;
constexpr uintptr_t tree_header_offset = 0x08;
constexpr std::string_view prefix = "paid_vehicles:1:";
constexpr size_t max_id = PV_ITEM_ID_MAX;

struct NativeString {
    const char* data;
    size_t size;
    char storage[16];
};
static_assert(sizeof(NativeString) == 0x20);

struct NativeRange {
    uintptr_t first, end, capacity;
};
static_assert(sizeof(NativeRange) == 0x18);

using FindOwned = uintptr_t (*)(uintptr_t, const char*, size_t);
using InsertString = void (*)(uintptr_t, const NativeString*);
using DestroyString = void (*)(uintptr_t);
using DeleteAllocation = void (*)(uintptr_t, size_t);
using Run = int (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using Apply = void (*)(uintptr_t, uintptr_t, uintptr_t, float, uintptr_t);
using Collect = bool (*)(uintptr_t, uintptr_t, uintptr_t);

FindOwned find_native;
InsertString insert_native, append_native;
DestroyString destroy_native_string;
DeleteAllocation delete_native;
void* original_run;
void* original_apply;
void* original_collect[2];
std::atomic<bool> save_ready{false}, ready{false};

struct Session {
    std::set<std::string, std::less<>> owned;
    uintptr_t site = 0;
    bool restore_failed = false;
    VehicleEntrySession entry;
    uintptr_t gameplay_site = 0;
    uint64_t token = 0;
};
thread_local Session* session;
thread_local uint64_t next_gameplay_token;

bool valid_id(std::string_view id) {
    return !id.empty() && id.size() <= max_id &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == id.npos;
}

bool single_player(uintptr_t site) {
    return site && !*reinterpret_cast<const uint8_t*>(site + online_offset);
}

bool paid_record(std::string_view text) {
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

size_t record_count(NativeRange range) {
    if (range.end < range.first || range.capacity < range.end ||
        (range.end - range.first) % sizeof(NativeString) != 0 ||
        (range.end - range.first) / sizeof(NativeString) > 65'536)
        throw std::runtime_error("Invalid game save string range");
    return (range.end - range.first) / sizeof(NativeString);
}

struct RestoreRange {
    NativeRange& range;
    NativeRange original;
    ~RestoreRange() { range = original; }
};

struct OwnedRange {
    NativeRange range{};
    ~OwnedRange() {
        for (auto row = range.first; row < range.end; row += sizeof(NativeString))
            destroy_native_string(row);
        if (range.first) delete_native(range.first, range.capacity - range.first);
    }
    void append(const NativeString& row) { append_native(reinterpret_cast<uintptr_t>(&range), &row); }
};

int run_site(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f,
             uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j, uintptr_t k, uintptr_t l,
             uintptr_t m, uintptr_t n, uintptr_t o, uintptr_t p, uintptr_t q) {
    if (!save_ready || session)
        return reinterpret_cast<Run>(original_run)(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
    Session current;
    session = &current;
    struct ResetSession { ~ResetSession() { session = nullptr; } } reset;
    return reinterpret_cast<Run>(original_run)(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
}

void apply_saved(uintptr_t site, uintptr_t state, uintptr_t overlay, float scale, uintptr_t origin) {
    const auto apply = reinterpret_cast<Apply>(original_apply);
    if (!session || !single_player(site)) {
        apply(site, state, overlay, scale, origin);
        return;
    }

    *session = {};
    session->site = site;
    auto& range = *reinterpret_cast<NativeRange*>(state + loaded_strings_offset);
    std::vector<NativeString> game_rows;
    bool filtered = false;
    try {
        const auto count = record_count(range);
        game_rows.reserve(count);
        const auto* rows = reinterpret_cast<const NativeString*>(range.first);
        for (size_t i = 0; i < count; ++i) {
            const std::string_view text(rows[i].data, rows[i].size);
            if (!paid_record(text)) {
                game_rows.push_back(rows[i]);
                continue;
            }
            const auto id = text.substr(prefix.size());
            if (!valid_id(id)) throw std::runtime_error("Invalid Paid Vehicles ownership record");
            session->owned.emplace(id);
        }
        filtered = game_rows.size() != count;
    } catch (const std::exception& error) {
        session->restore_failed = true;
        framework::log(LogLevel::error, "ownership", "Unable to read saved equipment: %s", error.what());
    }

    // The stock apply path merges this list into the profile class tree.
    // Other save hooks can borrow this range again while the original runs.
    if (!filtered) {
        apply(site, state, overlay, scale, origin);
        return;
    }
    const RestoreRange restore{range, range};
    const auto start = reinterpret_cast<uintptr_t>(game_rows.data());
    const auto end = start + game_rows.size() * sizeof(NativeString);
    range = {start, end, end};
    apply(site, state, overlay, scale, origin);
}

template<size_t index>
bool collect_saved(uintptr_t site, uintptr_t path, uintptr_t state) {
    const bool result = reinterpret_cast<Collect>(original_collect[index])(site, path, state);
    if (!result || !session || !single_player(site)) return result;
    if (session->restore_failed) return false;

    try {
        auto& range = *reinterpret_cast<NativeRange*>(state + collected_strings_offset);
        const auto count = record_count(range);
        const auto* rows = reinterpret_cast<const NativeString*>(range.first);
        // An earlier version could put these entitlements in the native player profile.
        // Leave those profile records intact and keep them out of new terrain saves.
        OwnedRange filtered;
        bool has_profile_records = false;
        for (size_t i = 0; i < count && !has_profile_records; ++i)
            has_profile_records = paid_record({rows[i].data, rows[i].size});
        if (has_profile_records) {
            for (size_t i = 0; i < count; ++i)
                if (!paid_record({rows[i].data, rows[i].size})) filtered.append(rows[i]);
            std::swap(filtered.range, range);
        }

        if (session->site && session->site != site) return true;
        for (const auto& id : session->owned) {
            const std::string key = std::string(prefix) + id;
            const NativeString row{key.data(), key.size(), {}};
            append_native(reinterpret_cast<uintptr_t>(&range), &row);
        }
        return true;
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "ownership", "Save stopped to preserve equipment: %s", error.what());
        return false;
    }
}

bool contains(uintptr_t set, const char* text, size_t size) {
    const auto found = find_native(set, text, size);
    return found && found != set + tree_header_offset;
}
} // namespace

bool initialize_ownership(const MLApi& api) {
    if (!native_build::supported(api)) return false;
    constexpr uint8_t find_prologue[]{0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xEC,0x28};
    constexpr uint8_t insert_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xEC,0x28};
    constexpr uint8_t append_prologue[]{0x41,0x57,0x41,0x56,0x57,0x56,0x53,0x48,0x83,0xec,0x30,0x48,0x8b,0x71,0x08};
    constexpr uint8_t destroy_prologue[]{0x48,0x8b,0x01,0x48,0x83,0xc1,0x10,0x48,0x39,0xc8,0x74,0x0c};
    constexpr uint8_t delete_prologue[]{0xe9,0xdb,0xff,0xff,0xff};
    if (std::memcmp(api.game + find_rva, find_prologue, sizeof find_prologue) != 0 ||
        std::memcmp(api.game + insert_rva, insert_prologue, sizeof insert_prologue) != 0 ||
        std::memcmp(api.game + append_rva, append_prologue, sizeof append_prologue) != 0 ||
        std::memcmp(api.game + destroy_string_rva, destroy_prologue, sizeof destroy_prologue) != 0 ||
        std::memcmp(api.game + delete_rva, delete_prologue, sizeof delete_prologue) != 0) {
        framework::log(LogLevel::error, "ownership", "Native save ownership signature changed");
        return false;
    }
    find_native = reinterpret_cast<FindOwned>(api.game + find_rva);
    insert_native = reinterpret_cast<InsertString>(api.game + insert_rva);
    append_native = reinterpret_cast<InsertString>(api.game + append_rva);
    destroy_native_string = reinterpret_cast<DestroyString>(api.game + destroy_string_rva);
    delete_native = reinterpret_cast<DeleteAllocation>(api.game + delete_rva);
    save_ready = api.HookCall(mod_id, 0x930614, 0x909040, reinterpret_cast<void*>(&run_site), &original_run) &&
        api.HookCall(mod_id, 0xF71224, 0x1092A30, reinterpret_cast<void*>(&apply_saved), &original_apply) &&
        api.HookCall(mod_id, 0x1090DCA, 0x108BBA0, reinterpret_cast<void*>(&collect_saved<0>), &original_collect[0]) &&
        api.HookCall(mod_id, 0x10914A3, 0x108BBA0, reinterpret_cast<void*>(&collect_saved<1>), &original_collect[1]);
    if (!save_ready) framework::log(LogLevel::error, "ownership", "A required save hook was rejected");
    return save_ready;
}

void enable_ownership() {
    ready = true;
}

bool ownership_active(uintptr_t site) {
    return ready && session && !session->restore_failed && single_player(site) &&
           (!session->site || session->site == site);
}

void observe_vehicle_entry_site(uintptr_t site) {
    if (session && !session->gameplay_site && !session->restore_failed && (!session->site || session->site == site) &&
        single_player(site)) {
        session->gameplay_site = site;
        session->token = ++next_gameplay_token;
    }
    if (session && !session->entry.site && ownership_active(site)) session->entry.site = site;
}

uint64_t gameplay_session_token(uintptr_t site) {
    return session && site && session->gameplay_site == site && !session->restore_failed && single_player(site)
        ? session->token : 0;
}

VehicleEntrySession* vehicle_entry_session(uintptr_t site) {
    return session && site && session->entry.site == site && ownership_active(site) ? &session->entry : nullptr;
}

bool owns_vehicle(uintptr_t site, std::string_view id) {
    return ownership_active(site) && valid_id(id) && session->owned.find(id) != session->owned.end();
}

bool set_vehicle_owned(uintptr_t site, std::string_view id, bool owned) {
    if (!ownership_active(site) || !valid_id(id)) return false;
    if (!owned) {
        const auto found = session->owned.find(id);
        if (found != session->owned.end()) session->owned.erase(found);
        return true;
    }

    try {
        const auto set = site + native_owned_offset;
        // Unlike the saved entitlement, the plain ID belongs to native dispatch.
        std::array<char, max_id + 1> key{};
        std::memcpy(key.data(), id.data(), id.size());
        if (!contains(set, key.data(), id.size())) {
            const NativeString row{key.data(), id.size(), {}};
            insert_native(set, &row);
            if (!contains(set, key.data(), id.size())) return false;
        }
        session->owned.emplace(id);
        session->site = site;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::optional<double> vehicle_balance(uintptr_t site) {
    if (!ownership_active(site)) return {};
    double amount = *reinterpret_cast<const double*>(site + money_offset);
    if (!std::isfinite(amount)) return {};
    return amount;
}

PurchaseResult buy_vehicle(uintptr_t site, std::string_view id, int price) {
    const auto balance = vehicle_balance(site);
    if (!balance || !valid_id(id) || price <= 0) return PurchaseResult::unavailable;
    if (owns_vehicle(site, id)) return PurchaseResult::owned;
    if (*balance < price) return PurchaseResult::insufficient_funds;

    if (!set_vehicle_owned(site, id, true)) {
        framework::log(LogLevel::error, "ownership", "Unable to record purchase of %.*s",
                       static_cast<int>(id.size()), id.data());
        return PurchaseResult::unavailable;
    }
    *reinterpret_cast<double*>(site + money_offset) = *balance - price;
    framework::log(LogLevel::info, "ownership", "Purchased %.*s for %d",
                   static_cast<int>(id.size()), id.data(), price);
    return PurchaseResult::bought;
}
