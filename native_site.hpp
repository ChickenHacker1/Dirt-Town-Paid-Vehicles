#pragma once

#include <windows.h>
#include <filesystem>
#include <string>
#include "catalog.hpp"

namespace pricing_site {
inline constexpr uintptr_t filename_offset = 0x5CF0;
namespace fs = std::filesystem;

inline fs::path local_root() {
    wchar_t profile[MAX_PATH]{};
    const auto size = GetEnvironmentVariableW(L"APPDATA", profile, MAX_PATH);
    return size && size < MAX_PATH ? fs::path(profile) / L"Dirt Town" : fs::path{};
}

inline fs::path native_filename(uintptr_t site) {
    if (!site) return {};
    struct NativeString { const void* data; size_t size; };
    NativeString filename{};
    SIZE_T copied = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(site + filename_offset),
                           &filename, sizeof(filename), &copied) ||
        copied != sizeof(filename) || !filename.data || filename.size == 0 || filename.size > 32767)
        return {};
    std::string bytes(filename.size, '\0');
    if (!ReadProcessMemory(GetCurrentProcess(), filename.data, bytes.data(), bytes.size(), &copied) ||
        copied != bytes.size() || bytes.find('\0') != std::string::npos)
        return {};
    return fs::u8path(bytes).lexically_normal();
}

inline bool local_layout(const fs::path& site, const fs::path& root) {
    if (!site.is_absolute() || !root.is_absolute() || _wcsicmp(site.extension().c_str(), L".toml") != 0 ||
        _wcsicmp(site.stem().c_str(), site.parent_path().filename().c_str()) != 0)
        return false;
    auto part = site.begin();
    for (const auto& component : root) {
        if (part == site.end() || _wcsicmp(part->c_str(), component.c_str()) != 0) return false;
        ++part;
    }
    // Dirt Town/<profile>/sites/<map>/<map>.toml
    if (part == site.end() || ++part == site.end() || _wcsicmp(part->c_str(), L"sites") != 0) return false;
    return ++part != site.end() && ++part != site.end() && ++part == site.end();
}

inline fs::path local_map(const fs::path& filename, const fs::path& root) {
    const auto path = filename.lexically_normal();
    if (!local_layout(path, root.lexically_normal())) return {};
    std::error_code error;
    const auto status = fs::symlink_status(path, error);
    if (error || !fs::is_regular_file(status)) return {};
    const auto canonical_root = fs::canonical(root, error);
    if (error) return {};
    const auto canonical_map = fs::canonical(path, error);
    return !error && local_layout(canonical_map, canonical_root) ? canonical_map : fs::path{};
}

inline fs::path site_pricing_path(const fs::path& filename) {
    if (!filename.is_absolute() || _wcsicmp(filename.extension().c_str(), L".toml") != 0) return {};
    std::error_code error;
    if (!fs::is_regular_file(filename, error)) return {};
    const auto canonical = fs::canonical(filename, error);
    return error ? fs::path{} : map_pricing_path(canonical);
}
} // namespace pricing_site
