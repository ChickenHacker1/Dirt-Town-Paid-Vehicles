#include "../vehicle_cleanup.cpp"

#include <array>
#include <cassert>

namespace {
using namespace cleanup;
using native_machines::dispatch_targets_offset;
constexpr size_t slots = 12;
enum class Connection { payload, attachment, tow_eye, carrier };
struct Machine {
    uintptr_t vtable;
    bool actor;
    uintptr_t parent = 0;
    TowReference outgoing{};
    Connection connection = Connection::payload;
    uintptr_t endpoint = 0;
};

struct World {
    std::vector<uintptr_t> memory = std::vector<uintptr_t>(read_only_world_offset / sizeof(uintptr_t) + 1);
    std::array<uintptr_t, slots> machines{}, metadata{}, hitchables{};
    std::array<Machine, slots> objects{};
    std::array<native_machines::ModelId, slots> ids{}, attachment_ids{};
    std::array<std::vector<size_t>, slots> groups{};
    std::array<const char*, slots> refusals{};
    std::array<bool, slots> non_heads{}, fails{}, occupied{};
    std::array<uintptr_t, carried_vehicle_virtual_offset / sizeof(uintptr_t) + 1> vtable{};
    std::vector<size_t> attempts;
    std::vector<uintptr_t> detach_attempts;
    std::set<uintptr_t> registered_tugs;
    bool refuse_detach = false;
    bool retain_parent_link = false;
    std::set<std::string_view> owned;
    bool on_foot = true;
    bool online = false;
    bool ownership = true;
    uint64_t token = 1;
    size_t phase_calls = 0;

    uintptr_t site() { return reinterpret_cast<uintptr_t>(memory.data()); }
    template <typename T> void write(size_t offset, T value) {
        std::memcpy(reinterpret_cast<uint8_t*>(memory.data()) + offset, &value, sizeof value);
    }

    World() {
        using namespace native_machines;
        write(world_machines_offset, reinterpret_cast<uintptr_t>(machines.data()));
        write(world_machines_end_offset, reinterpret_cast<uintptr_t>(machines.data() + machines.size()));
        write(world_model_data_offset, reinterpret_cast<uintptr_t>(metadata.data()));
        write(world_model_data_end_offset, reinterpret_cast<uintptr_t>(metadata.data() + metadata.size()));
        write(dispatch_targets_offset, uint64_t{0xFFFFFFFFFFFFFFFFull});
        write(hitchable_machines_offset, reinterpret_cast<uintptr_t>(hitchables.data()));
        write(hitchable_machines_end_offset, reinterpret_cast<uintptr_t>(hitchables.data() + hitchables.size()));
        vtable[work_attachment_virtual_offset / sizeof(uintptr_t)] = reinterpret_cast<uintptr_t>(+[](uintptr_t machine) {
            const auto& object = *reinterpret_cast<const Machine*>(machine);
            return object.connection == Connection::attachment ? object.endpoint : uintptr_t{};
        });
        vtable[hitch_eye_virtual_offset / sizeof(uintptr_t)] = reinterpret_cast<uintptr_t>(+[](uintptr_t machine) {
            const auto& object = *reinterpret_cast<const Machine*>(machine);
            return object.connection == Connection::tow_eye ? object.endpoint : uintptr_t{};
        });
        vtable[carried_vehicle_virtual_offset / sizeof(uintptr_t)] = reinterpret_cast<uintptr_t>(+[](uintptr_t machine) {
            const auto& object = *reinterpret_cast<const Machine*>(machine);
            return object.connection == Connection::carrier ? object.endpoint : uintptr_t{};
        });
    }
    void put(size_t slot, const char* id, bool attachment = false, bool actor = false) {
        objects[slot] = {reinterpret_cast<uintptr_t>(vtable.data()), actor};
        ids[slot] = attachment ? native_machines::ModelId{} : native_machines::ModelId{id, std::strlen(id)};
        attachment_ids[slot] = attachment ? native_machines::ModelId{id, std::strlen(id)} : native_machines::ModelId{};
        machines[slot] = reinterpret_cast<uintptr_t>(&objects[slot]);
        metadata[slot] = reinterpret_cast<uintptr_t>(&ids[slot]);
    }

