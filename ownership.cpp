#include <windows.h>
#include "modloader.h"
#include "ownership.hpp"
#include "new_save.hpp"
#include "linked_runs.hpp"
#include "framework/release_features.hpp"
#include "station.hpp"
#include "vehicle_entry.hpp"
#include "vehicle_cleanup.hpp"
#include "package/paid_vehicles/paid_vehicles_api.h"
#include "framework/cash_control_api.h"
#include "framework/session_log.hpp"
#include "native_build.hpp"
#include "native_machines.hpp"
#include "native_site.hpp"
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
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
constexpr uint32_t station_return_refusal_rva = 0x1050CA0;
constexpr uint8_t station_return_refusal_prologue[]{0x53,0x48,0x83,0xec,0x30,0x48,0x8b,0x81,0x18,0x51,0x01,0x00,0x89,0xd3};
constexpr uint32_t saved_spawn_rva = 0x104FFF0;
constexpr uint8_t saved_spawn_prologue[]{0x48,0x8b,0x81,0x30,0x5b,0x01,0x00,0x48,0x81,0xc1,0x28,0x5b,0x01,0x00};
constexpr uint32_t vehicle_player_rva = 0xCE9BC0;
constexpr uint8_t vehicle_player_prologue[]{0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xec,0x40,0x48,0x89,0xcf};
constexpr uintptr_t tree_header_offset = 0x08;
constexpr uintptr_t tree_first_offset = 0x18;
constexpr uintptr_t tree_last_offset = 0x20;
constexpr uintptr_t tree_size_offset = 0x28;
constexpr uintptr_t node_string_offset = 0x20;
constexpr size_t class_node_size = 0x40;
constexpr std::string_view prefix = "paid_vehicles:1:";
constexpr std::string_view map_prefix = "paid_vehicles:2:";
constexpr std::string_view profile_prefix = "paid_vehicles:profile1:";
constexpr std::string_view group_prefix = "paid_vehicles:group1:";
constexpr std::string_view deployment_prefix = "paid_vehicles:deploy1:";
constexpr std::string_view sale_prefix = "paid_vehicles:sold1:";
constexpr std::string_view snapshot_prefix = "paid_vehicles:deployed1:";
// This fleet lives in the terrain record. A separate key keeps it independent of
// the map path and distinct from the profile/map keys used by older saves.
constexpr char save_ownership_scope[] = "73617665";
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
using LoadSite = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using FinishProfile = uintptr_t (*)(uintptr_t);
using TreeNeighbor = uintptr_t (*)(uintptr_t);
using UnlinkNode = uintptr_t (*)(uintptr_t, uintptr_t);

FindOwned find_native;
InsertString insert_native, append_native;
DestroyString destroy_native_string;
DeleteAllocation delete_native;
void* original_run;
void* original_apply;
void* original_collect[2];
void* original_site_load;
void* original_finish_profile;
TreeNeighbor next_node, previous_node;
UnlinkNode unlink_node;
const char* (*station_return_refusal)(uintptr_t, uint32_t, uint32_t);
bool (*remove_sold_vehicle)(uintptr_t, uint32_t);
uintptr_t (*read_deployed_model)(uintptr_t, size_t);
bool (*is_saved_spawn)(uintptr_t, size_t);
int32_t (*vehicle_player)(uintptr_t, size_t);
std::atomic<bool> save_ready{false}, ready{false};

struct Deployment {
    uint64_t revision = 0;
    std::string map;
    std::string record;
    bool sold = false;
};

struct ObservedVehicle {
    uintptr_t machine;
    std::string model;
    bool stale;
};

struct Session {
    std::map<std::string, std::set<std::string, std::less<>>, std::less<>> owned;
    std::optional<std::string> scope;
    std::filesystem::path map;
    std::string group;
    std::optional<linked_runs::Run> run;
    bool native_launch = false;
    bool resumed = false;
    bool profile_loaded = false;
    bool profile_fleet_initialized = false;
    bool group_initialized = false;
    bool deployments_loaded = false;
    bool roster_observed = false;
    uint64_t next_cleanup_attempt = 0;
    std::map<std::string, Deployment, std::less<>> deployments;
    std::map<std::string, uint64_t, std::less<>> saved_deployments;
    std::vector<std::string> deferred_linked_records;
    std::map<size_t, ObservedVehicle> observed;
    bool scope_unavailable = false;
    uintptr_t site = 0;
    bool restore_failed = false;
    bool starting_fleet_initialized = false;
    bool fresh_settings = false;
    std::optional<SaveVehicleSettings> save_settings;
    std::map<std::string, bool, std::less<>> starting_equipment;
    int resale_percentage = default_resale_percentage;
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
    return text.substr(0, prefix.size()) == prefix || text.substr(0, map_prefix.size()) == map_prefix ||
           text.substr(0, profile_prefix.size()) == profile_prefix ||
           text.substr(0, group_prefix.size()) == group_prefix ||
           text.substr(0, deployment_prefix.size()) == deployment_prefix ||
           text.substr(0, sale_prefix.size()) == sale_prefix ||
           text.substr(0, snapshot_prefix.size()) == snapshot_prefix ||
           text.substr(0, vehicle_settings_prefix.size()) == vehicle_settings_prefix ||
           text.substr(0, linked_runs::record_prefix.size()) == linked_runs::record_prefix;
}

const std::string& fleet_scope() {
    return session->run ? session->run->id : session->group;
}

bool map_key(std::string_view key) {
    return !key.empty() && key.size() % 2 == 0 && key.find_first_not_of("0123456789abcdef") == key.npos;
}

std::string_view take_field(std::string_view& record) {
    const auto separator = record.find(':');
    if (separator == record.npos) return {};
    const auto field = record.substr(0, separator);
    record.remove_prefix(separator + 1);
    return field;
}

