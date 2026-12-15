#pragma once

namespace framework::release_features {

// Keep map and save linking in development while releasing the single-map tooling.
inline constexpr bool linked_maps = false;

} // namespace framework::release_features
