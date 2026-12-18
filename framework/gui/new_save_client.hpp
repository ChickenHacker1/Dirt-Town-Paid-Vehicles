#pragma once

#include <windows.h>
#include <tlhelp32.h>
#include "new_save_api.h"

namespace framework::gui::new_save {

inline void register_section(const DTNewSaveRuntime* runtime, const DTNewSaveProvider& provider, int32_t priority) {
    if (runtime && runtime->version == DT_NEW_SAVE_RUNTIME_V1 && runtime->size >= sizeof(DTNewSaveRuntime) &&
        runtime->register_section)
        runtime->register_section(&provider, priority);
}

inline void* launch_settings(const char* section_id) {
    struct Snapshot {
        HANDLE handle;
        ~Snapshot() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    } snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId())};
    if (snapshot.handle == INVALID_HANDLE_VALUE) return nullptr;
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (!Module32FirstW(snapshot.handle, &module)) return nullptr;
    do {
        const auto get = reinterpret_cast<DTGetNewSaveRuntimeFn>(GetProcAddress(module.hModule, "DTGetNewSaveRuntime"));
        const auto* runtime = get ? get(DT_NEW_SAVE_RUNTIME_V1) : nullptr;
        if (runtime && runtime->version == DT_NEW_SAVE_RUNTIME_V1 && runtime->size >= sizeof(DTNewSaveRuntime) &&
            runtime->launch_draft)
            return runtime->launch_draft(section_id);
    } while (Module32NextW(snapshot.handle, &module));
    return nullptr;
}

} // namespace framework::gui::new_save
