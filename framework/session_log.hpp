#pragma once

struct MLApi;

namespace framework {
enum class LogLevel { info, warning, error };

// Each DLL builds its own copy and supplies its own module ID.
void start_session_log(const MLApi& loader, const char* module_id, const char* version) noexcept;
void close_session_log() noexcept;
void log(LogLevel level, const char* component, const char* format, ...) noexcept;
}