    void tow(size_t tug, size_t tail, Connection connection = Connection::payload) {
        auto& receiver = objects[tail];
        receiver.connection = connection;
        receiver.endpoint = connection == Connection::payload ? machines[tail] : reinterpret_cast<uintptr_t>(&receiver.endpoint);
        objects[tug].outgoing = {receiver.endpoint, connection != Connection::payload};
        receiver.parent = machines[tug];
        hitchables[tail] = machines[tail];
    }
};

World* world;
std::vector<std::string> messages;

void setup(World& instance) {
    world = &instance;
    review.reset();
    queued.reset();
    messages.clear();
    static MLApi shim{};
    shim.Toast = +[](const char* message) { messages.emplace_back(message); };
    loader = &shim;
    installed = true;
    original_tick = reinterpret_cast<void*>(+[](uintptr_t, bool) { ++world->phase_calls; });
    engine = {
        +[](uintptr_t site) { assert(site == world->site()); return world->on_foot; },
        +[](uintptr_t, uintptr_t machine) {
            return reinterpret_cast<const Machine*>(machine)->actor ? machine : uintptr_t{};
        },
        +[](uintptr_t, size_t index) {
            const auto& attachment = world->attachment_ids[index];
            return attachment.data ? reinterpret_cast<uintptr_t>(&attachment) : world->metadata[index];
        },
        +[](uintptr_t, size_t index) {
            return !world->non_heads[index] &&
                (!world->attachment_ids[index].data || world->objects[index].parent == 0);
        },
        +[](uintptr_t, size_t index) { return world->refusals[index]; },
        +[](NativeIndices* out, uintptr_t, size_t index) {
            const auto& members = world->groups[index];
            auto* data = new size_t[members.size() + 1];
            data[0] = index;
            std::copy(members.begin(), members.end(), data + 1);
            const auto first = reinterpret_cast<uintptr_t>(data);
            const auto end = first + (members.size() + 1) * sizeof(size_t);
            *out = {first, end, end};
            return out;
        },
        +[](uintptr_t, size_t index) { return world->occupied[index]; },
        +[](uintptr_t machine) {
            assert(std::find(world->hitchables.begin(), world->hitchables.end(), machine) != world->hitchables.end());
            return reinterpret_cast<Machine*>(machine)->parent;
        },
        +[](uintptr_t, uintptr_t machine) { return reinterpret_cast<Machine*>(machine)->outgoing; },
        &native_matches_hitch_endpoint,
        +[](uintptr_t, uintptr_t candidate) { return world->registered_tugs.count(candidate) != 0; },
        +[](uintptr_t site, uintptr_t tail) {
            assert(site == world->site() && world->phase_calls && world->on_foot);
            world->detach_attempts.push_back(tail);
            if (world->refuse_detach) return;
            auto* vehicle = reinterpret_cast<Machine*>(tail);
            auto* parent = reinterpret_cast<Machine*>(vehicle->parent);
            assert(parent && parent->outgoing.target == vehicle->endpoint);
            if (!world->retain_parent_link) parent->outgoing = {};
            vehicle->parent = 0;
        },
        +[](uintptr_t site, uint32_t index) {
            assert(site == world->site() && world->phase_calls && world->on_foot);
            world->attempts.push_back(index);
            if (world->fails[index]) return false;
            const auto assert_no_external_link = [&](size_t current) {
                const auto& machine = world->objects[current];
                assert(!machine.actor);
                for (size_t other = 0; other < slots; ++other) {
                    if (!world->machines[other] || other == index) continue;
                    const auto& group = world->groups[index];
                    if (std::find(group.begin(), group.end(), other) != group.end()) continue;
                    assert(!world->hitchables[current] || machine.parent != world->machines[other]);
                    assert(!machine.outgoing.target || machine.outgoing.target != world->objects[other].endpoint);
                    assert(!world->hitchables[other] || world->objects[other].parent != world->machines[current]);
                    assert(!world->objects[other].outgoing.target ||
                           world->objects[other].outgoing.target != machine.endpoint);
                }
            };
            assert_no_external_link(index);
            for (const auto member : world->groups[index]) assert_no_external_link(member);
            for (const auto member : world->groups[index]) {
                world->machines[member] = 0;
                world->hitchables[member] = 0;
            }
            world->machines[index] = 0;
            world->hitchables[index] = 0;
            return true;
        },
        +[](uintptr_t address, size_t bytes) {
            assert(bytes >= sizeof(size_t) && bytes % sizeof(size_t) == 0);
            delete[] reinterpret_cast<size_t*>(address);
        },
    };
}

void expect_message(const char* text) {
    if (messages.empty() || messages.back().find(text) == std::string::npos)
        std::fprintf(stderr, "Expected %s, last notice was %s\n", text, messages.empty() ? "(none)" : messages.back().c_str());
    assert(!messages.empty() && messages.back().find(text) != std::string::npos);
}

void verify_scope_and_changes() {
    World fixture;
    setup(fixture);
    fixture.put(0, "player", false, true);
    fixture.put(2, "forward_station", true);
    begin_review(fixture.site());
    assert(!review);
    expect_message("no placed equipment");

    fixture.put(3, "dozer");
    fixture.ownership = false;
    begin_review(fixture.site());
    assert(!review);
    fixture.ownership = true;
    fixture.online = true;
    begin_review(fixture.site());
    assert(!review);
    fixture.online = false;
    fixture.write(editor_mode_offset, uint8_t{1});
    begin_review(fixture.site());
    assert(!review);
    fixture.write(editor_mode_offset, uint8_t{0});
    fixture.write(read_only_world_offset, uint8_t{1});
    begin_review(fixture.site());
    assert(!review);
    fixture.write(read_only_world_offset, uint8_t{0});
    fixture.on_foot = false;
    begin_review(fixture.site());
    assert(!review);
    expect_message("Step out");
    fixture.on_foot = true;
    fixture.write(dispatch_targets_offset, uint64_t{0xFFFFFFFF00000000ull});
    begin_review(fixture.site());
    assert(!review);
    expect_message("Forward Station");
    fixture.write(dispatch_targets_offset, uint64_t{0xFFFFFFFFFFFFFFFFull});

    fixture.machines[4] = fixture.machines[3];
    begin_review(fixture.site());
    assert(!review);
    expect_message("couldn't read the equipment roster");
    fixture.machines[4] = 0;

    begin_review(fixture.site());
    assert(review && review->machines.size() == 1);
    queued = std::exchange(review, std::nullopt);
    ++fixture.token; // A new visit can reuse the same native address.
    after_roster_tick(fixture.site(), false);
    expect_message("active site or ownership mode changed");

    begin_review(fixture.site());
    queued = std::exchange(review, std::nullopt);
    fixture.put(4, "dozer");
    after_roster_tick(fixture.site(), false);
    expect_message("placed equipment roster changed");

    begin_review(fixture.site());
    queued = std::exchange(review, std::nullopt);
    fixture.on_foot = false;
    after_roster_tick(fixture.site(), false);
    expect_message("Step out");
    assert(fixture.attempts.empty() && fixture.phase_calls == 3);
}

void verify_groups_and_refusals() {
    World fixture;
    setup(fixture);
    fixture.put(0, "player", false, true);
    fixture.put(1, "dozer");
    fixture.put(2, "dozer");
    fixture.put(3, "workshop_hauler");
    fixture.put(4, "standalone_trailer", true);
    fixture.put(5, "forklift");
    fixture.put(6, "standalone_bucket", true);
    fixture.put(7, "excavator");
    fixture.put(8, "loader");
    fixture.put(9, "roller");
    fixture.put(10, "forward_station", true);
    fixture.put(11, "pickup");
    fixture.owned.insert("pickup");
    fixture.groups[2] = {3};
    fixture.non_heads[3] = true;
    fixture.groups[5] = {10};
    fixture.tow(7, 4, Connection::tow_eye);
    fixture.refusals[8] = "somebody is in it";
    fixture.fails[9] = true;
    const auto trailer = fixture.machines[4];
    begin_review(fixture.site());
    assert(review && review->machines.size() == 10);
    queued = std::exchange(review, std::nullopt);
    after_roster_tick(fixture.site(), false);
    assert((fixture.attempts == std::vector<size_t>{1, 2, 6, 7, 9, 11, 4}));
    assert(fixture.machines[0] && fixture.machines[10] && !fixture.machines[4] &&
           !fixture.machines[6] && !fixture.machines[11] && fixture.owned.count("pickup"));
    assert(!fixture.machines[1] && !fixture.machines[2] && !fixture.machines[3]);
    assert(fixture.machines[5] && !fixture.machines[7] && fixture.machines[8] && fixture.machines[9]);
    assert((fixture.detach_attempts == std::vector<uintptr_t>{trailer}) && !fixture.objects[4].parent);
    expect_message("removed 7 of 10");
    after_roster_tick(fixture.site(), false);
    assert(fixture.attempts.size() == 7 && fixture.machines[5] && fixture.machines[10]);
}

void verify_linked_removal() {
    World fixture;
    setup(fixture);
    fixture.put(1, "dozer");
    fixture.put(2, "dozer");
    fixture.put(3, "trailer", true);
    after_roster_tick(fixture.site(), false);

    fixture.groups[1] = {3};
    assert(!remove_stale_linked_vehicle(fixture.site(), 1));
    assert(fixture.attempts.empty() && fixture.machines[1] && fixture.machines[3]);
    fixture.groups[1].clear();
    fixture.occupied[1] = true;
    assert(!remove_stale_linked_vehicle(fixture.site(), 1));
    fixture.occupied[1] = false;
    assert(remove_stale_linked_vehicle(fixture.site(), 1));
    assert(!fixture.machines[1] && fixture.machines[2] && fixture.machines[3]);
}

void verify_tow_cleanup() {
    const auto confirm = [](World& fixture) {
        begin_review(fixture.site());
        assert(review);
        queued = std::exchange(review, std::nullopt);
        after_roster_tick(fixture.site(), false);
    };
    for (const bool tug_first : {false, true}) {
        World fixture;
        setup(fixture);
        const auto tug = tug_first ? 1u : 9u;
        const auto tail = tug_first ? 9u : 1u;
        fixture.put(tug, "dozer");
        fixture.put(tail, "workshop_hauler");
        fixture.tow(tug, tail, tug_first ? Connection::payload : Connection::tow_eye);
        // The same address is a counter or flags on another machine class.
        fixture.objects[tug].parent = 0x100000004ull;
        const auto tail_handle = fixture.machines[tail];
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{1, 9}));
        assert((fixture.detach_attempts == std::vector<uintptr_t>{tail_handle}));
        expect_message("removed 2 placed items.");
    }
    for (const bool native_group : {false, true}) {
        World fixture;
        setup(fixture);
        fixture.put(0, "pickup");
        fixture.put(1, "large_bucket", true);
        fixture.put(3, "large_loader");
        fixture.tow(0, 3, Connection::carrier);
        fixture.tow(3, 1, Connection::attachment);
        if (native_group) fixture.groups[3] = {1};
        const auto loader_handle = fixture.machines[3];
        const auto bucket = fixture.machines[1];
        confirm(fixture);
        const auto attempts = native_group ? std::vector<size_t>{0, 3} : std::vector<size_t>{0, 3, 1};
        const auto detaches = native_group
            ? std::vector<uintptr_t>{loader_handle} : std::vector<uintptr_t>{loader_handle, bucket};
        assert(fixture.attempts == attempts && fixture.detach_attempts == detaches && !fixture.machines[1]);
        expect_message("removed 3 placed items.");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(8, "large_bucket", true);
        fixture.put(9, "forward_station");
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{8}));
        assert(fixture.detach_attempts.empty() && !fixture.machines[8] && fixture.machines[9]);
        expect_message("removed 1 placed item.");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(0, "excavator");
        fixture.put(3, "excavator");
        fixture.put(7, "dozer");
        fixture.objects[0].parent = 0x2;
        fixture.objects[3].parent = 0x100000004ull;
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{0, 3, 7}) && fixture.detach_attempts.empty());
        expect_message("removed 3 placed items.");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(3, "excavator");
        // With no registered hitch, a survivor from an earlier run still has its
        // own machine-class state even after the other placed slot is gone.
        fixture.objects[3].parent = 0x100000004ull;
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{3}) && fixture.detach_attempts.empty());
        expect_message("removed 1 placed item.");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(9, "dozer");
        fixture.put(2, "workshop_hauler");
        fixture.put(5, "dozer");
        fixture.tow(9, 2);
        fixture.tow(2, 5, Connection::tow_eye);
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{2, 5, 9}));
        assert(fixture.detach_attempts.size() == 2);
        expect_message("removed 3 placed items.");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(1, "dozer");
        fixture.put(3, "workshop_hauler");
        fixture.tow(1, 3);
        fixture.registered_tugs.insert(fixture.machines[1]);
        fixture.machines[1] = 0; // Old cleanup cleared the placed slot, but the native hitch still owns the counterpart.
        const auto tail = fixture.machines[3];
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{3}));
        assert((fixture.detach_attempts == std::vector<uintptr_t>{tail}));
        expect_message("removed 1 placed item.");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(1, "dozer");
        fixture.put(3, "workshop_hauler");
        fixture.tow(1, 3, Connection::tow_eye);
        fixture.hitchables[3] = fixture.machines[3];
        fixture.machines[3] = 0; // The receiver is live in the hitch registry although its old dispatch index is empty.
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{1}));
        assert((fixture.detach_attempts == std::vector<uintptr_t>{fixture.hitchables[3]}));
        expect_message("removed 1 placed item.");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(1, "dozer");
        fixture.put(3, "workshop_hauler");
        fixture.tow(1, 3);
        fixture.machines[1] = 0; // The apparent tug is gone from all checked native registries.
        confirm(fixture);
        assert(fixture.attempts.empty() && fixture.detach_attempts.empty());
        expect_message("removed 0 of 1");
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(1, "dozer");
        fixture.put(3, "forward_station");
        fixture.tow(1, 3, Connection::tow_eye);
        fixture.hitchables[3] = 0; // An outgoing pointer alone cannot establish a safe receiver.
        confirm(fixture);
        assert(fixture.attempts.empty() && fixture.detach_attempts.empty() && fixture.machines[3]);
        expect_message("removed 0 of 1");
    }
    for (const bool occupied_tows : {false, true}) {
        World fixture;
        setup(fixture);
        fixture.put(1, "pickup");
        fixture.put(3, "workshop_hauler");
        fixture.owned.insert("pickup");
        fixture.tow(occupied_tows ? 1 : 3, occupied_tows ? 3 : 1, Connection::tow_eye);
        fixture.occupied[1] = true;
        confirm(fixture);
        assert(fixture.attempts.empty() && fixture.detach_attempts.empty() && fixture.machines[1] && fixture.machines[3]);
        fixture.occupied[1] = false;
        fixture.refuse_detach = true;
        confirm(fixture);
        assert(fixture.attempts.empty() && fixture.detach_attempts.size() == 1 && fixture.machines[1] && fixture.machines[3]);
        fixture.refuse_detach = false;
        confirm(fixture);
        assert((fixture.attempts == std::vector<size_t>{1, 3}));
        assert(fixture.detach_attempts.size() == 2 && !fixture.machines[1] && !fixture.objects[1].parent &&
            !fixture.objects[1].outgoing.target);
    }
    {
        World fixture;
        setup(fixture);
        fixture.put(1, "pickup");
        fixture.put(3, "workshop_hauler");
        fixture.owned.insert("pickup");
        fixture.tow(1, 3);
        fixture.retain_parent_link = true;
        confirm(fixture);
        assert(fixture.detach_attempts.size() == 1 && fixture.attempts.empty() &&
            fixture.machines[1] && fixture.machines[3]);
        expect_message("removed 0 of 2");
    }
}