bool deployment_revision(std::string_view field, uint64_t& revision) {
    if (field.empty()) return false;
    const auto end = field.data() + field.size();
    const auto result = std::from_chars(field.data(), end, revision);
    return result.ec == std::errc{} && result.ptr == end && revision != 0;
}

bool restore_deployment(std::string_view text) {
    text.remove_prefix(snapshot_prefix.size());
    const auto group = take_field(text);
    const auto model = take_field(text);
    uint64_t revision;
    if (!valid_ownership_group(group) || !valid_id(model) || !deployment_revision(text, revision)) return false;
    return session->saved_deployments.emplace(std::string(group) + ':' + std::string(model), revision).second;
}

bool restore_entitlement(std::string_view text) {
    std::string_view scope;
    if (text.substr(0, map_prefix.size()) == map_prefix) {
        text.remove_prefix(map_prefix.size());
        const auto separator = text.find(':');
        if (separator == text.npos) return false;
        scope = text.substr(0, separator);
        if (!map_key(scope)) return false;
        text.remove_prefix(separator + 1);
    } else {
        text.remove_prefix(prefix.size());
    }
    if (!valid_id(text)) return false;
    session->owned[std::string(scope)].emplace(text);
    return true;
}

std::string map_ownership_scope(const std::filesystem::path& map) {
    // Use the canonical profile and map directory names. Encode the key so
    // save records support Unicode names and have an unambiguous delimiter.
    const auto directory = map.parent_path();
    const auto key = (directory.parent_path().parent_path().filename() / directory.filename()).generic_u8string();
    constexpr char hex[] = "0123456789abcdef";
    std::string scope;
    scope.reserve(2 * key.size());
    for (const unsigned char byte : key) {
        scope.push_back(hex[byte >> 4]);
        scope.push_back(hex[byte & 0xf]);
    }
    return scope;
}

bool prepare_ownership_scope(uintptr_t site) {
    if (session->scope_unavailable) return false;
    if (session->scope) return true;
    try {
        const auto filename = pricing_site::native_filename(site);
        const auto map = pricing_site::local_map(filename, pricing_site::local_root());
        const auto& settings = session->save_settings;
        MapPricing pricing;
        std::vector<std::string> warnings;
        if (!settings || !settings->resale_percentage) {
            const auto path = map.empty() ? pricing_site::site_pricing_path(filename) : map_pricing_path(map);
            pricing = read_map_pricing(path, warnings);
        }
        session->resale_percentage = settings && settings->resale_percentage
            ? *settings->resale_percentage : pricing.resale_percentage;
        if (settings) {
            session->scope = settings->isolate ? save_ownership_scope : "";
            session->map = map;
            session->entry.restrict_unowned = !settings->allow_unowned;
            session->site = site;
            return true;
        }
        if (!map.empty() && !pricing.editable) throw std::runtime_error(warnings.front());
        session->scope = !map.empty() && pricing.map_only_ownership ? map_ownership_scope(map) : std::string{};
        session->map = map;
        session->entry.restrict_unowned = !map.empty() && pricing.restrict_unowned_vehicle_access;
        if constexpr (framework::release_features::linked_maps) {
            if (!map.empty()) session->group = pricing.ownership_group;
            if (session->run && session->run->group != session->group) session->run.reset();
        }
        session->site = site;
        return true;
    } catch (const std::exception& error) {
        session->scope_unavailable = true;
        framework::log(LogLevel::error, "ownership", "Unable to read the map's ownership setting: %s", error.what());
        return false;
    }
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
    current.native_launch = true;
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

    const bool native_launch = session->native_launch;
    auto fresh_settings = session->fresh_settings ? std::move(session->save_settings) : std::nullopt;
    auto starting_equipment = std::move(session->starting_equipment);
    *session = {};
    session->native_launch = native_launch;
    session->resumed = !fresh_settings;
    session->site = site;
    session->starting_fleet_initialized = !fresh_settings;
    session->fresh_settings = fresh_settings.has_value();
    session->save_settings = std::move(fresh_settings);
    if (session->fresh_settings) session->starting_equipment = std::move(starting_equipment);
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
            if (session->fresh_settings) continue;
            // A terrain snapshot must never replace current profile ownership.
            if (text.substr(0, vehicle_settings_prefix.size()) == vehicle_settings_prefix) {
                if (auto settings = decode_vehicle_settings(text); settings && !session->save_settings)
                    session->save_settings = std::move(settings);
                else session->restore_failed = true;
            } else if (text.substr(0, snapshot_prefix.size()) == snapshot_prefix) {
                if constexpr (framework::release_features::linked_maps) {
                    if (!restore_deployment(text)) session->restore_failed = true;
                } else session->deferred_linked_records.emplace_back(text);
            } else if (text.substr(0, linked_runs::record_prefix.size()) == linked_runs::record_prefix) {
                if constexpr (framework::release_features::linked_maps) {
                    if (auto run = linked_runs::decode(text); run && !session->run) session->run = std::move(run);
                    else session->restore_failed = true;
                } else session->deferred_linked_records.emplace_back(text);
            } else if (text.substr(0, profile_prefix.size()) != profile_prefix &&
                       text.substr(0, group_prefix.size()) != group_prefix &&
                       text.substr(0, deployment_prefix.size()) != deployment_prefix &&
                       text.substr(0, sale_prefix.size()) != sale_prefix && !restore_entitlement(text))
                session->restore_failed = true;
        }
        filtered = game_rows.size() != count;
        if (session->restore_failed)
            framework::log(LogLevel::error, "ownership", "Invalid Paid Vehicles ownership record");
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
        if (session->save_settings) {
            const auto text = encode_vehicle_settings(*session->save_settings);
            const NativeString row{text.data(), text.size(), {}};
            append_native(reinterpret_cast<uintptr_t>(&range), &row);
        }
        for (const auto& [scope, equipment] : session->owned) {
            const auto record_prefix = scope.empty() ? std::string(prefix) : std::string(map_prefix) + scope + ':';
            for (const auto& id : equipment) {
                const auto key = record_prefix + id;
                const NativeString row{key.data(), key.size(), {}};
                append_native(reinterpret_cast<uintptr_t>(&range), &row);
            }
        }
        for (const auto& [key, revision] : session->saved_deployments) {
            if (!revision) continue;
            const auto text = std::string(snapshot_prefix) + key + ':' + std::to_string(revision);
            const NativeString row{text.data(), text.size(), {}};
            append_native(reinterpret_cast<uintptr_t>(&range), &row);
        }
        if constexpr (framework::release_features::linked_maps) {
            if (session->run) {
                const auto text = linked_runs::encode(*session->run);
                const NativeString row{text.data(), text.size(), {}};
                append_native(reinterpret_cast<uintptr_t>(&range), &row);
            }
        } else {
            for (const auto& text : session->deferred_linked_records) {
                const NativeString row{text.data(), text.size(), {}};
                append_native(reinterpret_cast<uintptr_t>(&range), &row);
            }
        }
        return true;
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "ownership", "Save stopped to preserve equipment: %s", error.what());
        return false;
    }
}

