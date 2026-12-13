#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct MLApi;

struct WorkshopSync {
    std::vector<std::string> linked;
    std::vector<std::string> warnings;
};

WorkshopSync sync_workshop_vehicles(const std::filesystem::path& profile_mods,
                                    const std::filesystem::path& workshop);
void initialize_workshop_import(const MLApi& api);
void prepare_workshop_import(const std::filesystem::path& profile_mods,
                             const std::filesystem::path& workshop);
