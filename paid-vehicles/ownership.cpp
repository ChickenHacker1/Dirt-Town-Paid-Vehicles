#include <windows.h>
#include "modloader.h"
#include "ownership.hpp"
#include "package/paid_vehicles/paid_vehicles_api.h"
#include "../framework/session_log.hpp"
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>

namespace {
using framework::LogLevel;
constexpr uintptr_t native_owned_offset = 0x115E8;
constexpr uintptr_t money_offset = 0x11648;
constexpr uintptr_t online_offset = 0x16308;
constexpr uint32_t find_rva = 0x126C530;
constexpr uint32_t insert_rva = 0xC4B010;
constexpr uint32_t unlink_node_rva = 0x1B86D70;
constexpr uint32_t destroy_string_rva = 0x1B4CA70;
constexpr uint32_t delete_node_rva = 0x1B95CE0;
constexpr uintptr_t tree_header_offset = 0x08;
constexpr uintptr_t tree_count_offset = 0x28;
constexpr uintptr_t node_string_offset = 0x20;
constexpr size_t native_node_size = 0x40;
// Native item IDs cannot contain a colon. These records use the game's
// saved string set without colliding with normal catalog entries.
constexpr std::string_view prefix = "paid_vehicles:1:";
constexpr size_t max_id = PV_ITEM_ID_MAX;

struct NativeString {
    const char* data;
    size_t size;
    char storage[16];
};
static_assert(sizeof(NativeString) == 0x20);

using FindOwned = uintptr_t (*)(uintptr_t, const char*, size_t);
using InsertOwned = void (*)(uintptr_t, const NativeString*);
using UnlinkNode = uintptr_t (*)(uintptr_t node, uintptr_t header);
using DestroyString = void (*)(uintptr_t string);
using DeleteNode = void (*)(uintptr_t node, size_t size);
FindOwned find_native;
InsertOwned insert_native;
UnlinkNode unlink_native;
DestroyString destroy_native_string;
DeleteNode delete_native_node;
std::atomic<bool> ready{false};

bool valid_id(std::string_view id) {
    return !id.empty() && id.size() <= max_id &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == id.npos;
}

struct PurchaseKey {
    std::array<char, prefix.size() + max_id + 1> text{};
    size_t length;
    explicit PurchaseKey(std::string_view id) : length(prefix.size() + id.size()) {
        std::memcpy(text.data(), prefix.data(), prefix.size());
        std::memcpy(text.data() + prefix.size(), id.data(), id.size());
    }
};

bool contains(uintptr_t set, const char* text, size_t size) {
    const auto found = find_native(set, text, size);
    return found && found != set + tree_header_offset;
}

bool insert(uintptr_t set, const char* text, size_t size) {
    if (contains(set, text, size)) return true;
    const NativeString row{text, size, {}};
    insert_native(set, &row);
    return contains(set, text, size);
}

bool erase(uintptr_t set, const PurchaseKey& key) {
    const auto node = find_native(set, key.text.data(), key.length);
    const auto header = set + tree_header_offset;
    if (node == header) return true;
    auto& count = *reinterpret_cast<size_t*>(set + tree_count_offset);
    if (!node || !unlink_native || count == 0) return false;

    // Follow the game's string-set erase sequence and free through its own allocator.
    const auto removed = unlink_native(node, header);
    destroy_native_string(removed + node_string_offset);
    delete_native_node(removed, native_node_size);
    --count;
    return true;
}
} // namespace

bool initialize_ownership(const MLApi& api) {
    constexpr unsigned char search_prologue[]{0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xEC,0x28};
    constexpr unsigned char insert_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xEC,0x28};
    if (!api.game || std::memcmp(api.game + find_rva, search_prologue, sizeof search_prologue) != 0 ||
        std::memcmp(api.game + insert_rva, insert_prologue, sizeof insert_prologue) != 0) {
        framework::log(LogLevel::error, "ownership", "Native save ownership signature changed");
        return false;
    }
    find_native = reinterpret_cast<FindOwned>(api.game + find_rva);
    insert_native = reinterpret_cast<InsertOwned>(api.game + insert_rva);
    constexpr unsigned char unlink_prologue[]{0x53,0x4c,0x8b,0x51,0x10,0x4c,0x8b,0x49,0x18,0x49,0x89,0xcb};
    constexpr unsigned char destroy_prologue[]{0x48,0x8b,0x01,0x48,0x83,0xc1,0x10,0x48,0x39,0xc8,0x74,0x0c};
    constexpr unsigned char delete_prologue[]{0xe9,0xdb,0xff,0xff,0xff};
    if (std::memcmp(api.game + unlink_node_rva, unlink_prologue, sizeof unlink_prologue) == 0 &&
        std::memcmp(api.game + destroy_string_rva, destroy_prologue, sizeof destroy_prologue) == 0 &&
        std::memcmp(api.game + delete_node_rva, delete_prologue, sizeof delete_prologue) == 0) {
        destroy_native_string = reinterpret_cast<DestroyString>(api.game + destroy_string_rva);
        delete_native_node = reinterpret_cast<DeleteNode>(api.game + delete_node_rva);
        unlink_native = reinterpret_cast<UnlinkNode>(api.game + unlink_node_rva);
    } else {
        framework::log(LogLevel::warning, "ownership", "Revocation unavailable: native erase signature changed");
    }
    return true;
}

void enable_ownership() {
    ready = true;
}

bool ownership_active(uintptr_t site) {
    return ready && site && !*reinterpret_cast<const uint8_t*>(site + online_offset);
}

bool owns_vehicle(uintptr_t site, std::string_view id) {
    if (!ownership_active(site) || !valid_id(id)) return false;
    const PurchaseKey key(id);
    return contains(site + native_owned_offset, key.text.data(), key.length);
}

bool set_vehicle_owned(uintptr_t site, std::string_view id, bool owned) {
    if (!ownership_active(site) || !valid_id(id)) return false;
    const auto set = site + native_owned_offset;
    const PurchaseKey key(id);
    if (!owned) return erase(set, key);

    // Native dispatch needs the catalog row. The namespaced record is the
    // actual Paid Vehicles entitlement used by the Shop and dispatch checks.
    std::array<char, max_id + 1> row{};
    std::memcpy(row.data(), id.data(), id.size());
    return insert(set, row.data(), id.size()) && insert(set, key.text.data(), key.length);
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