uintptr_t class_node(uintptr_t set, const char* text, size_t size) {
    const auto found = find_native(set, text, size);
    return found == set + tree_header_offset ? 0 : found;
}

bool ensure_class(uintptr_t set, std::string_view key) {
    if (class_node(set, key.data(), key.size())) return true;
    const NativeString row{key.data(), key.size(), {}};
    insert_native(set, &row);
    return class_node(set, key.data(), key.size()) != 0;
}

enum class ProfileOwnership { missing, unowned, owned, invalid };

std::string profile_record(std::string_view id, bool owned) {
    auto key = session->group.empty() ? std::string(profile_prefix) : std::string(group_prefix) + fleet_scope() + ':';
    key += id;
    key += owned ? ":1" : ":0";
    return key;
}

ProfileOwnership profile_ownership(uintptr_t site, std::string_view id) {
    const auto set = site + native_owned_offset;
    auto key = profile_record(id, true);
    const auto owned = class_node(set, key.data(), key.size());
    key.back() = '0';
    const auto unowned = class_node(set, key.data(), key.size());
    if (owned && unowned) return ProfileOwnership::invalid;
    if (owned) return ProfileOwnership::owned;
    return unowned ? ProfileOwnership::unowned : ProfileOwnership::missing;
}

bool has_legacy_ordinary_ownership(std::string_view id) {
    const auto fleet = session->owned.find("");
    return fleet != session->owned.end() && fleet->second.count(id) != 0;
}

void remove_class(uintptr_t set, uintptr_t node) {
    const auto removed = unlink_node(node, set + tree_header_offset);
    destroy_native_string(removed + node_string_offset);
    delete_native(removed, class_node_size);
    --*reinterpret_cast<size_t*>(set + tree_size_offset);
}

bool set_profile_vehicle_owned(uintptr_t site, std::string_view id, bool owned) {
    const auto set = site + native_owned_offset;
    const auto desired = profile_record(id, owned);
    auto old = desired;
    old.back() = owned ? '0' : '1';
    const auto existing = class_node(set, old.data(), old.size());
    if (class_node(set, desired.data(), desired.size())) return !existing;

    // A sale leaves an unowned record so an old terrain save cannot grant the item again.
    char* state = nullptr;
    if (existing) {
        const auto& name = *reinterpret_cast<const NativeString*>(existing + node_string_offset);
        const auto node_key = [](uintptr_t node) {
            const auto& key = *reinterpret_cast<const NativeString*>(node + node_string_offset);
            return std::string_view(key.data, key.size);
        };
        const auto first = *reinterpret_cast<const uintptr_t*>(set + tree_first_offset);
        const auto last = *reinterpret_cast<const uintptr_t*>(set + tree_last_offset);
        if ((existing != first && node_key(previous_node(existing)) >= desired) ||
            (existing != last && node_key(next_node(existing)) <= desired)) return false;
        state = const_cast<char*>(name.data) + name.size - 1;
    }

    uintptr_t added_class = 0;
    const std::string plain(id);
    try {
        if (owned && !class_node(set, plain.data(), plain.size())) {
            const NativeString row{plain.data(), plain.size(), {}};
            insert_native(set, &row);
            added_class = class_node(set, plain.data(), plain.size());
            if (!added_class) return false;
        }
        if (state) {
            *state = desired.back();
            return true;
        }
        if (ensure_class(set, desired)) return true;
    } catch (const std::exception&) {}
    if (added_class) remove_class(set, added_class);
    return false;
}

