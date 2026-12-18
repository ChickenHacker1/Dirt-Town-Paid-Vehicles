#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace native_machines {
inline constexpr uintptr_t world_machines_offset = 0x15110;
inline constexpr uintptr_t world_machines_end_offset = 0x15118;
inline constexpr uintptr_t world_model_data_offset = 0x15128;
inline constexpr uintptr_t world_model_data_end_offset = 0x15130;
inline constexpr uint32_t excavator_rva = 0xCB8F70;
inline constexpr uint8_t excavator_prologue[]{0x48,0x8b,0x89,0x10,0x18,0x01,0x00,0xe9,0x54,0xd2,0xfe,0xff};
inline constexpr uintptr_t excavator_payload_offset = 0x1A20;
inline constexpr uintptr_t hitch_holder_virtual_offset = 0x50;
inline constexpr uintptr_t placed_attachment_choice_offset = 0x130;
inline constexpr uintptr_t placed_attachment_model_offset = 0x150;
inline constexpr uintptr_t placed_owned_offset = 0x1E9;
inline constexpr uintptr_t dispatch_pending_offset = 0x15488;
inline constexpr uintptr_t dispatch_targets_offset = 0x154A0;
inline constexpr uintptr_t dispatch_effect_offset = 0x154A8;
inline constexpr uintptr_t local_player_offset = 0x155B4;
inline constexpr uint32_t placed_model_rva = 0xCF17B0;
inline constexpr uint8_t placed_model_prologue[]{0x57,0x56,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x81,0x10,0x51,0x01,0x00};
inline constexpr uint32_t remove_vehicle_rva = 0x105F9F0;
inline constexpr uint8_t remove_vehicle_prologue[]{0x57,0x56,0x53,0x48,0x83,0xec,0x30,0x48,0x8b,0x81,0x18,0x51,0x01,0x00};

inline uint32_t local_player(uintptr_t site) {
    return *reinterpret_cast<const uint32_t*>(site + local_player_offset);
}

inline bool station_dispatch_active(uintptr_t site) {
    constexpr uint64_t target_signs = 0x8000000080000000ull;
    return *reinterpret_cast<const uintptr_t*>(site + dispatch_pending_offset) ||
           (*reinterpret_cast<const uint64_t*>(site + dispatch_targets_offset) & target_signs) != target_signs ||
           *reinterpret_cast<const uint8_t*>(site + dispatch_effect_offset);
}

struct Slots {
    uintptr_t first, end;

    bool valid() const { return end >= first && (end - first) % sizeof(uintptr_t) == 0 && (first || !end); }
    size_t size() const { return valid() ? (end - first) / sizeof(uintptr_t) : 0; }
    uintptr_t at(size_t index) const { return index < size() ? reinterpret_cast<const uintptr_t*>(first)[index] : 0; }
};

inline Slots read_slots(uintptr_t site, uintptr_t first, uintptr_t end) {
    return {*reinterpret_cast<const uintptr_t*>(site + first), *reinterpret_cast<const uintptr_t*>(site + end)};
}

inline Slots roster(uintptr_t site) { return read_slots(site, world_machines_offset, world_machines_end_offset); }
inline Slots models(uintptr_t site) { return read_slots(site, world_model_data_offset, world_model_data_end_offset); }

inline bool starts_owned(uintptr_t metadata) {
    return metadata && *reinterpret_cast<const uint8_t*>(metadata + placed_owned_offset);
}

struct ModelId { const char* data; size_t size; };

inline std::string_view model_id(uintptr_t metadata, size_t maximum) {
    if (!metadata) return {};
    // The placed model record starts with the registry ID. The simulation
    // object's own name belongs to one instance of that model.
    ModelId model{};
    std::memcpy(&model, reinterpret_cast<const void*>(metadata), sizeof model);
    return model.data && model.size <= maximum ? std::string_view(model.data, model.size) : std::string_view{};
}
} // namespace native_machines
