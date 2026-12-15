#define NOMINMAX
#include <windows.h>
#include "modloader.h"
#include "native_build.hpp"
#include "native_machines.hpp"
#include "ownership.hpp"
#include "vehicle_cleanup.hpp"
#include "framework/session_log.hpp"
#include "framework/station_catalog.hpp"
#include "framework/gui/gui.hpp"
#include <algorithm>
#include <cstdio>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace cleanup {
using framework::LogLevel;
using native_build::editor_mode_offset;
using native_build::read_only_world_offset;
using native_machines::models;
using native_machines::roster;
namespace gui = framework::gui;

constexpr char mod_id[] = "paid_vehicles";
constexpr char pause_window[] = "esc card";
constexpr char spawner_window[] = "##dtspawner";
constexpr char spawner_rows[] = "##rows";
constexpr char spawner_caption[] = "Paid Vehicles: Debug despawn all equipment";
constexpr char review_host[] = "##paid_vehicle_cleanup_host";
constexpr char review_popup[] = "##paid_vehicle_cleanup";
constexpr std::string_view station_model = "forward_station";
constexpr uintptr_t tow_parent_offset = 0xFE8;
constexpr uintptr_t excavator_payload_offset = 0x1A20;
constexpr uintptr_t hitch_holder_virtual_offset = 0x50;
constexpr uintptr_t work_attachment_virtual_offset = 0x2D8;
constexpr uintptr_t hitch_eye_virtual_offset = 0x2E0;
constexpr uintptr_t carried_vehicle_virtual_offset = 0x2E8;
constexpr uintptr_t hitchable_machines_offset = 0x11648;
constexpr uintptr_t hitchable_machines_end_offset = 0x11650;

constexpr uint32_t roster_tick_rva = 0xCEC800;
constexpr uint32_t walking_rva = 0xCB9FE0;
constexpr uint32_t player_actor_rva = 0xCB9DC0;
constexpr uint32_t placed_model_rva = 0xCF17B0;
constexpr uint32_t removal_head_rva = 0xCE98F0;
constexpr uint32_t removal_refusal_rva = 0x1050260;
constexpr uint32_t removal_group_rva = 0x1050060;
constexpr uint32_t occupied_rva = 0x1046960;
constexpr uint32_t detach_from_tug_rva = 0x1046BC0;
constexpr uint32_t excavator_rva = 0xCB8F70;
constexpr uint32_t carrier_rva = 0xCB9DB0;
constexpr uint32_t pin_hitch_rva = 0xCB96D0;
using native_machines::remove_vehicle_rva;
using native_machines::remove_vehicle_prologue;
constexpr uint32_t release_vector_rva = 0x1C0E7A0;

struct NativeIndices { uintptr_t first = 0, end = 0, capacity = 0; };
struct TowReference { uintptr_t target; bool uses_hitch_interface; };
using LookupMachine = uintptr_t (*)(uintptr_t, uintptr_t);
LookupMachine excavator, carrier, pin_hitch;

struct Engine {
    bool (*walking)(uintptr_t);
    uintptr_t (*player_actor)(uintptr_t, uintptr_t);
    uintptr_t (*placed_model)(uintptr_t, size_t);
    bool (*can_remove_head)(uintptr_t, size_t);
    const char* (*refusal)(uintptr_t, size_t);
    NativeIndices* (*group)(NativeIndices*, uintptr_t, size_t);
    bool (*occupied)(uintptr_t, size_t);
    uintptr_t (*tow_parent)(uintptr_t);
    TowReference (*tow_reference)(uintptr_t, uintptr_t);
    bool (*matches_hitch_endpoint)(uintptr_t, uintptr_t);
    bool (*registered_tug)(uintptr_t, uintptr_t);
    void (*detach_from_tug)(uintptr_t, uintptr_t);
    bool (*remove)(uintptr_t, uint32_t);
    void (*release)(uintptr_t, size_t);
};
Engine engine{};
const MLApi* loader;
void* original_tick;
bool installed;

