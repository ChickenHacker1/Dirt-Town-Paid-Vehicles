#include <windows.h>
#include "modloader.h"
#include "catalog.hpp"
#include "station.hpp"
#include "workshop.hpp"
#include "../framework/session_log.hpp"
#include <cstdio>
#include <cstdlib>

namespace fs = std::filesystem;
using framework::LogLevel;
static HMODULE module;
static const MLApi* api;
static Catalog catalog;
static size_t current;
static bool visible;
static bool failed;
static const char* mod = "paid_vehicles";

const Catalog& refresh_price_catalog() {
    catalog = {};
    current = 0;
    failed = false;
    try {
        wchar_t file[32768];
        DWORD n = GetModuleFileNameW(module, file, 32768);
        if (!n || n >= 32768) throw std::runtime_error("Cannot locate prices.toml");
        const auto appdata = _wgetenv(L"APPDATA");
        if (!appdata) throw std::runtime_error("APPDATA unavailable");
        fs::path profiles = fs::path(appdata) / "Dirt Town";
        std::vector<fs::path> roots;
        if (fs::is_directory(profiles))
            for (auto& p : fs::directory_iterator(profiles))
                if (fs::is_directory(p.path() / "mods")) roots.push_back(p.path() / "mods");
        if (roots.size() > 1) throw std::runtime_error("Multiple profiles: use the preview CLI with the intended mods folder");
        wchar_t game[32768];
        DWORD game_length = GetModuleFileNameW(nullptr, game, 32768);
        if (!game_length || game_length >= 32768) throw std::runtime_error("Cannot locate game directory");
        const auto game_dir = fs::path(game).parent_path();
        auto workshop = game_dir.parent_path().parent_path() / "workshop/content/5275590";
        if (!roots.empty()) prepare_workshop_import(roots.front(), workshop);
        roots.push_back(workshop);
        catalog = scan(roots, fs::path(file).parent_path() / "prices.toml",
                       game_dir / "mod_configs/paid_vehicles/prices.toml");
        framework::log(LogLevel::info, "catalog", "Pricing scan returned %zu quotes and %zu warnings",
                       catalog.entries.size(), catalog.warnings.size());
        for (const auto& warning : catalog.warnings)
            framework::log(LogLevel::warning, "catalog", "%s", warning.c_str());
    } catch (const std::exception& e) {
        failed = true;
        framework::log(LogLevel::error, "catalog", "Pricing scan failed: %s", e.what());
    }
    return catalog;
}

static void frame(uintptr_t site) {
    if (!site) return;
    if (api->KeyPressed(mod, "price catalog")) {
        visible = !visible;
        if (visible) refresh_price_catalog();
    }
    if (!visible) return;
    char line[512]{}, hint[512]{}, key[48]{};
    MLCard card{};
    card.title = "Paid Vehicles | Price preview";
    if (!catalog.entries.empty()) {
        if (api->KeyPressed(mod, "next quote")) current = (current + 1) % catalog.entries.size();
        const auto& q = catalog.entries[current];
        snprintf(line, sizeof(line), "%s   $%d", q.name.c_str(), q.price);
        snprintf(hint, sizeof(hint), "%s / %s | %s", q.mod.c_str(), q.item.c_str(), q.basis.c_str());
        card.state = line;
        card.hint = hint;
        card.keys = 1;
        api->KeyName(mod, "next quote", key, sizeof(key));
        card.key[0] = key;
        card.what[0] = "Next quote";
    } else {
        card.state = failed || !catalog.warnings.empty() ? "Catalog error: see modloader.log" : "No local format 2 vehicles or tools found";
    }
    api->Card(&card);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        module = instance;
        api = MLBind();
        if (api) {
            framework::start_session_log(*api, mod, "0.1.16");
            if (!api->Subscribe(mod, ML_FRAME, reinterpret_cast<void*>(&frame)))
                framework::log(LogLevel::error, "startup", "Price catalog frame event unavailable");
            initialize_workshop_import(*api);
            initialize_station_preview(*api);
        }
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        framework::close_session_log();
    }
    return TRUE;
}