bool load_group_deployments(uintptr_t site) {
    if (session->deployments_loaded) return true;
    if (!next_node || !unlink_node || !session->profile_loaded) return false;

    const auto set = site + native_owned_offset;
    const auto first = *reinterpret_cast<const uintptr_t*>(set + tree_first_offset);
    const auto last = *reinterpret_cast<const uintptr_t*>(set + tree_last_offset);
    const auto header = set + tree_header_offset;
    const auto group_key = std::string(deployment_prefix) + fleet_scope() + ':';
    const auto sale_key = std::string(sale_prefix) + fleet_scope() + ':';
    decltype(session->deployments) records;
    size_t visited = 0;
    for (auto node = first; node && node != header; node = next_node(node)) {
        if (++visited > 65'536) return false;
        const auto& key = *reinterpret_cast<const NativeString*>(node + node_string_offset);
        const std::string_view record(key.data, key.size);
        if (record.substr(0, sale_key.size()) == sale_key) {
            const auto id = record.substr(sale_key.size());
            if (!valid_id(id)) return false;
            records[std::string(id)].sold = true;
        } else if (record.substr(0, group_key.size()) == group_key) {
            auto fields = record.substr(group_key.size());
            const auto id = take_field(fields);
            const auto generation = take_field(fields);
            uint64_t revision;
            if (!valid_id(id) || !deployment_revision(generation, revision) ||
                (fields != "-" && !map_key(fields))) return false;
            auto& deployment = records[std::string(id)];
            if (deployment.revision) return false;
            deployment.revision = revision;
            if (fields != "-") deployment.map = fields;
            deployment.record = record;
        }
        if (node == last) break;
    }
    session->deployments.swap(records);
    session->deployments_loaded = true;
    return true;
}

bool record_group_deployment(uintptr_t site, std::string_view id, std::string_view map, bool sale = false) {
    if (!load_group_deployments(site)) return false;
    auto& previous = session->deployments.try_emplace(std::string(id)).first->second;
    if (previous.revision == UINT64_MAX) return false;
    const auto revision = previous.revision + 1;
    auto scope_and_id = fleet_scope() + ':' + std::string(id);
    Deployment updated{revision, std::string(map), std::string(deployment_prefix) + scope_and_id + ':' +
        std::to_string(revision) + ':' + (map.empty() ? "-" : std::string(map)), previous.sold || sale};
    // Keep the sale marker when a later dispatch replaces the deployment record.
    const auto sale_record = sale && !previous.sold ? std::string(sale_prefix) + scope_and_id : std::string{};
    // Allocate the terrain receipt before changing the profile. An obsolete receipt
    // never supersedes the profile's revision when an older terrain save is opened.
    auto receipt = map.empty() ? session->saved_deployments.end() :
        session->saved_deployments.try_emplace(std::move(scope_and_id), 0).first;
    const auto set = site + native_owned_offset;
    const auto old_node = previous.record.empty() ? 0 : class_node(set, previous.record.data(), previous.record.size());
    if (!ensure_class(set, updated.record)) {
        if (receipt != session->saved_deployments.end() && !receipt->second) session->saved_deployments.erase(receipt);
        return false;
    }
    if (sale && ((!sale_record.empty() && !ensure_class(set, sale_record)) || !set_vehicle_owned(site, id, false))) {
        if (!sale_record.empty()) {
            if (const auto node = class_node(set, sale_record.data(), sale_record.size())) remove_class(set, node);
        }
        remove_class(set, class_node(set, updated.record.data(), updated.record.size()));
        return false;
    }
    if (old_node) remove_class(set, old_node);
    previous = std::move(updated);
    if (receipt != session->saved_deployments.end()) receipt->second = revision;
    return true;
}

bool local_saved_vehicle(uintptr_t site, size_t slot) {
    return is_saved_spawn && vehicle_player && is_saved_spawn(site, slot) &&
           vehicle_player(site, slot) == static_cast<int32_t>(native_machines::local_player(site));
}

bool authored_starter(uintptr_t site, size_t slot, uintptr_t metadata) {
    return native_machines::starts_owned(metadata) && !is_saved_spawn(site, slot);
}

void reconcile_group_vehicles(uintptr_t site) {
    const auto roster = native_machines::roster(site);
    const auto models = native_machines::models(site);
    if (!roster.valid() || !models.valid() || roster.size() > INT32_MAX) return;
    auto& observed = session->observed;
    std::set<std::string, std::less<>> departed, deployed_here;
    for (auto it = observed.begin(); it != observed.end();) {
        auto& vehicle = it->second;
        if (roster.at(it->first) != vehicle.machine ||
            native_machines::model_id(models.at(it->first), max_id) != vehicle.model) {
            if (!vehicle.stale) departed.insert(vehicle.model);
            it = observed.erase(it);
            continue;
        }
        if (!vehicle.stale) deployed_here.insert(vehicle.model);
        ++it;
    }

    for (size_t slot = 0; slot < roster.size(); ++slot) {
        const auto machine = roster.at(slot);
        if (!machine || observed.count(slot)) continue;
        const auto metadata = models.at(slot);
        const bool starter = authored_starter(site, slot, metadata);
        if (!starter && !local_saved_vehicle(site, slot)) continue;
        const auto id = native_machines::model_id(metadata, max_id);
        if (starter) {
            const auto sale = session->deployments.find(id);
            if (sale != session->deployments.end() && sale->second.sold &&
                station_equipment_kind(id) == EquipmentKind::vehicle)
                observed.emplace(slot, ObservedVehicle{machine, std::string(id), true});
            continue;
        }
        if (!valid_id(id) || station_equipment_kind(id) != EquipmentKind::vehicle) continue;
        const auto ownership = profile_ownership(site, id);
        if (ownership != ProfileOwnership::owned && ownership != ProfileOwnership::unowned) continue;
        const auto previous = session->deployments.find(id);
        const auto receipt_key = fleet_scope() + ':' + std::string(id);
        const auto receipt = session->saved_deployments.find(receipt_key);
        // The first visit can import a vehicle from a terrain save that predates receipts.
        const bool first_revision = previous != session->deployments.end() && previous->second.revision == 1 &&
                                    receipt == session->saved_deployments.end();
        const bool current = previous != session->deployments.end() && previous->second.map == *session->scope &&
            (first_revision || (receipt != session->saved_deployments.end() && receipt->second == previous->second.revision));
        bool stale = ownership == ProfileOwnership::unowned || deployed_here.count(id);
        if (!stale && !current) {
            const bool new_delivery = session->roster_observed;
            const bool legacy = previous == session->deployments.end() || !previous->second.revision;
            if (new_delivery || legacy) {
                if (!record_group_deployment(site, id, *session->scope))
                    throw std::runtime_error("Unable to record linked vehicle deployment");
                framework::log(LogLevel::info, "ownership", "Recorded linked vehicle %.*s on the active map",
                               static_cast<int>(id.size()), id.data());
            } else {
                stale = true;
            }
        }
        if (!stale && current && first_revision) session->saved_deployments.emplace(receipt_key, 1);
        observed.emplace(slot, ObservedVehicle{machine, std::string(id), stale});
        if (!stale) deployed_here.emplace(id);
    }
    session->roster_observed = true;

    for (const auto& id : departed) {
        const auto previous = session->deployments.find(id);
        if (!deployed_here.count(id) && previous != session->deployments.end() &&
            previous->second.map == *session->scope && !record_group_deployment(site, id, {}))
            framework::log(LogLevel::warning, "ownership", "Unable to record the return of %s", id.c_str());
    }

    const auto now = GetTickCount64();
    if (now < session->next_cleanup_attempt) return;
    session->next_cleanup_attempt = now + 1000;
    for (const auto& [slot, vehicle] : observed) {
        if (!vehicle.stale || native_machines::roster(site).at(slot) != vehicle.machine ||
            (!local_saved_vehicle(site, slot) && !authored_starter(site, slot, models.at(slot)))) continue;
        if (remove_stale_linked_vehicle(site, static_cast<uint32_t>(slot)))
            framework::log(LogLevel::info, "ownership", "Removed stale linked vehicle %s", vehicle.model.c_str());
    }
}

bool grant_starting_item(uintptr_t site, std::string_view id) {
    if (session->scope->empty() || !session->group.empty()) {
        const auto status = profile_ownership(site, id);
        if (status != ProfileOwnership::missing) return status == ProfileOwnership::owned;
        if (session->scope->empty() && has_legacy_ordinary_ownership(id)) return true;
    } else if (owns_vehicle(site, id)) {
        return true;
    }
    if (!set_vehicle_owned(site, id, true)) {
        framework::log(LogLevel::error, "ownership", "Unable to grant starting equipment %.*s",
                       static_cast<int>(id.size()), id.data());
        return false;
    }
    framework::log(LogLevel::info, "ownership", "Granted starting equipment %.*s",
                   static_cast<int>(id.size()), id.data());
    return true;
}

void grant_starter_loadout(uintptr_t site, std::string_view model, std::string_view attachment) {
    if (!valid_id(model) || station_equipment_kind(model) != EquipmentKind::vehicle ||
        !grant_starting_item(site, model)) return;
    if (valid_id(attachment) && station_equipment_kind(attachment) == EquipmentKind::attachment)
        grant_starting_item(site, attachment);
}

void grant_starting_fleet(uintptr_t site) {
    if (session->starting_fleet_initialized || session->fresh_settings) return;
    session->starting_fleet_initialized = true;

    const auto& selections = session->starting_equipment;
    const auto omitted = [&](std::string_view id) {
        const auto selected = selections.find(id);
        return selected != selections.end() && !selected->second;
    };
    const auto placed = native_machines::roster(site);
    const auto models = native_machines::models(site);
    for (size_t slot = 0; slot < placed.size(); ++slot) {
        const auto metadata = models.at(slot);
        if (!placed.at(slot) || !native_machines::starts_owned(metadata)) continue;
        const auto id = native_machines::model_id(metadata, max_id);
        if (omitted(id)) continue;
        const auto choice = native_machines::model_id(metadata + native_machines::placed_attachment_choice_offset, max_id);
        const auto fitted = native_machines::model_id(metadata + native_machines::placed_attachment_model_offset, max_id);
        const auto attachment = fitted.empty() ? authored_vehicle_attachment(id, choice) : fitted;
        grant_starter_loadout(site, id, omitted(attachment) ? std::string_view{} : attachment);
    }
    for (const auto& [id, start_owned] : selections) {
        if (!start_owned || station_equipment_kind(id) == EquipmentKind::none ||
            !station_equipment_dispatchable(id) || owns_vehicle(site, id)) continue;
        if (!set_vehicle_owned(site, id, true))
            framework::log(LogLevel::error, "ownership", "Unable to grant selected starting equipment %s", id.c_str());
    }
    session->starting_equipment.clear();
}

void grant_linked_starters(uintptr_t site) {
    namespace fs = std::filesystem;
    const auto sites = session->map.parent_path().parent_path();
    const auto root = pricing_site::local_root();
    std::error_code error;
    for (fs::directory_iterator entry(sites, error), end; !error && entry != end; entry.increment(error)) {
        try {
            auto filename = entry->path() / entry->path().filename();
            filename += L".toml";
            const auto map = pricing_site::local_map(filename, root);
            if (map.empty() || map.parent_path().parent_path() != sites) continue;
            std::vector<std::string> warnings;
            const auto pricing = read_map_pricing(map_pricing_path(map), warnings);
            if (!pricing.editable || !pricing.map_only_ownership || pricing.ownership_group != session->group) continue;
            for (const auto& starter : read_authored_starters(map)) {
                const auto model = authored_vehicle_model(starter.machine);
                grant_starter_loadout(site, model, authored_vehicle_attachment(model, starter.attachment));
            }
        } catch (const std::exception& error) {
            framework::log(LogLevel::warning, "ownership", "Unable to read a linked starter loadout: %s", error.what());
        }
    }
}

void initialize_group_fleet(uintptr_t site) {
    if (session->group_initialized) return;
    session->group_initialized = true;
    const auto fleet = session->owned.find(*session->scope);
    if (!session->run && fleet != session->owned.end()) {
        for (const auto& id : fleet->second) {
            if (profile_ownership(site, id) != ProfileOwnership::missing) continue;
            if (!set_vehicle_owned(site, id, true))
                framework::log(LogLevel::error, "ownership", "Unable to import map-owned vehicle %s into its group", id.c_str());
        }
    }
    grant_starting_fleet(site);
    grant_linked_starters(site);
}

void initialize_ordinary_fleet(uintptr_t site) {
    if (session->profile_fleet_initialized) return;
    session->profile_fleet_initialized = true;
    const auto legacy = session->owned.find("");
    if (legacy != session->owned.end()) {
        for (const auto& id : legacy->second) {
            if (profile_ownership(site, id) == ProfileOwnership::missing && !set_vehicle_owned(site, id, true))
                framework::log(LogLevel::warning, "ownership", "Could not import ordinary equipment %s", id.c_str());
        }
    }
    grant_starting_fleet(site);
}

uintptr_t finish_ownership_profile(uintptr_t path) {
    const auto result = reinterpret_cast<FinishProfile>(original_finish_profile)(path);
    if (session) session->profile_loaded = true;
    return result;
}

void load_site_with_starting_fleet(uintptr_t site, uintptr_t settings, uintptr_t source, uintptr_t progress) {
    if (ready && session && session->native_launch) {
        if (auto selection = take_new_save_vehicle_settings()) {
            session->save_settings = std::move(selection->settings);
            session->starting_equipment = std::move(selection->starting_equipment);
            session->fresh_settings = true;
            session->site = site;
        }
    }
    reinterpret_cast<LoadSite>(original_site_load)(site, settings, source, progress);
    if (session) session->fresh_settings = false;
    // Group starting vehicles are granted after the native profile has loaded.
    if (single_player(site) && !*reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) &&
        !*reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset)) {
        if constexpr (framework::release_features::linked_maps) {
            if (ready && session && session->native_launch && !session->resumed && !session->run &&
                !session->restore_failed && prepare_ownership_scope(site) && !session->group.empty()) {
                try {
                    session->run = linked_runs::take_pending(session->map, session->group);
                    if (!session->run) session->run = linked_runs::create(session->map, session->group);
                } catch (const std::exception& error) {
                    session->restore_failed = true;
                    framework::log(LogLevel::error, "ownership", "Could not create a linked save: %s", error.what());
                }
            }
        }
        if (ownership_active(site)) grant_starting_fleet(site);
    }
}