uintptr_t native_tow_parent(uintptr_t machine) {
    // Valid for entries in the native hitch-receiver registry. Other machine
    // classes reuse this offset, including the excavator's set-down timer.
    return *reinterpret_cast<const uintptr_t*>(machine + tow_parent_offset);
}

TowReference native_tow_reference(uintptr_t site, uintptr_t machine) {
    if (const auto body = excavator(site, machine))
        return {*reinterpret_cast<const uintptr_t*>(body + excavator_payload_offset), false};
    // This is the native tow query's hitch lookup. Keep the endpoint as an opaque
    // reference until it can be matched to a machine in a live game registry.
    using Holder = const uintptr_t* (*)(uintptr_t);
    const auto vtable = *reinterpret_cast<const uintptr_t*>(machine);
    const auto* holder = (*reinterpret_cast<const Holder*>(vtable + hitch_holder_virtual_offset))(machine);
    return {holder ? *holder : 0, true};
}

bool native_matches_hitch_endpoint(uintptr_t machine, uintptr_t target) {
    // Use the same receiver interfaces as the game's attachment, trailer,
    // and carrier lookups. A fitted loader bucket can have no trailer eye.
    using Endpoint = uintptr_t (*)(uintptr_t);
    const auto vtable = *reinterpret_cast<const uintptr_t*>(machine);
    for (const auto offset : {work_attachment_virtual_offset, hitch_eye_virtual_offset, carried_vehicle_virtual_offset}) {
        if ((*reinterpret_cast<const Endpoint*>(vtable + offset))(machine) == target) return true;
    }
    return false;
}

bool native_registered_tug(uintptr_t site, uintptr_t machine) {
    return excavator(site, machine) || carrier(site, machine) || pin_hitch(site, machine);
}

struct PlacedMachine {
    size_t slot;
    uintptr_t machine, metadata;

    bool operator==(const PlacedMachine& other) const {
        return slot == other.slot && machine == other.machine && metadata == other.metadata;
    }
};

struct Plan {
    uintptr_t site;
    uint64_t session;
    std::vector<PlacedMachine> machines;
};
thread_local std::optional<Plan> review;
thread_local std::optional<Plan> queued;
struct CleanupFrame {
    MLImGui gui;
    uintptr_t site;
    int number;
};
thread_local CleanupFrame cleanup_frame{};

void notify(const char* message) {
    if (loader->Toast) loader->Toast(message);
}

uint64_t active_session(uintptr_t site) {
    const auto token = gameplay_session_token(site);
    if (!token || !ownership_active(site) || *reinterpret_cast<const uint8_t*>(site + editor_mode_offset) ||
        *reinterpret_cast<const uint8_t*>(site + read_only_world_offset)) return 0;
    return token;
}

const char* busy_reason(uintptr_t site) {
    if (!engine.walking(site)) return "Step out of the vehicle before despawning placed equipment.";
    if (native_machines::station_dispatch_active(site))
        return "Wait for the Forward Station operation to finish before despawning equipment.";
    return nullptr;
}

std::string_view placed_model(uintptr_t site, size_t slot, uintptr_t metadata) {
    // Dirt Town uses a separate model key in the same record for fitted tools and trailers.
    if (!metadata) return {};
    const auto id = native_machines::model_id(engine.placed_model(site, slot), framework::station_item_id_limit);
    return id.empty() ? native_machines::model_id(metadata, framework::station_item_id_limit) : id;
}

bool eligible(uintptr_t site, const PlacedMachine& machine) {
    if (engine.player_actor(site, machine.machine)) return false;
    const auto id = placed_model(site, machine.slot, machine.metadata);
    return !id.empty() && id != station_model &&
        native_machines::model_id(machine.metadata, framework::station_item_id_limit) != station_model;
}

