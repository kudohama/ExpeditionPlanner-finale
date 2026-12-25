// No game or network needed. Load the Release DLL against a fake SDK host
// and exercise actual ImGui frames, input, and panel scan budgets.
#define NOMINMAX
#include "../POEFixer/plugin_sdk/PluginSDK.h"
#include "../POEFixer/imgui/imgui.h"
#include "../POEFixer/imgui/imgui_internal.h"
#include "../Plugins/ExpeditionPlanner/src/PlannerWindow.h"
#include <chrono>
#include <cstdio>
#include <thread>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
using namespace std::chrono;
static bool placing, completed, loading, changeDuringScan, noPlayer, noStations;
static int pins, releases, invalidPins, uhtredLookups;
static std::vector<uint8_t> walkable(2692*2277/2, 0xff);
static int worldCalls, scans, visited, lootReads;
static bool slowScan, slowUi, panelMode;
static constexpr wchar_t lootPath[] = L"Metadata/Items/WorldItem";
static uint64_t area = 1;

// Simulated Runeshape Combinations UI tree:
//   root(1001) -> window(1002, vis=1)
//     -> title(1003, "Runeshape Combinations", vis=1)
//     -> container(1004, vis=0)  // intermediate container with local visible bit cleared
//       -> list(1005, vis=1, rect=[200,100,400,320])
//         -> row1(1010, vis=1, rect=[210,120,380,40]) -> lbl(1011, "1x Cheap Orb"), sym(1012, 50x50)
//         -> row2(1020, vis=1, rect=[210,180,380,40]) -> lbl(1021, "3x Mid Orb"),   sym(1022, 50x50)
//         -> row3(1030, vis=1, rect=[210,720,380,40]) -> lbl(1031, "1x Uhtred\xE2\x80\x99s Sidereus"), sym(1032, 50x50)
static const char* FakeUiString(uintptr_t node) {
    switch (node) {
        case 1003: return "Runeshape Combinations";
        case 1011: return "1x Cheap Orb";
        case 1021: return "3x Mid Orb";
        case 1031: return "1x Uhtred\xE2\x80\x99s Sidereus";
        default:   return "";
    }
}
static int FakeUiIsVisible(uintptr_t node) {
    if (!panelMode) return node == 1002 ? 0 : 1;
    return node == 1004 ? 0 : 1;
}
static int FakeUiRead(uintptr_t node, UiElementAbi* e) {
    e->valid = 1;
    if (!panelMode) {
        e->parent_addr = 1;
        return 1;
    }
    switch (node) {
        case 1001: e->parent_addr = 0; break;
        case 2:    e->parent_addr = 1001; break;
        case 1002: e->parent_addr = 1001; break;
        case 1003: e->parent_addr = 1002; break;
        case 1004: e->parent_addr = 1002; break;
        case 1005: e->parent_addr = 1004; break;
        case 1010: e->parent_addr = 1005; break;
        case 1011: e->parent_addr = 1010; break;
        case 1012: e->parent_addr = 1010; e->unscaled_width = 50; e->unscaled_height = 50; break;
        case 1020: e->parent_addr = 1005; break;
        case 1021: e->parent_addr = 1020; break;
        case 1022: e->parent_addr = 1020; e->unscaled_width = 50; e->unscaled_height = 50; break;
        case 1030: e->parent_addr = 1005; break;
        case 1031: e->parent_addr = 1030; break;
        case 1032: e->parent_addr = 1030; e->unscaled_width = 50; e->unscaled_height = 50; break;
        default:   e->parent_addr = 1001; break;
    }
    return 1;
}
static int FakeUiRect(uintptr_t node, float* x, float* y, float* w, float* h) {
    if (!panelMode) return 0;
    switch (node) {
        case 1002: *x = 180; *y = 60;  *w = 460; *h = 400; return 1;
        case 1004: *x = 190; *y = 90;  *w = 430; *h = 350; return 1;
        case 1005: *x = 200; *y = 100; *w = 400; *h = 320; return 1;
        case 1010: *x = 210; *y = 120; *w = 380; *h = 40;  return 1;
        case 1020: *x = 210; *y = 180; *w = 380; *h = 40;  return 1;
        case 1030: *x = 210; *y = 720; *w = 380; *h = 40;  return 1;
        default: return 0;
    }
}
static void FakeUiChildren(uintptr_t node, PsdkUiChildVisitorFn cb, void* ud) {
    if (!panelMode) {
        if (node <= 10000) { cb(node*2, 0, ud); cb(node*2+1, 1, ud); }
        return;
    }
    switch (node) {
        case 1001: cb(1002, 0, ud); break;
        case 1002: cb(1003, 0, ud); cb(1004, 1, ud); break;
        case 1004: cb(1005, 0, ud); break;
        case 1005: cb(1010, 0, ud); cb(1020, 1, ud); cb(1030, 2, ud); break;
        case 1010: cb(1011, 0, ud); cb(1012, 1, ud); break;
        case 1020: cb(1021, 0, ud); cb(1022, 1, ud); break;
        case 1030: cb(1031, 0, ud); cb(1032, 1, ud); break;
        default: break;
    }
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    {
        ExpRouter::PlanResult p;
        p.runeshapes.resize(4);
        p.runeshapes[0].inRoute = true;
        p.runeshapes[0].bestDiv = p.totalRouteDiv = 1.f;
        p.runeshapes[0].rewards.resize(3); // Alternatives are mutually exclusive.
        p.runeshapes[1].bestDiv = .07f;
        p.runeshapes[1].ignored = true;
        p.runeshapes[2].bestDiv = 4;
        p.runeshapes[2].completed = true;
        // Station 4 is unpriced. The estimated total must say so.
        const auto v = PlannerUi::Panel::Value(p);
        CHECK(v.count == 3 && v.priced == 2 && v.hits == 1 && v.routePriced == 1);
        CHECK(PlannerUi::Panel::Total(v.mapDiv, v.mapChaos, v.priced, v.count) == "1.07 div + ?");
        CHECK(PlannerUi::Panel::Total(p.totalRouteDiv, v.routeChaos, v.routePriced, v.hits) == "1.00 div");
        CHECK(PlannerUi::Panel::Total(0, 0, 0, 2) == "?");
        CHECK(PlannerUi::Panel::Price(.0001f, .001f) == "<0.1 c");
        std::vector<PlannerUi::PanelCombo> combos = {
            { "Unpriced",   0.f,   0.f,   false, false },
            { "ChaosOnly",  0.f,   12.f,  true,  false },
            { "LowDiv",     0.15f, 15.f,  true,  false },
            { "HighDiv",    2.50f, 250.f, true,  true  },
            { "MidChaos",   0.15f, 19.f,  true,  false },
        };
        PlannerUi::Panel::SortCombos(combos);
        CHECK(combos[0].label == "HighDiv");
        CHECK(combos[1].label == "MidChaos");
        CHECK(combos[2].label == "LowDiv");
        CHECK(combos[3].label == "ChaosOnly");
        CHECK(combos[4].label == "Unpriced");
    }
    HMODULE dll = LoadLibraryA(argv[1]);
    CHECK(dll);
    const auto getInfo = reinterpret_cast<PluginGetInfoFunc>(GetProcAddress(dll, "PluginSDK_GetInfo"));
    const auto create = reinterpret_cast<PluginSDK::Plugin*(*)()>(GetProcAddress(dll, "CreatePlugin"));
    const auto destroy = reinterpret_cast<void(*)(PluginSDK::Plugin*)>(GetProcAddress(dll, "DestroyPlugin"));
    const auto attach = reinterpret_cast<decltype(&PluginSDK_AttachHost)>(GetProcAddress(dll, "PluginSDK_AttachHost"));
    const auto bind = reinterpret_cast<decltype(&PluginSDK_BindImGui)>(GetProcAddress(dll, "PluginSDK_BindImGui"));
    CHECK(create && destroy && attach && bind && getInfo);
    CHECK(getInfo()->sdk_version == PLUGIN_SDK_VERSION && getInfo()->imgui_version_num == IMGUI_VERSION_NUM);
    std::printf("%s v%s (SDK %d)\n", getInfo()->id, getInfo()->version, getInfo()->sdk_version);

    HostAbi host{};
    host.size_bytes = sizeof(host);
    host.version = PLUGIN_SDK_VERSION;
    host.imgui_context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.DisplaySize = {1600, 900};
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    ImGui::GetStyle().WindowMenuButtonPosition = ImGuiDir_None;
    unsigned char* pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    host.game.is_in_game = [] { return loading ? 0 : 1; };
    host.terrain.get_walkable_grid = [](WalkableGridHandleAbi* grid) {
        ++pins;
        grid->data = walkable.data();
        grid->width = 2692;
        grid->height = 2277;
        grid->opaque = &walkable;
        grid->release = [](void*) {
            if (loading || releases >= pins) ++invalidPins;
            ++releases;
        };
    };
    host.game.get_screen_size = [](float* w, float* h) { *w = 1600; *h = 900; };
    host.game.get_snapshot = [](SnapshotAbi* snap) {
        // PluginAbi.h requires releasing the host grid before the next snapshot.
        if (pins != releases) ++invalidPins;
        snap->game_state = loading ? PSDK_GAME_STATE_AREA_LOADING : PSDK_GAME_STATE_IN_GAME;
        snap->area_change_counter = area;
        snap->player.is_valid = !noPlayer;
        snap->player.grid_x = snap->player.grid_y = 500;
    };
    host.memory.read_wstring = [](uintptr_t addr, wchar_t* out, size_t size) {
        const auto text = reinterpret_cast<const wchar_t*>(addr);
        if (text == lootPath) ++lootReads;
        if (out) wcscpy_s(out, size, text);
        return wcslen(text) + 1;
    };
    host.entities.enumerate = [](PsdkEntityVisitorFn cb, void* ud) {
        ++scans;
        if (slowScan) std::this_thread::sleep_for(milliseconds(90));
        if (changeDuringScan) ++area;
        ComponentAddressesAbi comps{};
        EntityInfoAbi e{};
        e.is_valid = 1;
        e.entity_type = PSDK_ENTITY_TYPE_RENDERABLE;
        e.grid_x = e.grid_y = 500;
        e.id = 2;
        e.path_addr = reinterpret_cast<uintptr_t>(L"Metadata/Expedition/ExpeditionDetonator");
        cb(&e, &comps, ud);
        e.id = 3;
        e.grid_x = 575;
        e.path_addr = reinterpret_cast<uintptr_t>(L"Metadata/Expedition2/Expedition2Encounter");
        cb(&e, &comps, ud);
        if (placing) {
            e.id = 4;
            e.path_addr = reinterpret_cast<uintptr_t>(L"Metadata/Expedition/ExpeditionPlacementIndicator");
            cb(&e, &comps, ud);
        }
        e.entity_type = PSDK_ENTITY_TYPE_ITEM;
        e.path_addr = reinterpret_cast<uintptr_t>(lootPath);
        for (int i = 0; i < 5000; ++i) {
            e.id = 100+i;
            cb(&e, &comps, ud);
        }
    };
    host.runeshape.enumerate_runeshapes = [](PsdkRuneshapeVisitorFn cb, void* ud) {
        if (noStations) return;
        RuneshapeAbi rs{};
        rs.entity_id = 3;
        rs.reward_count = 1;
        rs.completed = completed;
        cb(&rs, ud);
    };
    host.runeshape.enumerate_rewards = [](uint64_t, PsdkRuneshapeRewardVisitorFn cb, void* ud) {
        RuneshapeRewardAbi r{};
        strcpy_s(r.name, "Divine Orb");
        r.count = r.priced = 1;
        r.total_chaos = 100;
        cb(&r, ud);
    };
    host.prices.get_rates = [](float* d, float* e) { *d = 100; *e = 1; };
    host.prices.lookup_price = [](const char* name, PriceResultAbi* out) -> int32_t {
        if (!name || !out) return 0;
        *out = {};
        if (std::strcmp(name, "Cheap Orb") == 0) {
            out->found = 1; out->chaos = 5.f; out->divine = 0.05f; return 1;
        }
        if (std::strcmp(name, "Mid Orb") == 0) {
            out->found = 1; out->chaos = 10.f; out->divine = 0.10f; return 1;
        }
        // Only match ASCII apostrophe so we verify curly apostrophe normalization.
        if (std::strcmp(name, "Uhtred's Sidereus") == 0) {
            ++uhtredLookups;
            out->found = 1; out->chaos = 250.f; out->divine = 2.50f; return 1;
        }
        return 0;
    };
    host.terrain.get_world_to_grid_convertor = [] { return 1.f; };
    host.render.world_to_screen = [](float x, float y, float, float* sx, float* sy) {
        ++worldCalls;
        *sx = x; *sy = y;
        return 1;
    };
    host.ui.get_ui_root = []() -> uintptr_t { return 2; };
    host.ui.read = FakeUiRead;
    host.ui.is_visible = FakeUiIsVisible;
    host.ui.get_string_id = [](uintptr_t node, char* buf, size_t size) -> size_t {
        if (slowUi && !visited) std::this_thread::sleep_for(milliseconds(60));
        ++visited;
        if (!panelMode) return 0;
        const char* s = FakeUiString(node);
        const size_t len = std::strlen(s);
        if (len == 0) return 0;
        if (buf && size > 0) {
            const size_t n = (std::min)(len, size - 1);
            std::memcpy(buf, s, n);
            buf[n] = '\0';
        }
        return len + 1;
    };
    host.ui.compute_screen_rect = FakeUiRect;
    host.ui.enumerate_children = FakeUiChildren;

    auto* plugin = create();
    attach(plugin, &host, "");
    int maxVisited = 0, totalVisited = 0;
    double maxMs = 0;
    auto frame = [&] {
        worldCalls = visited = 0;
        ImGui::NewFrame();
        bind(plugin, host.imgui_context);
        const auto start = steady_clock::now();
        plugin->DrawUI();
        maxMs = (std::max)(maxMs, duration<double, std::milli>(steady_clock::now()-start).count());
        ImGui::Render();
        totalVisited += visited;
        maxVisited = (std::max)(maxVisited, visited);
    };
    for (int i = 0; i < 120; ++i) frame();
    CHECK(scans < 10 && totalVisited > 128 && maxVisited <= 128 && worldCalls == 0);
    std::printf("Ground item path reads: %d. Normal peak DrawUI %.3f ms.\n", lootReads, maxMs);
    CHECK(lootReads == 0);
    std::printf("Terrain handles before loading: %d acquired, %d released, %d lifetime violations.\n",
                pins, releases, invalidPins);
    CHECK(pins > 0 && pins == releases && invalidPins == 0);
    auto* window = ImGui::FindWindowByName("Expedition Planner###ExpPlannerCompact");
    CHECK(window && window->Active && window->Size.x < 320 && window->Size.y < 240);
    const auto normal = window->Pos;
    const auto normalSize = window->Size;
    CHECK(ImGui::GetStyle().WindowMenuButtonPosition == ImGuiDir_None);
    auto click = [&](float x, float y) {
        io.AddMousePosEvent(x, y); frame();
        io.AddMouseButtonEvent(0, true); frame();
        io.AddMouseButtonEvent(0, false); frame(); frame();
    };
    auto minimize = [&] { click(window->Pos.x + window->Size.x - 48, window->Pos.y + 15); };
    minimize();
    auto* mini = ImGui::FindWindowByName("##ExpPlannerMini");
    CHECK(!window->Active && mini && mini->Active && mini->Size.x < 130 && mini->Size.y <= 36);
    io.AddMousePosEvent(mini->Pos.x+12, mini->Pos.y+12); frame();
    io.AddMouseButtonEvent(0, true); frame();
    io.AddMousePosEvent(850, 430); frame(); frame();
    io.AddMouseButtonEvent(0, false); frame(); frame();
    CHECK(mini->Active && !window->Active && mini->Pos.x > 800 && mini->Pos.y > 400);
    const auto moved = mini->Pos;
    click(moved.x+12,moved.y+12);
    CHECK(window->Active && !mini->Active && window->Pos.x == normal.x && window->Pos.y == normal.y);
    // Folding a group reduces the body, minimizing hides it completely.
    click(normal.x+20, normal.y+90);
    CHECK(window->Size.y < normalSize.y && !mini->Active);
    click(normal.x+20, normal.y+90);
    CHECK(window->Size.y == normalSize.y);
    click(normal.x+60, normal.y+122);
    CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
    click(1350, 800);
    click(normal.x+normalSize.x-76,normal.y+15);
    CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
    click(1350, 800);
    click(normal.x+65,normal.y+window->Size.y-20);
    CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
    click(1350, 800);
    minimize();
    CHECK(!window->Active && mini->Active && mini->Pos.x == moved.x && mini->Pos.y == moved.y);
    placing = true;
    std::this_thread::sleep_for(milliseconds(100));
    frame();
    for (int n = 0; !worldCalls && n < 20; ++n) {
        std::this_thread::sleep_for(milliseconds(2));
        frame();
    }
    CHECK(worldCalls > 0 && mini->Active);
    click(mini->Pos.x+12,mini->Pos.y+12);
    CHECK(window->Active && !mini->Active && worldCalls > 0);
    completed = true;
    std::this_thread::sleep_for(milliseconds(100));
    frame();
    CHECK(!window->Active && worldCalls == 0);
    // Post-detonation Runeshape Combinations panel checks:
    // 1) All runeshapes completed, panel still discovered & drawn through is_visible=0 container.
    // 2) Scrolled-out BEST row (y=720 outside viewport [100,420]) is clipped and draws a pinned callout near viewport.
    {
        auto verifyPanelBg = []() -> bool {
            auto* bg = ImGui::GetBackgroundDrawList();
            if (!bg || bg->VtxBuffer.Size <= 0) {
                std::fprintf(stderr, "bg=%p vtx=%d\n", static_cast<void*>(bg), bg ? bg->VtxBuffer.Size : -1);
                return false;
            }
            int nearScrolled = 0, nearCallout = 0;
            for (const auto& v : bg->VtxBuffer) {
                if (v.pos.y >= 700.f && v.pos.y <= 780.f) ++nearScrolled;
                if (v.pos.y >= 420.f && v.pos.y <= 470.f && v.pos.x >= 200.f && v.pos.x <= 610.f) ++nearCallout;
            }
            if (nearScrolled != 0 || nearCallout == 0) {
                std::fprintf(stderr, "nearScrolled=%d nearCallout=%d vtx=%d\n",
                             nearScrolled, nearCallout, bg->VtxBuffer.Size);
                return false;
            }
            return true;
        };
        panelMode = true;
        uhtredLookups = 0;
        ++area;
        for (int i = 0; i < 6; ++i) frame();
        CHECK(uhtredLookups > 0 && verifyPanelBg() && window->Active);

        // 3) Zero stations returned by host (exact post-detonation screenshot 2 case).
        noStations = true;
        completed = false;
        uhtredLookups = 0;
        ++area;
        for (int i = 0; i < 6; ++i) frame();
        CHECK(uhtredLookups > 0 && verifyPanelBg() && window->Active);

        // 4) Closing the panel hides the window again when the expedition is finished.
        panelMode = false;
        noStations = false;
        completed = true;
        std::this_thread::sleep_for(milliseconds(120));
        for (int i = 0; i < 3; ++i) frame();
        CHECK(!window->Active);
        std::printf("Runeshape panel post-detonation, hidden-container BFS, viewport clip, sorted mini list & off-screen BEST checks passed.\n");
    }
    ++area;
    completed = placing = false;
    frame();
    CHECK(window->Active && worldCalls == 0);
    for (int i = 0; i < 12; ++i) {
        loading = true;
        frame();
        CHECK(!window->Active && worldCalls == 0);
        ++area;
        loading = false;
        frame();
        CHECK(window->Active);
        CHECK(pins == releases && invalidPins == 0);
    }
    ++area;
    const auto previousPins = pins;
    changeDuringScan = true;
    frame();
    CHECK(!window->Active && worldCalls == 0 && pins == previousPins);
    changeDuringScan = false;
    noPlayer = true;
    frame();
    CHECK(!window->Active && worldCalls == 0 && pins == previousPins);
    noPlayer = false;
    frame();
    CHECK(window->Active && pins == previousPins + 1);
    // Slow host calls should be isolated, even if a single call takes
    // longer than the old scan interval or the 50 ms watchdog threshold.
    const auto normalPeak = maxMs;
    ++area;
    slowScan = slowUi = true;
    const auto before = scans;
    frame();
    CHECK(scans == before+1 && visited == 0);
    frame();
    CHECK(scans == before+1 && visited > 0);
    for (int i=0; i<35; ++i) {
        frame();
        CHECK(scans == before+1 && visited == 0 && window->Active);
    }
    slowScan = slowUi = false;
    CHECK(lootReads == 0);
    std::printf("Injected 90 ms entity and 60 ms UI stalls, followed by 35 cached frames.\n");
    click(window->Pos.x + window->Size.x - 20,window->Pos.y + 15);
    CHECK(!window->Active && !mini->Active);
    plugin->OnDisable();
    CHECK(pins == releases && invalidPins == 0);
    std::printf("Overlay smoke passed after 12 transitions. Peak DrawUI %.3f ms, scan cap %d nodes, %d entity snapshots.\n",
                normalPeak, maxVisited, scans);
    destroy(plugin);
    ImGui::DestroyContext();
    FreeLibrary(dll);
}
