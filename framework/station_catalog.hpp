#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace framework {

struct StationRow {
    const char* name;
    const char* label;
    uint64_t data;
    uint16_t kind;
};

struct StationCatalog {
    const StationRow* rows;
    size_t count;
};

static_assert(sizeof(StationRow) == 0x20);
static_assert(offsetof(StationRow, kind) == 0x18);

using ReadStationCatalog = void* (*)(StationCatalog*);
inline constexpr uint16_t station_vehicle_kind = 0x100;
inline constexpr size_t station_item_id_limit = 128;

inline bool valid_station_item_id(std::string_view id) {
    return !id.empty() && id.size() <= station_item_id_limit &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == id.npos;
}

// Dirt Town 5c25db8fe242. Call on the game's main thread.
inline ReadStationCatalog station_catalog_reader(const uint8_t* game) {
    constexpr uint32_t catalog_rva = 0x4C2D50;
    constexpr uint8_t prologue[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41,
        0x54, 0x55, 0x57, 0x56, 0x53, 0x48, 0x83, 0xec, 0x58, 0x0f, 0xb6, 0x05};
    if (!game || std::memcmp(game + catalog_rva, prologue, sizeof prologue) != 0) return nullptr;
    return reinterpret_cast<ReadStationCatalog>(game + catalog_rva);
}

}