std::vector<PlacedMachine> snapshot(uintptr_t site) {
    const auto world = roster(site);
    const auto model_slots = models(site);
    const auto hitchable = native_machines::read_slots(site, hitchable_machines_offset, hitchable_machines_end_offset);
    if (!world.valid() || !model_slots.valid() || !hitchable.valid() ||
        world.size() > (std::numeric_limits<int32_t>::max)())
        throw std::runtime_error("Invalid native equipment roster");
    std::set<uintptr_t> seen;
    std::vector<PlacedMachine> machines;
    for (size_t slot = 0; slot < world.size(); ++slot) {
        const auto machine = world.at(slot);
        if (!machine) continue;
        if (!seen.insert(machine).second) throw std::runtime_error("One machine occupied multiple native slots");
        const PlacedMachine record{slot, machine, model_slots.at(slot)};
        if (eligible(site, record)) machines.push_back(record);
    }
    return machines;
}

bool same_machine(uintptr_t site, const PlacedMachine& machine) {
    return roster(site).at(machine.slot) == machine.machine && models(site).at(machine.slot) == machine.metadata;
}

bool approved_machine(const Plan& plan, size_t slot) {
    const auto found = std::lower_bound(plan.machines.begin(), plan.machines.end(), slot,
        [](const PlacedMachine& machine, size_t index) { return machine.slot < index; });
    return found != plan.machines.end() && found->slot == slot && same_machine(plan.site, *found) &&
        eligible(plan.site, *found);
}

bool references_tail(TowReference reference, uintptr_t tail) {
    return reference.target && (reference.uses_hitch_interface
        ? engine.matches_hitch_endpoint(tail, reference.target)
        : reference.target == tail);
}

std::string_view model_for_machine(uintptr_t site, uintptr_t machine) {
    const auto placed = roster(site);
    const auto metadata = models(site);
    for (size_t slot = 0; slot < placed.size(); ++slot) {
        if (placed.at(slot) != machine) continue;
        const auto id = placed_model(site, slot, metadata.at(slot));
        if (!id.empty()) return id;
        return "unknown model";
    }
    return "unplaced native machine";
}

const char* detach_tows(const Plan& plan, const std::set<size_t>& members,
                        std::set<uintptr_t>& failed_links, bool& detached) {
    const auto site = plan.site;
    const auto placed = roster(site);
    const auto hitchable = native_machines::read_slots(site, hitchable_machines_offset, hitchable_machines_end_offset);
    if (!placed.valid() || !hitchable.valid()) return "could not read the live tow registries";

    std::set<uintptr_t> receivers;
    for (size_t i = 0; i < hitchable.size(); ++i) {
        if (const auto machine = hitchable.at(i)) receivers.insert(machine);
    }
    std::set<uintptr_t> live = receivers;
    for (size_t i = 0; i < placed.size(); ++i) {
        if (const auto machine = placed.at(i)) live.insert(machine);
    }
    std::set<uintptr_t> group;
    for (const auto slot : members) group.insert(placed.at(slot));

    // The native remover handles connections within a verified removal group.
    // Only detach links that cross the group's boundary.
    std::set<uintptr_t> detach_tails, involved;
    for (const auto slot : members) {
        const auto machine = placed.at(slot);
        if (receivers.count(machine)) {
            if (const auto parent = engine.tow_parent(machine)) {
                if (parent == machine) return "the registered hitch receiver reports itself as its tow parent";
                if (!live.count(parent) && !engine.registered_tug(site, parent))
                    return "registered hitch receiver has a tow parent absent from native machine registries";
                if (!group.count(parent)) {
                    detach_tails.insert(machine);
                    involved.insert(machine);
                    involved.insert(parent);
                }
            }
        }
        const auto reference = engine.tow_reference(site, machine);
        bool resolved = !reference.target;
        for (const auto tail : receivers) {
            if (tail == machine || engine.tow_parent(tail) != machine) continue;
            if (!group.count(tail)) {
                detach_tails.insert(tail);
                involved.insert(machine);
                involved.insert(tail);
            }
            if (references_tail(reference, tail)) resolved = true;
        }
        if (!resolved) return reference.uses_hitch_interface
            ? "outgoing hitch or attachment has no matching registered receiver with a reciprocal link"
            : "outgoing payload has no matching registered receiver with a reciprocal tow link";
    }
    if (detach_tails.empty()) return nullptr;
    for (size_t i = 0; i < placed.size(); ++i) {
        if (!involved.count(placed.at(i))) continue;
        if (engine.occupied(site, i)) return "an occupied vehicle is part of the tow connection";
        if (!approved_machine(plan, i)) return "a protected machine is part of the tow connection";
    }
    for (const auto machine : involved) {
        if (failed_links.count(machine)) return "the game could not release a connection on this machine";
    }
    for (const auto tail : detach_tails) {
        const auto parent = engine.tow_parent(tail);
        if (!parent) continue;
        const auto source = model_for_machine(site, parent);
        const auto receiver = model_for_machine(site, tail);
        framework::log(LogLevel::info, "debug cleanup", "Releasing registered tow receiver %.*s from %.*s",
                       static_cast<int>(receiver.size()), receiver.data(),
                       static_cast<int>(source.size()), source.data());
        engine.detach_from_tug(site, tail);
        if (engine.tow_parent(tail) || references_tail(engine.tow_reference(site, parent), tail)) {
            failed_links.insert(tail);
            failed_links.insert(parent);
            return "the game did not fully release the connection";
        }
        detached = true;
    }
    return nullptr;
}

