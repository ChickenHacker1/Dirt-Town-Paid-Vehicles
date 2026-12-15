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
