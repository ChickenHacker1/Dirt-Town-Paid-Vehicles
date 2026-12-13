#include "session_log.hpp"
#include <windows.h>
#include "modloader.h"
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace framework {
namespace {
constexpr size_t retained_sessions = 3;
constexpr wchar_t session_pattern[] = L"session-????????-??????-???-??????????.log";
const MLApi* api;
const char* module;
HANDLE session_file = INVALID_HANDLE_VALUE;
std::atomic<bool> write_error{false};

bool ensure_directory(const std::wstring& path) {
    if (!CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
           !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

bool is_session_file(const WIN32_FIND_DATAW& entry) {
    if (entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    const std::wstring_view name(entry.cFileName);
    const std::wstring_view pattern(session_pattern);
    if (name.size() != pattern.size()) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        if (pattern[i] == L'?') {
            if (name[i] < L'0' || name[i] > L'9') return false;
        } else if (name[i] != pattern[i]) {
            return false;
        }
    }
    return true;
}

void prune_sessions(const std::wstring& directory, std::wstring_view current) {
    WIN32_FIND_DATAW entry{};
    const HANDLE search = FindFirstFileW((directory + session_pattern).c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
            log(LogLevel::warning, "logging", "Unable to list previous session logs (Windows error %lu)", error);
        return;
    }

    std::vector<std::wstring> files;
    try {
        do {
            if (is_session_file(entry) && current != entry.cFileName) files.emplace_back(entry.cFileName);
        } while (FindNextFileW(search, &entry));
    } catch (...) {
        FindClose(search);
        throw;
    }
    const DWORD enumerate_error = GetLastError();
    FindClose(search);
    if (enumerate_error != ERROR_NO_MORE_FILES) {
        log(LogLevel::warning, "logging", "Unable to finish listing previous sessions (Windows error %lu)", enumerate_error);
        return;
    }
    std::sort(files.rbegin(), files.rend());
    for (size_t i = retained_sessions - 1; i < files.size(); ++i) {
        if (!DeleteFileW((directory + files[i]).c_str())) {
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND)
                log(LogLevel::warning, "logging", "Unable to remove old session log %ls (Windows error %lu)",
                    files[i].c_str(), error);
        }
    }
}
} // namespace

void start_session_log(const MLApi& loader, const char* module_id, const char* version) noexcept {
    api = &loader;
    module = module_id;
    if (session_file != INVALID_HANDLE_VALUE) return;
    try {
        wchar_t executable[32768];
        const DWORD length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
        if (!length || length >= std::size(executable)) {
            log(LogLevel::warning, "logging", "Unable to locate the game directory for session logs");
            return;
        }
        std::wstring directory(executable, length);
        const auto separator = directory.find_last_of(L"\\/");
        if (separator == directory.npos) {
            log(LogLevel::warning, "logging", "Unable to locate the game directory for session logs");
            return;
        }
        directory.resize(separator + 1);
        directory += L"mods\\logs";
        if (!ensure_directory(directory)) {
            log(LogLevel::warning, "logging", "Unable to create the session log directory %ls", directory.c_str());
            return;
        }
        directory += L'\\';
        for (const unsigned char c : std::string_view(module_id)) {
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
                log(LogLevel::error, "logging", "Invalid module ID for its session log directory");
                return;
            }
            directory += static_cast<wchar_t>(c);
        }
        if (!ensure_directory(directory)) {
            log(LogLevel::warning, "logging", "Unable to create the module log directory %ls", directory.c_str());
            return;
        }
        directory += L'\\';

        FILETIME created{}, exited{}, kernel{}, user{};
        SYSTEMTIME started{};
        if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user) ||
            !FileTimeToSystemTime(&created, &started)) {
            log(LogLevel::warning, "logging", "Unable to read the process start time for session logs");
            return;
        }
        wchar_t filename[std::size(session_pattern)]{};
        swprintf_s(filename, L"session-%04u%02u%02u-%02u%02u%02u-%03u-%010lu.log",
                   started.wYear, started.wMonth, started.wDay, started.wHour, started.wMinute,
                   started.wSecond, started.wMilliseconds, GetCurrentProcessId());
        session_file = CreateFileW((directory + filename).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
                                   nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        const DWORD opened = GetLastError();
        if (session_file == INVALID_HANDLE_VALUE) {
            log(LogLevel::warning, "logging", "Unable to open the session log (Windows error %lu)", opened);
            return;
        }
        write_error.store(false);
        const char* build = loader.version >= 3 && loader.game_id && *loader.game_id ? loader.game_id : "unknown";
        log(LogLevel::info, "startup", "Module %s %s | game build %s | loader %s | PID %lu%s",
            module, version, build, loader.loader_version ? loader.loader_version : "unknown", GetCurrentProcessId(),
            opened == ERROR_ALREADY_EXISTS ? " | reloaded" : "");
        if (opened != ERROR_ALREADY_EXISTS) prune_sessions(directory, filename);
    } catch (...) {
        log(LogLevel::warning, "logging", "Unable to initialize or rotate module session logs");
    }
}

void close_session_log() noexcept {
    if (session_file != INVALID_HANDLE_VALUE) {
        CloseHandle(session_file);
        session_file = INVALID_HANDLE_VALUE;
    }
}

void log(LogLevel level, const char* component, const char* format, ...) noexcept {
    if (!api) return;
    char message[2048]{};
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);
    for (char& character : message) {
        if (character == '\r' || character == '\n') character = ' ';
    }
    const char* severity = level == LogLevel::error ? "ERROR" : level == LogLevel::warning ? "WARN" : "INFO";
    if (session_file != INVALID_HANDLE_VALUE) {
        SYSTEMTIME now{};
        GetSystemTime(&now);
        char line[sizeof message + 128]{};
        const int size = snprintf(line, sizeof line, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ [%s] [%s] %s\r\n",
            now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds,
            severity, component, message);
        DWORD written{};
        if (size > 0 && static_cast<size_t>(size) < sizeof line &&
            (!WriteFile(session_file, line, static_cast<DWORD>(size), &written, nullptr) ||
             written != static_cast<DWORD>(size)) &&
            !write_error.exchange(true) && api->Log) {
            api->Log(module, "[WARN] [logging] Session log write failed");
        }
    }
    if (api->Log) api->Log(module, "[%s] [%s] %s", severity, component, message);
}
}