const char* read_removal_group(const Plan& plan, const PlacedMachine& machine, std::set<size_t>& members) {
    if (!approved_machine(plan, machine.slot)) return "the machine is no longer eligible";
    if (!engine.can_remove_head(plan.site, machine.slot)) return "the game does not remove this machine on its own";

    struct Group {
        NativeIndices indices;
        ~Group() { if (indices.first) engine.release(indices.first, indices.capacity - indices.first); }
    } group;
    engine.group(&group.indices, plan.site, machine.slot);
    const auto& indices = group.indices;
    if (!indices.first || indices.end <= indices.first || indices.capacity < indices.end ||
        (indices.end - indices.first) % sizeof(size_t)) return "could not verify the native removal group";
    const auto* first = reinterpret_cast<const size_t*>(indices.first);
    const auto* end = reinterpret_cast<const size_t*>(indices.end);
    if (*first != machine.slot) return "unexpected native removal group";
    for (auto index = first; index != end; ++index) {
        if (!members.insert(*index).second) return "duplicate member in the native removal group";
        if (!approved_machine(plan, *index)) return "part of a removal group with a protected machine";
        if (engine.occupied(plan.site, *index)) return "an occupied vehicle is part of the removal group";
    }
    return nullptr;
}

const char* prepare_removal(const Plan& plan, const PlacedMachine& machine, std::set<uintptr_t>& failed_links) {
    std::set<size_t> members;
    if (const char* reason = read_removal_group(plan, machine, members)) return reason;
    const auto placed = roster(plan.site);
    for (const auto slot : members) {
        if (failed_links.count(placed.at(slot))) return "the game could not release a connection on this machine";
    }
    bool detached = false;
    if (const char* reason = detach_tows(plan, members, failed_links, detached)) return reason;
    if (detached) {
        std::set<size_t> updated;
        if (const char* reason = read_removal_group(plan, machine, updated)) return reason;
        if (updated != members) return "the native removal group changed after unlinking";
    }
    return engine.refusal(plan.site, machine.slot);
}

const char* invalid_plan(const Plan& plan, uintptr_t site) {
    if (plan.site != site || active_session(site) != plan.session)
        return "Debug cleanup canceled because the active site or ownership mode changed.";
    if (const char* reason = busy_reason(site)) return reason;
    if (snapshot(site) != plan.machines)
        return "The placed equipment roster changed. Open debug cleanup again to review it.";
    return nullptr;
}