double* active_balance(uintptr_t site) {
    if (!ownership_active(site)) return nullptr;
    auto module = GetModuleHandleW(L"cash_control.dll");
    if (!module) module = GetModuleHandleW(L"cash_control.1.dll");
    if (module) {
        const auto get_api = reinterpret_cast<CCGetCashApiFn>(GetProcAddress(module, "CCGetCashApi"));
        const auto* cash = get_api ? get_api(CC_CASH_API_V1) : nullptr;
        if (cash && cash->version == CC_CASH_API_V1 && cash->size >= sizeof(CCCashApi) && cash->balance_slot) {
            double* amount = nullptr;
            const auto result = cash->balance_slot(site, &amount);
            if (result != CC_CASH_UNMANAGED)
                return result == CC_CASH_ACTIVE && amount && std::isfinite(*amount) ? amount : nullptr;
        }
    }
    auto* amount = reinterpret_cast<double*>(site + money_offset);
    return std::isfinite(*amount) ? amount : nullptr;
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
    using native_machines::placed_model_rva;
    using native_machines::placed_model_prologue;
    if (std::memcmp(api.game + placed_model_rva, placed_model_prologue, sizeof placed_model_prologue) == 0)
        read_deployed_model = reinterpret_cast<decltype(read_deployed_model)>(api.game + placed_model_rva);
    else framework::log(LogLevel::error, "ownership", "Native deployed equipment model signature changed");
    using native_machines::remove_vehicle_rva;
    using native_machines::remove_vehicle_prologue;
    if (std::memcmp(api.game + station_return_refusal_rva, station_return_refusal_prologue,
                    sizeof station_return_refusal_prologue) == 0 &&
        std::memcmp(api.game + remove_vehicle_rva, remove_vehicle_prologue, sizeof remove_vehicle_prologue) == 0) {
        station_return_refusal = reinterpret_cast<decltype(station_return_refusal)>(api.game + station_return_refusal_rva);
        remove_sold_vehicle = reinterpret_cast<decltype(remove_sold_vehicle)>(api.game + remove_vehicle_rva);
    } else {
        framework::log(LogLevel::error, "ownership", "Native Station return signature changed");
    }
    if constexpr (framework::release_features::linked_maps) {
        if (std::memcmp(api.game + saved_spawn_rva, saved_spawn_prologue, sizeof saved_spawn_prologue) == 0 &&
            std::memcmp(api.game + vehicle_player_rva, vehicle_player_prologue, sizeof vehicle_player_prologue) == 0) {
            is_saved_spawn = reinterpret_cast<decltype(is_saved_spawn)>(api.game + saved_spawn_rva);
            vehicle_player = reinterpret_cast<decltype(vehicle_player)>(api.game + vehicle_player_rva);
        } else framework::log(LogLevel::error, "ownership", "Linked vehicle deployment signatures changed");
    }
    save_ready = api.HookCall(mod_id, 0x930614, 0x909040, reinterpret_cast<void*>(&run_site), &original_run) &&
        api.HookCall(mod_id, 0xF71224, 0x1092A30, reinterpret_cast<void*>(&apply_saved), &original_apply) &&
        api.HookCall(mod_id, 0x1090DCA, 0x108BBA0, reinterpret_cast<void*>(&collect_saved<0>), &original_collect[0]) &&
        api.HookCall(mod_id, 0x10914A3, 0x108BBA0, reinterpret_cast<void*>(&collect_saved<1>), &original_collect[1]);
    if (!save_ready) framework::log(LogLevel::error, "ownership", "A required save hook was rejected");
    if (save_ready && !api.HookCall(mod_id, 0x9091DF, 0xF5D1B0,
                                   reinterpret_cast<void*>(&load_site_with_starting_fleet), &original_site_load))
        framework::log(LogLevel::error, "ownership", "Starting vehicle ownership hook was rejected");
    constexpr uint8_t next_node_prologue[]{0x48,0x8B,0x41,0x18,0x48,0x85,0xC0,0x74};
    constexpr uint8_t previous_node_prologue[]{0x8B,0x01,0x85,0xC0,0x75,0x0A,0x48,0x8B};
    constexpr uint8_t unlink_prologue[]{0x53,0x4C,0x8B,0x51,0x10,0x4C,0x8B,0x49,0x18,0x49,0x89,0xCB};
    constexpr uint32_t next_node_rva = 0x1BFA140;
    constexpr uint32_t previous_node_rva = 0x1BFA090;
    constexpr uint32_t unlink_node_rva = 0x1C00EF0;
    if (save_ready &&
        std::memcmp(api.game + next_node_rva, next_node_prologue, sizeof next_node_prologue) == 0 &&
        std::memcmp(api.game + previous_node_rva, previous_node_prologue, sizeof previous_node_prologue) == 0 &&
        std::memcmp(api.game + unlink_node_rva, unlink_prologue, sizeof unlink_prologue) == 0) {
        next_node = reinterpret_cast<TreeNeighbor>(api.game + next_node_rva);
        previous_node = reinterpret_cast<TreeNeighbor>(api.game + previous_node_rva);
        unlink_node = reinterpret_cast<UnlinkNode>(api.game + unlink_node_rva);
        if (!api.HookCall(mod_id, 0x9095B1, 0xB0FCE0,
                          reinterpret_cast<void*>(&finish_ownership_profile), &original_finish_profile))
            framework::log(LogLevel::error, "ownership", "Equipment profile hook was rejected");
    } else if (save_ready) {
        framework::log(LogLevel::error, "ownership", "Equipment profile signatures changed");
    }
    return save_ready;
}

