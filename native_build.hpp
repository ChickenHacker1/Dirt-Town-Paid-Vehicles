#pragma once

#include "modloader.h"
#include <cstdint>
#include <cstring>

namespace native_build {
inline constexpr char game_id[] = "25c710534b58";
inline constexpr uintptr_t online_offset = 0x15CA8;

inline bool supported(const MLApi& api) {
    return api.version >= 3 && api.game && api.game_id && api.HookCall &&
           std::strcmp(api.game_id, game_id) == 0;
}
}