void execute(Plan plan, uintptr_t site) {
    if (const char* reason = invalid_plan(plan, site)) {
        notify(reason);
        return;
    }
    size_t attempted = 0;
    std::vector<std::string> refusals(plan.machines.size());
    std::set<size_t> attempted_slots;
    std::set<uintptr_t> failed_links;
    bool progress, stopped = false;
    do {
        progress = false;
        for (size_t i = 0; i < plan.machines.size(); ++i) {
            const auto& machine = plan.machines[i];
            if (!same_machine(site, machine) || attempted_slots.count(machine.slot)) continue;
            if (const char* reason = busy_reason(site)) {
                framework::log(LogLevel::warning, "debug cleanup", "%s", reason);
                stopped = true;
                break;
            }
            try {
                const char* reason = prepare_removal(plan, machine, failed_links);
                if (!reason) {
                    ++attempted;
                    attempted_slots.insert(machine.slot);
                    engine.remove(site, static_cast<uint32_t>(machine.slot));
                    if (same_machine(site, machine)) reason = "native removal refused";
                    else progress = true;
                }
                refusals[i] = reason ? reason : "";
            } catch (const std::exception& error) {
                framework::log(LogLevel::error, "debug cleanup", "Stopped at placed machine %zu: %s", machine.slot, error.what());
                stopped = true;
                break;
            }
        }
        // A rejected attachment may become removable after the machine ahead of it is gone.
    } while (progress && !stopped);

    size_t remaining = 0;
    for (size_t i = 0; i < plan.machines.size(); ++i) {
        const auto& machine = plan.machines[i];
        if (!same_machine(site, machine)) continue;
        ++remaining;
        const auto id = placed_model(site, machine.slot, machine.metadata);
        framework::log(LogLevel::warning, "debug cleanup", "Placed machine %zu (%.*s) left on site: %s",
                       machine.slot, static_cast<int>(id.size()), id.data(),
                       refusals[i].empty() ? "cleanup stopped before removal" : refusals[i].c_str());
    }
    const auto removed = plan.machines.size() - remaining;
    char result[160]{};
    if (remaining)
        std::snprintf(result, sizeof result, "Debug cleanup removed %zu of %zu placed items. See the mod log for refusals.",
                      removed, plan.machines.size());
    else std::snprintf(result, sizeof result, "Debug cleanup removed %zu placed item%s.", removed, removed == 1 ? "" : "s");
    notify(result);
    framework::log(LogLevel::info, "debug cleanup", "%s Native removal called %zu time(s).", result, attempted);
}

void after_roster_tick(uintptr_t site, bool log_refusals) {
    reinterpret_cast<void (*)(uintptr_t, bool)>(original_tick)(site, log_refusals);
    if (installed) track_linked_vehicles(site);
    if (!installed || !queued) return;
    auto confirmed = std::exchange(queued, std::nullopt);
    try {
        execute(std::move(*confirmed), site);
    } catch (const std::exception& error) {
        notify("Debug cleanup stopped. Check the mod log and inspect the site before saving.");
        framework::log(LogLevel::error, "debug cleanup", "%s", error.what());
    }
}

bool pause_visible() {
    const auto* pause = ImGui::FindWindowByName(pause_window);
    return pause && pause->LastFrameActive >= ImGui::GetFrameCount() - 1;
}

void begin_review(uintptr_t site) {
    const auto token = active_session(site);
    if (!token) return;
    if (const char* reason = busy_reason(site)) {
        notify(reason);
        return;
    }
    try {
        auto machines = snapshot(site);
        if (machines.empty()) notify("There is no placed equipment that debug cleanup can despawn.");
        else review = Plan{site, token, std::move(machines)};
    } catch (const std::exception& error) {
        notify("Debug cleanup couldn't read the equipment roster. See the mod log.");
        framework::log(LogLevel::warning, "debug cleanup", "%s", error.what());
    }
}