void enable_ownership() {
    ready = true;
}

bool ownership_enabled() { return ready; }

bool vehicle_save_settings_available() { return ready && original_site_load; }

const PriceTuning* saved_price_tuning(uintptr_t site) {
    return session && session->site == site && !session->restore_failed && session->save_settings && single_player(site)
        ? &session->save_settings->tuning : nullptr;
}

bool ownership_active(uintptr_t site) {
    if (!ready || !session || session->restore_failed || !single_player(site) ||
        (session->site && session->site != site) || !prepare_ownership_scope(site)) return false;
    if (session->group.empty() && !session->scope->empty()) return true;
    if (!session->profile_loaded || *reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) ||
        *reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset)) return false;
    if (session->group.empty()) initialize_ordinary_fleet(site);
    else initialize_group_fleet(site);
    return true;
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
    if (!ownership_active(site) || !valid_id(id)) return false;
    if (session->scope->empty() || !session->group.empty()) {
        const auto status = profile_ownership(site, id);
        if (status != ProfileOwnership::missing || !session->group.empty()) return status == ProfileOwnership::owned;
        return has_legacy_ordinary_ownership(id);
    }
    const auto fleet = session->owned.find(*session->scope);
    return fleet != session->owned.end() && fleet->second.find(id) != fleet->second.end();
}