void verify_confirmation() {
    World fixture;
    setup(fixture);
    fixture.put(1, "dozer");
    fixture.put(3, "unknown_workshop_id");
    fixture.put(7, "forward_station");
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1440, 900};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    auto* font = io.Fonts->AddFontDefault();
    MLImGui captured{};
    captured.context = ImGui::GetCurrentContext();
    captured.scale = 1.f;
    captured.font_regular = captured.font_bold = font;
    float stock_footer_y = 0;
    auto draw = [&](bool spawner = true, bool pause = false, float width = 500.f, bool stock_note = false) {
        ImGui::NewFrame();
        schedule_spawner_footer(fixture.site(), captured);
        if (pause) {
            ImGui::Begin(pause_window);
            ImGui::End();
        }
        if (spawner) {
            constexpr auto flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoResize;
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {26.f, 20.f});
            ImGui::SetNextWindowPos({830, 100}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({width, 640}, ImGuiCond_Always);
            ImGui::Begin(spawner_window, nullptr, flags);
            ImGui::Dummy({1, 115});
            ImGui::BeginChild(spawner_rows, {0, -76});
            ImGui::TextUnformatted("Spawner list");
            const float rows_bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
            ImGui::EndChild();
            if (stock_note) {
                ImGui::SetCursorScreenPos({ImGui::GetCursorScreenPos().x, rows_bottom + 12.f});
                ImGui::TextUnformatted("The Spawner reported the result of the order.");
            }
            stock_footer_y = rows_bottom + 62.f;
            ImGui::SetCursorScreenPos({ImGui::GetCursorScreenPos().x, stock_footer_y});
            ImGui::TextUnformatted("Dirt Town spawner");
            ImGui::End();
            ImGui::PopStyleVar();
        }
        ImGui::Render();
    };
    draw(true, true);
    assert(!review);
    auto click = [&](ImVec2 point) {
        io.AddMousePosEvent(point.x, point.y);
        draw();
        io.AddMouseButtonEvent(0, true);
        draw();
        io.AddMouseButtonEvent(0, false);
        draw();
    };
    auto open = [&] {
        draw();
        draw();
        const auto* sheet = ImGui::FindWindowByName(spawner_window);
        assert(sheet && sheet->LastFrameActive == ImGui::GetFrameCount() && sheet->BeginCount == 2);
        click({sheet->WorkRect.Min.x + 50.f, sheet->DC.CursorPosPrevLine.y + 10.f});
        assert(review && review->machines.size() == 2 && review->machines.front().slot == 1);
    };
    open();
    assert(review && !queued);
    draw();
    io.AddKeyEvent(ImGuiKey_Escape, true);
    draw();
    assert(!review && !queued && fixture.machines[1]);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();
    after_roster_tick(fixture.site(), false);
    assert(fixture.attempts.empty());

    const auto confirm = [&](bool eligible) {
        open();
        draw();
        draw();
        const auto* dialog = ImGui::FindWindowByName("##paid_vehicle_cleanup");
        assert(dialog && review);
        const auto corner = dialog->DC.CursorPosPrevLine;
        io.AddMousePosEvent(corner.x - 16.f, corner.y + 8.f);
        draw();
        io.AddMouseButtonEvent(0, true);
        draw();
        assert(review && !queued && fixture.machines[1]);
        if (!eligible) fixture.put(8, "new_vehicle");
        io.AddMouseButtonEvent(0, false);
        draw();
        assert(!review && (queued.has_value() == eligible) && fixture.machines[1]);
    };
    confirm(false);
    expect_message("placed equipment roster changed");
    fixture.machines[8] = 0;
    after_roster_tick(fixture.site(), false);
    assert(fixture.attempts.empty());
    open();
    draw(false);
    assert(!queued && !review && fixture.machines[1] && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));

    // Confirmation queues removal for the simulation step.
    confirm(true);
    assert(fixture.attempts.empty());
    after_roster_tick(fixture.site(), false);
    assert(!queued && !fixture.machines[1] && fixture.attempts.size() == 2);
    assert(!fixture.machines[3] && fixture.machines[7]);
    expect_message("removed 2 placed items.");
    draw(true, false, 320.f);
    const auto* narrow = ImGui::FindWindowByName(spawner_window);
    assert(narrow && narrow->LastFrameActive == ImGui::GetFrameCount() && narrow->BeginCount == 2);
    assert(narrow->DC.CursorPosPrevLine.x <= narrow->WorkRect.Max.x);
    assert(narrow->DC.CursorPosPrevLine.y < stock_footer_y - 20.f);
    draw(true, false, 500.f, true);
    assert(narrow->DC.CursorPosPrevLine.y > stock_footer_y - 5.f);
    assert(narrow->DC.CursorPosPrevLine.x <= narrow->WorkRect.Max.x);
    ImGui::DestroyContext();
}
} // namespace

uint64_t gameplay_session_token(uintptr_t site) {
    return site == world->site() && !world->online ? world->token : 0;
}

bool ownership_active(uintptr_t site) { return gameplay_session_token(site) && world->ownership; }
void track_linked_vehicles(uintptr_t) noexcept {}

int main() {
    verify_scope_and_changes();
    verify_groups_and_refusals();
    verify_linked_removal();
    verify_tow_cleanup();
    verify_confirmation();
    std::puts("Station cleanup verified: owned and unlisted equipment, attached and loose buckets, native groups, and station protection.");
}