bool install(const MLApi& api) {
    if (!native_build::supported(api)) return false;

    constexpr uint8_t roster_tick_prologue[]{0x41,0x56,0x55,0x57,0x56,0x53,0x48,0x83,0xec,0x70};
    constexpr uint8_t walking_prologue[]{0x48,0x83,0xec,0x38,0x49,0x89,0xca,0x83,0xb9,0xf0,0x54,0x01,0x00,0x02};
    constexpr uint8_t player_actor_prologue[]{0x4c,0x8b,0x89,0xf0,0x1f,0x01,0x00,0x49,0x8b,0x41,0x10,0x4d,0x8b,0x41,0x30};
    constexpr uint8_t placed_model_prologue[]{0x57,0x56,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x81,0x10,0x51,0x01,0x00};
    constexpr uint8_t removal_head_prologue[]{0x56,0x53,0x48,0x83,0xec,0x28,0x48,0x89,0xcb,0x48,0x89,0xd6};
    constexpr uint8_t removal_refusal_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xec,0x78};
    constexpr uint8_t removal_group_prologue[]{0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xec,0x30,0x48,0x89,0xce};
    constexpr uint8_t occupied_prologue[]{0x48,0x8b,0x81,0xb8,0x55,0x01,0x00,0x44,0x8b,0x91,0xb4,0x55,0x01,0x00};
    constexpr uint8_t detach_from_tug_prologue[]{0x57,0x56,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x9a,0xe8,0x0f,0x00,0x00};
    constexpr uint8_t excavator_prologue[]{0x48,0x8b,0x89,0x10,0x18,0x01,0x00,0xe9,0x54,0xd2,0xfe,0xff};
    constexpr uint8_t carrier_prologue[]{0x48,0x8b,0x89,0x18,0x18,0x01,0x00,0xe9,0xf4,0x8e,0xfe,0xff};
    constexpr uint8_t pin_hitch_prologue[]{0x56,0x53,0x48,0x83,0xec,0x28,0x48,0x89,0xce,0x48,0x8b,0x89,0x38,0x16,0x01,0x00};
    constexpr uint8_t release_vector_prologue[]{0xe9,0xdb,0xff,0xff,0xff};
    const auto matches = [&](uint32_t rva, const auto& bytes) {
        return std::memcmp(api.game + rva, bytes, sizeof bytes) == 0;
    };
    if (!matches(roster_tick_rva, roster_tick_prologue) || !matches(walking_rva, walking_prologue) ||
        !matches(player_actor_rva, player_actor_prologue) || !matches(placed_model_rva, placed_model_prologue) ||
        !matches(removal_head_rva, removal_head_prologue) ||
        !matches(removal_refusal_rva, removal_refusal_prologue) || !matches(removal_group_rva, removal_group_prologue) ||
        !matches(occupied_rva, occupied_prologue) || !matches(detach_from_tug_rva, detach_from_tug_prologue) ||
        !matches(excavator_rva, excavator_prologue) || !matches(carrier_rva, carrier_prologue) ||
        !matches(pin_hitch_rva, pin_hitch_prologue) || !matches(remove_vehicle_rva, remove_vehicle_prologue) ||
        !matches(release_vector_rva, release_vector_prologue)) return false;

    excavator = reinterpret_cast<LookupMachine>(api.game + excavator_rva);
    carrier = reinterpret_cast<LookupMachine>(api.game + carrier_rva);
    pin_hitch = reinterpret_cast<LookupMachine>(api.game + pin_hitch_rva);
    engine = {
        reinterpret_cast<decltype(engine.walking)>(api.game + walking_rva),
        reinterpret_cast<decltype(engine.player_actor)>(api.game + player_actor_rva),
        reinterpret_cast<decltype(engine.placed_model)>(api.game + placed_model_rva),
        reinterpret_cast<decltype(engine.can_remove_head)>(api.game + removal_head_rva),
        reinterpret_cast<decltype(engine.refusal)>(api.game + removal_refusal_rva),
        reinterpret_cast<decltype(engine.group)>(api.game + removal_group_rva),
        reinterpret_cast<decltype(engine.occupied)>(api.game + occupied_rva), &native_tow_parent,
        &native_tow_reference, &native_matches_hitch_endpoint, &native_registered_tug,
        reinterpret_cast<decltype(engine.detach_from_tug)>(api.game + detach_from_tug_rva),
        reinterpret_cast<decltype(engine.remove)>(api.game + remove_vehicle_rva),
        reinterpret_cast<decltype(engine.release)>(api.game + release_vector_rva),
    };
    loader = &api;
    installed = api.HookCall(mod_id, 0x1160206, roster_tick_rva, reinterpret_cast<void*>(&after_roster_tick), &original_tick);
    return installed;
}
void close_review() {
    if (!review) return;
    review.reset();
    auto* host = ImGui::FindWindowByName(review_host);
    if (!host) return;
    const auto popup = host->GetID(review_popup);
    const auto& stack = ImGui::GetCurrentContext()->OpenPopupStack;
    for (int i = 0; i < stack.Size; ++i) {
        if (stack[i].PopupId != popup) continue;
        ImGui::ClosePopupToLevel(i, true);
        break;
    }
}