void track_linked_vehicles(uintptr_t site) noexcept {
    try {
        if (!is_saved_spawn || !vehicle_player || !ownership_active(site) || session->group.empty() ||
            native_machines::station_dispatch_active(site) || !load_group_deployments(site)) return;
        reconcile_group_vehicles(site);
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "ownership", "Unable to track linked vehicles: %s", error.what());
    }
}

bool stale_linked_vehicle(uintptr_t site, size_t slot) {
    if (!session || session->site != site || session->group.empty()) return false;
    const auto found = session->observed.find(slot);
    return found != session->observed.end() && found->second.stale &&
           native_machines::roster(site).at(slot) == found->second.machine;
}

bool set_vehicle_owned(uintptr_t site, std::string_view id, bool owned) {
    if (!ownership_active(site) || !valid_id(id)) return false;
    if (session->scope->empty() || !session->group.empty()) {
        try {
            if (!set_profile_vehicle_owned(site, id, owned)) return false;
            if (!owned && session->scope->empty()) {
                const auto legacy = session->owned.find("");
                if (legacy != session->owned.end()) {
                    const auto found = legacy->second.find(id);
                    if (found != legacy->second.end()) legacy->second.erase(found);
                }
            }
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }
    if (!owned) {
        const auto fleet = session->owned.find(*session->scope);
        if (fleet != session->owned.end()) {
            const auto found = fleet->second.find(id);
            if (found != fleet->second.end()) fleet->second.erase(found);
        }
        return true;
    }

    try {
        const auto set = site + native_owned_offset;
        // Unlike the saved entitlement, the plain ID belongs to native dispatch.
        const std::string key(id);
        if (!ensure_class(set, key)) return false;
        session->owned[*session->scope].emplace(id);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::optional<double> vehicle_balance(uintptr_t site) {
    if (const auto* balance = active_balance(site)) return *balance;
    return {};
}

int vehicle_resale_percentage(uintptr_t site) {
    return site && session && session->site == site ? session->resale_percentage : default_resale_percentage;
}

std::string_view deployed_equipment_model(uintptr_t site, size_t slot) {
    if (!site || !native_machines::roster(site).at(slot)) return {};
    const auto metadata = native_machines::models(site).at(slot);
    if (!metadata) return {};
    if (read_deployed_model) {
        const auto model = native_machines::model_id(read_deployed_model(site, slot), max_id);
        if (!model.empty()) return model;
    }
    return native_machines::model_id(metadata, max_id);
}

PurchaseResult buy_vehicle(uintptr_t site, std::string_view id, int price) {
    auto* balance = active_balance(site);
    if (!balance || !valid_id(id) || price < 0) return PurchaseResult::unavailable;
    if (owns_vehicle(site, id)) return PurchaseResult::owned;
    if (!station_equipment_dispatchable(id)) return PurchaseResult::unavailable;
    if (!can_afford_vehicle(*balance, price)) return PurchaseResult::insufficient_funds;

    if (!set_vehicle_owned(site, id, true)) {
        framework::log(LogLevel::error, "ownership", "Unable to record purchase of %.*s",
                       static_cast<int>(id.size()), id.data());
        return PurchaseResult::unavailable;
    }
    *balance -= price;
    framework::log(LogLevel::info, "ownership", "Purchased %.*s for %d",
                   static_cast<int>(id.size()), id.data(), price);
    return PurchaseResult::bought;
}

EquipmentSaleResult equipment_sale_status(uintptr_t site, std::string_view id, int price) {
    const auto kind = station_equipment_kind(id);
    if (!vehicle_balance(site) || !valid_id(id) || price < 0 ||
        *reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) ||
        *reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset) ||
        kind == EquipmentKind::none) return EquipmentSaleResult::unavailable;
    if (!owns_vehicle(site, id)) return EquipmentSaleResult::unowned;
    if (native_machines::station_dispatch_active(site)) return EquipmentSaleResult::station_busy;

    const auto placed = native_machines::roster(site);
    const auto models = native_machines::models(site);
    if (!placed.valid() || !models.valid() || placed.size() > INT32_MAX) return EquipmentSaleResult::unavailable;
    if (kind != EquipmentKind::vehicle) {
        // Fitted tools and hitched trailers can share a native removal group
        // with other machines. Only sell equipment that is back at the depot.
        if (placed.size() && (!read_deployed_model || models.size() < placed.size()))
            return EquipmentSaleResult::unavailable;
        for (size_t slot = 0; slot < placed.size(); ++slot)
            if (deployed_equipment_model(site, slot) == id) return EquipmentSaleResult::return_required;
        return EquipmentSaleResult::ready;
    }

    if (!session->group.empty() && (!is_saved_spawn || !vehicle_player)) return EquipmentSaleResult::unavailable;
    // Ownership is per model. Check every deployed vehicle before removing any.
    for (uint32_t slot = 0; slot < placed.size(); ++slot) {
        const auto model = models.at(slot);
        if (!placed.at(slot) || native_machines::model_id(model, max_id) != id) continue;
        if (!session->group.empty() && !native_machines::starts_owned(model) && !local_saved_vehicle(site, slot)) continue;
        if (!station_return_refusal || !remove_sold_vehicle ||
            station_return_refusal(site, native_machines::local_player(site), slot))
            return EquipmentSaleResult::despawn_blocked;
    }
    return EquipmentSaleResult::ready;
}

EquipmentSaleResult sell_equipment(uintptr_t site, std::string_view id, int price) {
    const auto status = equipment_sale_status(site, id, price);
    if (status != EquipmentSaleResult::ready) return status;

    const double proceeds = vehicle_sale_value(price, vehicle_resale_percentage(site));
    auto* balance = active_balance(site);
    if (!balance || !std::isfinite(*balance + proceeds)) return EquipmentSaleResult::unavailable;
    const bool vehicle = station_equipment_kind(id) == EquipmentKind::vehicle;
    const bool linked_vehicle = vehicle && !session->group.empty();
    if (linked_vehicle && !load_group_deployments(site)) return EquipmentSaleResult::unavailable;

    // Use the native removal path without charging the Station's return fee.
    // One removal can also clear linked slots, so read the live roster each time.
    if (vehicle) {
        for (uint32_t slot = 0; slot < native_machines::roster(site).size(); ++slot) {
            const auto model = native_machines::models(site).at(slot);
            if (!native_machines::roster(site).at(slot) ||
                native_machines::model_id(model, max_id) != id) continue;
            if (linked_vehicle && !native_machines::starts_owned(model) && !local_saved_vehicle(site, slot)) continue;
            if (!remove_sold_vehicle(site, slot) || native_machines::roster(site).at(slot))
                return EquipmentSaleResult::despawn_blocked;
        }
    }
    const bool recorded = linked_vehicle ? record_group_deployment(site, id, {}, true) :
        set_vehicle_owned(site, id, false);
    if (!recorded) return EquipmentSaleResult::unavailable;
    *balance += proceeds;
    framework::log(LogLevel::info, "ownership", "Sold %.*s for %.2f",
                   static_cast<int>(id.size()), id.data(), proceeds);
    return EquipmentSaleResult::sold;
}

extern "C" __declspec(dllexport) int32_t PVGetCashGroup(uintptr_t site, char* id, size_t capacity) {
    if (!framework::release_features::linked_maps || !ready || !site || !id || capacity < 33) return 0;
    try {
        const auto map = pricing_site::local_map(pricing_site::native_filename(site), pricing_site::local_root());
        std::vector<std::string> warnings;
        const auto pricing = read_map_pricing(map_pricing_path(map), warnings);
        if (!pricing.editable || !pricing.map_only_ownership || !valid_ownership_group(pricing.ownership_group)) return 0;
        std::memcpy(id, pricing.ownership_group.c_str(), pricing.ownership_group.size() + 1);
        return 1;
    } catch (const std::exception&) {
        return 0;
    }
}

extern "C" __declspec(dllexport) int32_t PVGetLinkedRun(uintptr_t site, char* id, size_t capacity) {
    if (!framework::release_features::linked_maps || !ready || !session || session->site != site || session->restore_failed || !session->run ||
        session->run->group != session->group || !id || capacity <= session->run->id.size()) return 0;
    std::memcpy(id, session->run->id.c_str(), session->run->id.size() + 1);
    return 1;
}