void draw_confirmation(uintptr_t site, const MLImGui& captured) {
    if (!review) return;
    const auto typography = gui::paper_typography(captured);
    const gui::PaperDialog dialog(review_host, review_popup, spawner_caption,
                                  460.f * gui::paper_scale(typography), typography);
    if (!dialog) return;
    if (dialog.close_requested() || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        review.reset();
        dialog.close();
        return;
    }
    const auto count = review->machines.size();
    ImGui::TextWrapped("Despawn %zu placed item%s, including owned vehicles, trailers, and attachments?",
                       count, count == 1 ? "" : "s");
    ImGui::TextWrapped("The Forward Station stays on the map. The game may keep equipment it cannot safely remove.");
    const bool cancel = gui::paper_button("Cancel");
    ImGui::SameLine();
    const bool confirm = gui::paper_button("Despawn equipment", {}, gui::PaperAction::primary);
    if (!cancel && !confirm) return;
    if (confirm && !cancel) {
        try {
            if (const char* reason = invalid_plan(*review, site)) notify(reason);
            else queued = std::move(review);
        } catch (const std::exception& error) {
            notify("Debug cleanup couldn't recheck the equipment roster. See the mod log.");
            framework::log(LogLevel::warning, "debug cleanup", "%s", error.what());
        }
    }
    review.reset();
    dialog.close();
}

void draw_spawner_button(uintptr_t site, ImGuiWindow& window, const ImGuiWindow& rows, const MLImGui& captured) {
    auto* font = static_cast<ImFont*>(captured.font_bold);
    if (!font) return;
    // The loader scales the sheet padding from 26 logical pixels.
    const float scale = window.WindowPadding.x / 26.f;
    if (!std::isfinite(scale) || scale <= 0.f) return;
    const float height = 20.f * scale;
    const auto footer_end = window.DC.CursorPosPrevLine;
    const float rows_bottom = rows.Pos.y + rows.Size.y;
    const float inset = gui::paper_button_outset();
    const float right = window.WorkRect.Max.x - inset;
    float x = window.WorkRect.Min.x + inset;
    float y = footer_end.y - 33.f * scale;
    // Stock status text uses the same blank area for a few seconds after an
    // order. When it has drawn text there, place the button beside the small print.
    const auto& draw_list = *window.DrawList;
    const auto white = draw_list._Data->TexUvWhitePixel;
    if (std::any_of(draw_list.VtxBuffer.begin(), draw_list.VtxBuffer.end(), [&](const ImDrawVert& vertex) {
        return vertex.pos.y > rows_bottom && vertex.pos.y < footer_end.y - 8.f * scale &&
               (vertex.uv.x != white.x || vertex.uv.y != white.y);
    })) {
        x = footer_end.x + 8.f * scale + inset;
        y = footer_end.y + (window.DC.PrevLineSize.y - height) * 0.5f;
    }
    if (y < rows_bottom + 4.f * scale || y + height > window.InnerClipRect.Max.y) return;

    if (ImGui::Begin(spawner_window, nullptr, window.Flags)) {
        const float available = right - x;
        const float pad = 8.f * scale;
        const auto nominal = gui::text_size(*font, 12.f * scale, spawner_caption).x;
        if (nominal > 0.f && available > 2.f * pad) {
            const float pixels = 12.f * scale * std::min(1.f, (available - 2.f * pad) / nominal);
            ImGui::PushFont(font, pixels);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(pad, 0.f));
            const auto previous_cursor = window.DC.CursorPos;
            const bool previous_explicit_position = window.DC.IsSetPos;
            ImGui::SetCursorScreenPos({x, y});
            ImGui::PushID(mod_id);
            if (gui::paper_button(spawner_caption, {std::min(available, nominal + 2.f * pad), height}) &&
                !review && !queued && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))
                begin_review(site);
            ImGui::PopID();
            window.DC.CursorPos = previous_cursor;
            window.DC.IsSetPos = previous_explicit_position;
            ImGui::PopStyleVar();
            ImGui::PopFont();
        }
    }
    ImGui::End();
}

void finish_spawner_frame(ImGuiContext* context, ImGuiContextHook* hook) {
    ImGui::RemoveContextHook(context, hook->HookId);
    const auto data = std::exchange(cleanup_frame, {});
    const gui::FrameScope frame(data.gui);
    if (!frame || data.gui.context != context || data.number != context->FrameCount) return;
    const auto session = active_session(data.site);
    const bool paused = pause_visible();
    if (queued && (paused || queued->site != data.site || queued->session != session)) {
        queued.reset();
        notify("Debug cleanup canceled. Return to the site and review it again.");
    }

    auto* window = ImGui::FindWindowByName(spawner_window);
    if (!session || paused || !window || !window->Active || window->Hidden ||
        window->LastFrameActive != data.number ||
        (review && (review->site != data.site || review->session != session))) {
        close_review();
        return;
    }
    const auto rows_id = window->GetID(spawner_rows);
    for (auto* child : window->DC.ChildWindows) {
        if (child->ChildId != rows_id || child->LastFrameActive != data.number) continue;
        draw_spawner_button(data.site, *window, *child, data.gui);
        draw_confirmation(data.site, data.gui);
        return;
    }
    close_review();
}

void schedule_spawner_footer(uintptr_t site, const MLImGui& captured) {
    auto* context = static_cast<ImGuiContext*>(captured.context);
    if (!context || !context->WithinFrameScope) return;
    const int number = context->FrameCount;
    if (cleanup_frame.gui.context == context && cleanup_frame.number == number) return;
    cleanup_frame = {captured, site, number};

    // Mod Loader 4.0.1 dispatches ML_FRAME before drawing the F10 sheet.
    // Append in the same ImGui frame, after the loader finishes the sheet.
    ImGuiContextHook hook{};
    hook.Type = ImGuiContextHookType_EndFramePre;
    hook.Callback = &finish_spawner_frame;
    ImGui::AddContextHook(context, &hook);
}
} // namespace cleanup
} // namespace

bool initialize_vehicle_cleanup(const MLApi& api) { return cleanup::install(api); }

bool remove_stale_linked_vehicle(uintptr_t site, uint32_t slot) {
    using namespace cleanup;
    if (!installed) return false;
    const PlacedMachine machine{slot, roster(site).at(slot), models(site).at(slot)};
    if (!machine.machine || !machine.metadata) return false;
    const Plan plan{site, 0, {machine}};
    std::set<uintptr_t> failed_links;
    if (prepare_removal(plan, machine, failed_links)) return false;
    return engine.remove(site, slot) && !same_machine(site, machine);
}

void track_vehicle_cleanup_frame(const MLApi& api, uintptr_t site) {
    if (cleanup::installed) cleanup::schedule_spawner_footer(site, cleanup::gui::capture(api));
}
