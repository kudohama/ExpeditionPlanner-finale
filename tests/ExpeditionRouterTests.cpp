// Build in an x64 MSVC developer shell from the solution folder:
// cl /std:c++20 /utf-8 /EHsc /O2 /MD tests\ExpeditionRouterTests.cpp /Fe:x64\RouterTests.exe /Fo:x64\RouterTests.obj
#define NOMINMAX
#include "../Plugins/ExpeditionPlanner/src/ExpeditionRouter.h"
#include <map>
#include <iostream>
#include <stdexcept>

using namespace ExpRouter;
using namespace std::chrono;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Failed at line " + std::to_string(__LINE__) + ": " #expr); } while (0)

static std::vector<RuneshapeAbi> stations;
static std::unordered_map<uint64_t, std::vector<RuneshapeRewardAbi>> recipes;
static PluginSDK::Entity Entity(uint32_t id, const wchar_t* path, float x, float y,
                                PluginSDK::EntityType type = PluginSDK::EntityType::Renderable) {
    PluginSDK::Entity e;
    e.IsValid = true;
    e.EntityType = type;
    e.Path = path;
    e.Id = id;
    e.GridPositionX = x;
    e.GridPositionY = y;
    return e;
}

struct Fixture {
    PluginSDK::Context ctx;
    RuneshapeServiceAbi runes{};
    PricesServiceAbi prices{};
    NinjaPricerClient ninja;
    ExpeditionAnalyzer analyzer;
    PlannerSettings settings;
    PluginSDK::Snapshot snap;

    Fixture() {
        stations.clear();
        recipes.clear();
        runes.enumerate_runeshapes = [](PsdkRuneshapeVisitorFn cb, void* data) {
            for (const auto& rs : stations) cb(&rs, data);
        };
        runes.enumerate_rewards = [](uint64_t id, PsdkRuneshapeRewardVisitorFn cb, void* data) {
            for (const auto& rw : recipes[id]) cb(&rw, data);
        };
        prices.get_rates = [](float* divine, float* exalt) { *divine = 100; *exalt = 1; };
        ctx.Prices.Init(&prices, nullptr);
        ctx.Runeshape.Init(&runes, nullptr);
        snap.AreaChangeCounter = 1;
        snap.CurrentAreaName = "Map";
        snap.Player = Entity(1, L"Player", 500, 500);
        snap.Entities.push_back(Entity(2, L"Metadata/MiscellaneousObjects/Expedition/ExpeditionDetonator", 500, 500));
    }

    void Station(uint32_t id, float x, float y, int holes, int slot = -1) {
        RuneshapeAbi rs{};
        rs.entity_id = id;
        rs.hole_count = holes;
        if (slot != -1) {
            rs.propagating_slot_count = 1;
            rs.propagating_slots[0] = slot;
        }
        stations.push_back(rs);
        snap.Entities.push_back(Entity(id, L"Metadata/Expedition2/Expedition2Encounter", x, y,
                                       PluginSDK::EntityType::ExpeditionMarker));
    }
    void Reward(uint32_t id, const char* name, float chaos, const char* propagation = "", int weight = 0) {
        RuneshapeRewardAbi rw{};
        strcpy_s(rw.name, name);
        strcpy_s(rw.propagating_runes, propagation);
        rw.propagating_count = *propagation ? 1 : 0;
        rw.combo_weight = weight;
        rw.count = 1;
        rw.priced = chaos > 0;
        rw.total_chaos = chaos;
        recipes[id].push_back(rw);
        for (auto& rs : stations) if (rs.entity_id == id) ++rs.reward_count;
    }
    void Update(WalkGridView grid = {}) {
        analyzer.Update(snap, &ctx, ninja, settings, grid, false);
        analyzer.PollRoute();
    }
    const PlanResult& Wait() {
        const auto limit = steady_clock::now() + seconds(5);
        while (analyzer.Searching()) {
            CHECK(steady_clock::now() < limit);
            std::this_thread::yield();
            analyzer.PollRoute();
        }
        const auto& p = analyzer.LastPlan();
        CHECK(p.route.size() + p.placedBombs.size() <= static_cast<size_t>(p.effective.maxCharges));
        for (const auto& node : p.route) CHECK(node.stepDist <= p.effective.maxStep + 0.001f);
        return p;
    }
    const PlanResult& Run() { Update(); return Wait(); }
};

static void RewardsAndOverrides() {
    Fixture f;
    f.Station(10, 590, 500, 2);
    stations.back().best_rune_count = 2;
    stations.back().best_runes[0] = 4;
    stations.back().best_runes[1] = 7;
    f.Reward(10, "Top reward", 25);
    f.Reward(10, "Low price", 2, "Opulence", 99);
    f.Station(11, 410, 500, 8, 0);
    f.Reward(11, "Many slots", 1, "Cold", 250);
    const auto& p = f.Run();
    CHECK(p.route.size() == 1 && p.route[0].hitsValuableRuneshape);
    CHECK(p.runeshapes[0].bestName == "Top reward" && p.runeshapes[0].inRoute);
    CHECK((p.runeshapes[0].runeIds == std::vector<int>{4,7}));
    CHECK(p.totalRouteDiv == 0.25f && p.totalRouteScore > 0 && p.route[0].coveredCount == 1);
    f.analyzer.ManualOverrides[10] = -1;
    f.analyzer.InvalidateRoute();
    CHECK(f.Run().route.empty());
    f.analyzer.ManualOverrides[11] = 1;
    f.analyzer.InvalidateRoute();
    CHECK(f.Run().route.front().gridX < 500);
    f.settings.ActivePreset = RoutePreset::RuneshapeOnly;
    f.analyzer.ManualOverrides[11] = -1;
    f.analyzer.InvalidateRoute();
    CHECK(f.Run().route.empty());
}

static void Stacking() {
    Fixture f;
    f.settings.ActivePreset = RoutePreset::RuneStacking;
    f.snap.CurrentAreaName = "ExpeditionLogBook_Atoll";
    f.Station(10, 580, 500, 3, 0);
    stations.back().best_rune_count = 2;
    stations.back().best_runes[0] = 9;
    stations.back().best_runes[1] = 1;
    stations.back().anchor_rune_idx = 1;
    strcpy_s(stations.back().anchor_name, "Cold");
    f.Reward(10, "Expensive", 500, "Power", 90);
    f.Reward(10, "Propagation", 0, "Cold, Opulence");
    f.Station(11, 500, 580, 9, 0);
    f.Reward(11, "Duplicate slot", 900, "Time", 200);
    f.Station(12, 585, 595, 4, 1);
    f.Reward(12, "New slot", 1, "Power", 1);
    f.snap.Entities.push_back(Entity(13, L"Metadata/Chests/Expedition/Karui", 450, 500, PluginSDK::EntityType::Chest));
    const auto& p = f.Run();
    CHECK(p.stacking && p.targets.empty() && p.runeshapes[0].bestName == "Propagation");
    CHECK(p.route.size() == 3 && p.runeshapes[0].opulence);
    CHECK(p.totalKarui == 1 && p.coveredKarui == 0);
    CHECK(p.runeshapes[0].runeIds == std::vector<int>{1}); // Different recipe from the host.
    CHECK(Dist2D(p.route[0].gridX, p.route[0].gridY, 580, 500) <= p.effective.blastR);
    CHECK(Dist2D(p.route[1].gridX, p.route[1].gridY, 585, 595) <= p.effective.blastR);
    f.analyzer.ManualOverrides[10] = -1;
    f.analyzer.InvalidateRoute();
    CHECK(f.Run().route.size() == 2 && !f.analyzer.LastPlan().runeshapes.back().inRoute);
}

static void SameCountAndPlacementBudget() {
    Fixture f;
    f.settings.AutoCalcParams = false;
    f.settings.NormalProfile.MaxCharges = 1;
    f.settings.ActivePreset = RoutePreset::RuneStacking;
    f.Station(10, 585, 500, 7, 2);
    f.Station(11, 415, 500, 3, 0);
    f.Reward(10, "Big reward", 100, "Cold", 5);
    f.Reward(11, "Small reward", 2, "Time", 40);
    CHECK(f.Run().route.front().gridX < 500);
    stations[0].combo_weight = 90;
    recipes[10][0].combo_weight = 90;
    CHECK(f.Run().route.front().gridX > 500);
    f.snap.Entities.push_back(Entity(17, L"ExpeditionExplosive", 580, 500));
    CHECK(f.Run().route.empty() && f.analyzer.LastPlan().runeshapes.front().inRoute);
    f.snap.Entities.pop_back();
    f.settings.ActivePreset = RoutePreset::Auto;
    f.analyzer.InvalidateRoute();
    f.Update();
    f.settings.ActivePreset = RoutePreset::RuneStacking;
    f.analyzer.ManualOverrides[11] = 1;
    f.analyzer.InvalidateRoute();
    f.Update();
    CHECK(f.Wait().route.front().gridX < 500 && f.analyzer.LastPlan().stacking);
}

static void Lifecycle() {
    Fixture f;
    f.snap.Entities.erase(f.snap.Entities.begin()); // No detonator seen yet.
    f.Station(5, 565, 500, 3);
    f.Reward(5, "Reward", 100);
    {
        const auto& p = f.Run();
        CHECK(p.hasExpedition && !p.hasDetonator && !p.canPlan && p.route.empty());
    }
    auto det = Entity(2, L"Metadata/MiscellaneousObjects/Expedition/ExpeditionDetonator", 500, 500);
    det.IsSleeping = true;
    f.snap.Entities.insert(f.snap.Entities.begin(), det);
    auto sleepingInd = Entity(55, L"ExpeditionPlacementIndicator", 565, 500);
    sleepingInd.IsSleeping = true;
    f.snap.Entities.push_back(sleepingInd);
    {
        const auto& p = f.Run();
        CHECK(p.canPlan && !p.route.empty() && !p.hasIndicator);
    }
    f.snap.Entities.pop_back(); // Remove sleeping indicator.
    f.snap.Player.GridPositionX = 1; // Far from detonator (~499 units away).
    f.snap.Entities.push_back(Entity(50, L"ExpeditionPlacementIndicator", 565, 500));
    {
        const auto& p = f.Run();
        CHECK(p.canPlan && !p.route.empty() && p.hasIndicator);
    }
    // Detonator leaves snapshot while player is far away: cache preserves route.
    f.snap.Entities.erase(f.snap.Entities.begin());
    {
        const auto& p = f.Run();
        CHECK(p.hasDetonator && p.canPlan && !p.route.empty());
    }
    // Restore detonator near player and verify bomb placement, far persistence, and undo.
    f.snap.Player.GridPositionX = 500;
    det.IsSleeping = false;
    f.snap.Entities.insert(f.snap.Entities.begin(), det);
    f.snap.Entities.push_back(Entity(51, L"ExpeditionExplosive", 565, 500));
    CHECK(f.Run().route.empty() && f.analyzer.LastPlan().placedBombs.size() == 1);
    CHECK(f.analyzer.LastPlan().totalRouteDiv == 1 && f.analyzer.LastPlan().runeshapes[0].inRoute);
    f.snap.Entities.back() = Entity(52, L"ExpeditionExplosive", 440, 500);
    CHECK(!f.Run().route.empty() && f.analyzer.LastPlan().route.front().index == 2);
    // Detonator leaves snapshot while player is far away with an active bomb.
    f.snap.Player.GridPositionX = 1;
    f.snap.Entities.erase(f.snap.Entities.begin());
    {
        const auto& p = f.Run();
        CHECK(p.hasDetonator && p.canPlan && p.placedBombs.size() == 1 && !p.route.empty());
    }
    // Back next to where the missing detonator was: prune it.
    f.snap.Player.GridPositionX = 500;
    f.snap.Entities.pop_back(); // Undo bomb 52.
    f.snap.Entities.pop_back(); // Remove indicator 50.
    CHECK(f.Run().route.empty() && !f.analyzer.LastPlan().hasDetonator && !f.analyzer.LastPlan().canPlan);
    f.snap.Entities.insert(f.snap.Entities.begin(), det);
    CHECK(!f.Run().route.empty());
    f.snap.Entities.push_back(Entity(52, L"ExpeditionExplosive", 440, 500));
    CHECK(!f.Run().route.empty() && f.analyzer.LastPlan().route.front().index == 2);
    f.snap.Entities.pop_back();
    CHECK(f.Run().route.front().index == 1);
    stations[0].completed = 1; // count did not change
    CHECK(!f.Run().hasExpedition && f.analyzer.LastPlan().route.empty());
    stations.clear();
    CHECK(!f.Run().hasExpedition);
    ++f.snap.AreaChangeCounter;
    CHECK(f.Run().hasExpedition);
}

static void FinishedLogbookAndSecondEncounter() {
    Fixture f;
    f.snap.CurrentAreaName = "ExpeditionLogBook_Atoll";
    for (int i = 0; i < 7; ++i) {
        f.Station(10+i, 560.f + i*30, 500, 5);
        stations.back().completed = 1;
    }
    for (int i = 0; i < 3; ++i) f.snap.Entities.push_back(Entity(100+i, L"ExpeditionExplosive", 500, 550.f + i*75));
    f.snap.Entities.push_back(Entity(20, L"Metadata/Chests/Expedition/Currency", 470, 450, PluginSDK::EntityType::Chest));
    CHECK(!f.Run().hasExpedition && f.analyzer.LastPlan().route.empty() && f.analyzer.LastPlan().placedBombs.empty());
    f.snap.Entities.push_back(Entity(3, L"ExpeditionDetonator", 1600, 500));
    f.Station(50, 1650, 500, 3);
    f.Reward(50, "Second", 50);
    f.snap.Player.GridPositionX = 1600;
    CHECK(f.Run().route.size() == 1 && f.analyzer.LastPlan().placedBombs.empty());
    f.snap.Player.GridPositionX = 500;
    CHECK(!f.Run().hasExpedition);
}

static void DetonationKeepsUnclaimedRecipes() {
    Fixture f;
    f.Station(5, 565, 500, 3);
    f.Reward(5, "Claim later", 100);
    f.snap.Entities.push_back(Entity(6, L"ExpeditionExplosive", 565, 500));
    f.snap.Entities.push_back(Entity(7, L"Metadata/Monsters/LeagueExpeditionNew/Monster", 565, 500, PluginSDK::EntityType::Monster));
    CHECK(f.Run().canPlan);
    CHECK(f.Run().canPlan); // A stationary live charge has not been consumed.
    f.snap.Entities.erase(f.snap.Entities.begin() + 2);
    const auto& p = f.Run();
    CHECK(!p.hasExpedition && !p.canPlan && p.route.empty());
    CHECK(p.runeshapes.size() == 1 && p.runeshapes[0].bestName == "Claim later");
}

static void NoStationsAndCancellation() {
    Fixture f;
    f.snap.Entities.push_back(Entity(3, L"Metadata/Chests/Expedition/Currency", 550, 500, PluginSDK::EntityType::Chest));
    f.snap.Entities.push_back(Entity(315, L"Metadata/Chests/Expedition/Chest", 551, 500, PluginSDK::EntityType::Chest));
    CHECK(!f.Run().route.empty());
    CHECK(f.analyzer.LastPlan().totalOtherChests == 1 && f.analyzer.LastPlan().totalCurrChests == 1);
    f.snap.Entities.push_back(Entity(4, L"ExpeditionExplosive", 550, 500));
    f.Run();
    f.snap.Entities.back() = Entity(5, L"Metadata/Monsters/LeagueExpeditionNew/Monster", 550, 500, PluginSDK::EntityType::Monster);
    CHECK(!f.Run().hasExpedition);
    ++f.snap.AreaChangeCounter;
    for (int i = 0; i < 65; ++i)
        f.snap.Entities.push_back(Entity(10+i, L"Metadata/Chests/Expedition/Currency", 350.f + i%8*40, 350.f+i/8*40, PluginSDK::EntityType::Chest));
    std::vector<uint8_t> grid(1024*1024/2, 0xff);
    f.Update({grid.data(), 1024, 1024, grid.size()});
    grid.clear();
    grid.shrink_to_fit();
    ++f.snap.AreaChangeCounter;
    f.snap.Entities.clear();
    CHECK(!f.Run().hasExpedition && f.analyzer.LastPlan().route.empty());
}

static const RuneshapeInfo& Info(const PlanResult& p, uint64_t id) {
    for (const auto& rs : p.runeshapes) if (rs.entityId == id) return rs;
    throw std::runtime_error("Station not found");
}

// The finale must be under the last charge and under no earlier one.
static void CheckFinaleLast(const PlanResult& p, uint64_t id) {
    const auto& rs = Info(p, id);
    CHECK(rs.finale && rs.inRoute && !p.route.empty());
    for (size_t i = 0; i < p.route.size(); ++i) {
        const bool hit = Dist2D(p.route[i].gridX, p.route[i].gridY, rs.gridX, rs.gridY) <= p.effective.blastR;
        CHECK(hit == (i + 1 == p.route.size()));
    }
}

static void RuneFinaleOrder() {
    Fixture f;
    f.settings.ActivePreset = RoutePreset::RuneFinale;
    f.snap.CurrentAreaName = "ExpeditionLogBook_Atoll";
    // The largest remnant sits right next to the detonator, yet goes last.
    f.Station(10, 560, 500, 10, 0);
    f.Reward(10, "Short", 900, "Time", 90);
    recipes[10].back().recipe_size = 4;
    f.Reward(10, "Long", 1, "Soul");
    recipes[10].back().recipe_size = 10;
    f.Station(11, 500, 620, 4, 1);
    f.Reward(11, "Power A", 500, "Power", 200);
    f.Reward(11, "Cold A", 1, "Cold");
    // Same slot index, different rune: still a new modifier.
    f.Station(12, 620, 640, 5, 1);
    f.Reward(12, "Power B", 1, "Power", 200);
    f.snap.Entities.push_back(Entity(13, L"Metadata/Chests/Expedition/Karui", 450, 500, PluginSDK::EntityType::Chest));
    const auto& p = f.Run();
    CHECK(p.finaleMode && p.stacking && p.targets.empty());
    CheckFinaleLast(p, 10);
    CHECK(p.finaleHoles == 10 && p.inheritedRunes == 2);
    CHECK(Info(p, 11).inRoute && Info(p, 11).bestName == "Cold A"); // Power would repeat.
    CHECK(Info(p, 12).inRoute && Info(p, 12).bestName == "Power B");
    CHECK(Info(p, 10).bestName == "Long");

    // Skip removes a carrier; skipping the largest remnant promotes the next one.
    f.analyzer.ManualOverrides[12] = -1;
    f.analyzer.InvalidateRoute();
    CHECK(!Info(f.Run(), 12).inRoute && f.analyzer.LastPlan().inheritedRunes == 1);
    f.analyzer.ManualOverrides[12] = 0;
    f.analyzer.ManualOverrides[10] = -1;
    f.analyzer.InvalidateRoute();
    CheckFinaleLast(f.Run(), 12);
}

static void RuneFinaleBudgetAndReplan() {
    Fixture f;
    f.settings.ActivePreset = RoutePreset::RuneFinale;
    f.settings.AutoCalcParams = false;
    f.settings.NormalProfile.MaxCharges = 3;
    f.Station(10, 500, 1400, 10, 0); // Out of reach.
    f.Reward(10, "Far", 1, "Time");
    f.Station(11, 600, 500, 3, 0);
    f.Reward(11, "One", 1, "Power");
    f.Station(12, 700, 500, 8, 1);
    f.Reward(12, "End", 1, "Cold");
    f.Station(13, 400, 500, 2, 1); // Going back costs too many charges.
    f.Reward(13, "Behind", 1, "Soul");
    CheckFinaleLast(f.Run(), 12);
    CHECK(f.analyzer.LastPlan().inheritedRunes == 1 && !Info(f.analyzer.LastPlan(), 10).finale);

    // Follow the plan charge by charge; it must stay on the same finale.
    uint32_t id = 50;
    while (!f.analyzer.LastPlan().route.empty()) {
        CHECK(id < 53);
        const auto node = f.analyzer.LastPlan().route.front();
        f.snap.Entities.push_back(Entity(id++, L"ExpeditionExplosive", node.gridX, node.gridY));
        const auto& p = f.Run();
        CHECK(Info(p, 12).finale && p.inheritedRunes == 1);
    }
    // Finished: smaller remnants never follow, and the advice stays on screen.
    const auto& p = f.analyzer.LastPlan();
    CHECK(Info(p, 12).inRoute && Info(p, 11).inRoute && !Info(p, 13).inRoute && p.finaleHoles == 8);
}

static void ExpeditionMods() {
    const auto apply = [](int charges, std::vector<std::pair<const char*, int>> stats) {
        EffectiveParams ep;
        ep.maxCharges = charges;
        ep.maxStep = 100.0f;
        ep.blastR = 40.0f;
        std::vector<AreaModInfo> mods;
        for (const auto& [id, value] : stats) {
            AreaModInfo m;
            m.statId = id;
            m.value = value;
            mods.push_back(m);
        }
        ApplyExpeditionMods(ep, mods);
        return ep;
    };
    const auto is = [](const EffectiveParams& ep, int charges, float step, float radius) {
        return ep.maxCharges == charges && std::abs(ep.maxStep - step) < 0.01f && std::abs(ep.blastR - radius) < 0.01f;
    };
    CHECK(is(apply(5, {}), 5, 100, 40));
    CHECK(is(apply(5, {{"map_expedition_explosion_radius_+%", 25}}), 5, 100, 50));
    CHECK(is(apply(5, {{"map_expedition_explosion_area_of_effect_+%", 44}}), 5, 100, 48));
    CHECK(is(apply(5, {{"map_expedition_maximum_placement_distance_+%", 30}}), 5, 130, 40));
    CHECK(is(apply(5, {{"map_expedition_maximum_placement_distance_+%", -20}}), 5, 80, 40));
    CHECK(is(apply(10, {{"map_expedition_explosives_+%", 20}, {"map_expedition_explosives_+", 2}}), 14, 100, 40));
    CHECK(is(apply(5, {{"atlas_keystone_extreme_archaeology", 1}}), 1, 200, 100));
    CHECK(is(apply(5, {{"map_expedition_explosives_+", 3}, {"map_expedition_only_one_explosive", 1}}), 1, 100, 40));
    CHECK(is(apply(15, {{"map_expedition_logbook_only_X_explosives", 4}}), 4, 100, 40));
    CHECK(is(apply(5, {{"map_expedition_fuse_burn_time_+%", 50}, {"map_monster_damage_+%", 50}}), 5, 100, 40));
}

static std::vector<std::pair<const char*, int>> hostMods;

// The host may resolve modifiers after the first plan; the route must follow.
static void LateExpeditionMods() {
    Fixture f;
    HostAbi host{};
    host.size_bytes = sizeof(host);
    host.enumerate_area_mods_ex = [](PsdkAreaModExVisitorFn cb, void* data) {
        for (const auto& [id, value] : hostMods) {
            AreaModAbi m{};
            m.value = value;
            m.stat_id = id;
            cb(&m, data);
        }
    };
    hostMods.clear();
    f.ctx.Game.Init(nullptr, &host);
    f.Station(10, 640, 500, 9, 0);
    f.Reward(10, "End", 500, "Soul");
    CHECK(f.Run().effective.maxCharges == 5);
    hostMods = {{"atlas_keystone_extreme_archaeology", 1}};
    std::this_thread::sleep_for(milliseconds(1100));
    const auto& p = f.Run();
    CHECK(p.effective.maxCharges == 1 && p.effective.maxStep == 215.0f && p.effective.blastR == 87.5f);
    const auto version = f.analyzer.PlanVersion();
    std::this_thread::sleep_for(milliseconds(1100));
    f.Run();
    CHECK(f.analyzer.PlanVersion() == version); // Unchanged modifiers do not re-plan.
    hostMods.clear();
}

static void RuneFinaleRarityOrder() {
    const char* names[] = {"Power", "Cold", "Soul", "Time"};
    Fixture f;
    HostAbi host{};
    host.size_bytes = sizeof(host);
    host.enumerate_area_mods_ex = [](PsdkAreaModExVisitorFn cb, void* data) {
        for (const auto& [id, value] : hostMods) {
            AreaModAbi m{};
            m.value = value;
            m.stat_id = id;
            cb(&m, data);
        }
    };
    hostMods = {{"map_expedition2_remnant_number_of_magic_and_rare_packs_+%_and_rare_monster_modifiers_chance_%_per_remnant_completed", 50}};
    f.ctx.Game.Init(nullptr, &host);
    f.settings.ActivePreset = RoutePreset::RuneFinale;
    // Either order is reachable; the 8-slot remnant is nearer but belongs late.
    f.Station(10, 590, 500, 8, 0);
    f.Station(11, 560, 580, 2, 0);
    f.Station(12, 660, 560, 9, 0);
    for (int i = 0; i < 3; ++i) f.Reward(10 + i, "R", 1, names[i]);
    CheckFinaleLast(f.Run(), 12);
    const auto& p = f.analyzer.LastPlan();
    CHECK(p.effective.maxCharges == 5 && p.effective.rarityPerRemnant == 50.0f);
    CHECK(Info(p, 11).order == 1 && Info(p, 11).rarityBonus == 0.0f);
    CHECK(Info(p, 10).order == 2 && Info(p, 10).rarityBonus == 50.0f);
    CHECK(Info(p, 12).order == 3 && Info(p, 12).rarityBonus == 100.0f);

    // Equal runes: the longer recipe wins. Runes that do not pass are not chased.
    recipes[11].clear();
    f.Reward(11, "Short", 90, "Cold");
    recipes[11].back().recipe_size = 1;
    f.Reward(11, "Full", 1, "Cold");
    recipes[11].back().recipe_size = 2;
    f.analyzer.InvalidateRoute();
    CHECK(Info(f.Run(), 11).bestName == "Full");
    hostMods.push_back({"map_expedition_remnants_do_not_pass_runic_modifiers", 1});
    std::this_thread::sleep_for(milliseconds(1100));
    CHECK(f.Run().inheritedRunes == 0 && Info(f.analyzer.LastPlan(), 12).order == 3);
    hostMods.clear();
}

static void PanelRecipe() {
    const auto station = [](int order, std::vector<std::pair<const char*, int>> rewards) {
        RuneshapeInfo rs;
        rs.order = order;
        for (const auto& [name, count] : rewards) {
            PricedReward rw;
            rw.name = name;
            rw.count = count;
            rs.rewards.push_back(rw);
        }
        return rs;
    };
    const auto rowsOf = [](const PlanResult& p, const std::vector<std::pair<std::string, int>>& rows) {
        std::vector<int> out;
        for (const auto& pick : MatchPanelRecipes(p, rows)) out.push_back(pick.row);
        return out;
    };
    using Rows = std::vector<std::pair<std::string, int>>;
    using Ints = std::vector<int>;
    PlanResult p; // rewards.front() is each station's recommendation
    p.runeshapes = {station(2, {{"Masterwork Rune", 1}, {"Perfect Orb of Transmutation", 1}, {"Perfect Orb of Augmentation", 1}}),
                    station(1, {{"Regal Orb", 3}, {"Perfect Orb of Transmutation", 1}}),
                    station(0, {{"Chaos Orb", 1}, {"Regal Orb", 1}})};
    const Rows screenshot = {{"Perfect Orb of Transmutation", 1}, {"Perfect Orb of Augmentation", 1}, {"Masterwork Rune", 1}};
    CHECK(rowsOf(p, screenshot) == Ints{2});
    CHECK((rowsOf(p, {{"Perfect Orb of Transmutation", 1}, {"Regal Orb", 3}}) == Ints{1}));
    CHECK(rowsOf(p, {{"Mirror of Kalandra", 1}}).empty() && rowsOf(p, {}).empty());
    CHECK((rowsOf(p, {{"Chaos Orb", 1}, {"Regal Orb", 1}}).empty())); // not on the route
    CHECK((rowsOf(p, {{"Regal Orb", 3}, {"Regal Orb", 3}}).empty()));

    // Four Rebirth remnants from a real map: three-slot ones share one list, the
    // four-slot one adds two rows. Each gets a different recipe.
    const Rows three = {{"Orb of Alchemy", 1}, {"Expansive Alloy", 1}, {"Protective Alloy", 1}, {"Adaptive Alloy", 1}, {"Runic Alloy", 2}};
    Rows four = {{"Swift Alloy", 1}, {"Cyclonic Alloy", 1}};
    four.insert(four.end(), three.begin(), three.end());
    p.runeshapes = {station(3, {{"Protective Alloy", 1}, {"Orb of Alchemy", 1}, {"Expansive Alloy", 1}, {"Adaptive Alloy", 1}, {"Runic Alloy", 2}}),
                    station(1, {{"Runic Alloy", 2}, {"Orb of Alchemy", 1}, {"Expansive Alloy", 1}, {"Protective Alloy", 1}, {"Adaptive Alloy", 1}}),
                    station(4, {{"Cyclonic Alloy", 1}, {"Swift Alloy", 1}, {"Orb of Alchemy", 1}, {"Expansive Alloy", 1}, {"Protective Alloy", 1}, {"Adaptive Alloy", 1}, {"Runic Alloy", 2}})};
    CHECK(rowsOf(p, four) == Ints{1});
    CHECK((rowsOf(p, three) == Ints{4, 2})); // #1 then #3
    // Completed remnants count only when no other fits.
    p.runeshapes[1].completed = true;
    CHECK(rowsOf(p, three) == Ints{2});
    p.runeshapes[0].completed = p.runeshapes[2].completed = true;
    CHECK(rowsOf(p, four) == Ints{1});
}

static void PanelNames() {
    using Key = std::pair<std::string, int>;
    CHECK((RewardKey("Skill: Detonate Living", 1) == RewardKey("Detonate Living", 1)));
    CHECK((RewardKey("[Rarity|Unique] Belt", 1) == RewardKey("Unique Belt", 1)));
    CHECK((RewardKey("5x Random Currency", 1) == RewardKey("Random Currency", 5)));
    CHECK((RewardKey(" Orb of Alchemy ", 3) == Key{"orb of alchemy", 3}));
    CHECK((RewardKey("Orb of Alchemy", 1) != RewardKey("Orb of Alchemy", 3)));
    CHECK((RewardKey("[broken", 1) == Key{"[broken", 1}) && (RewardKey("", 1) == Key{"", 1}));

    PlanResult p;
    p.runeshapes.resize(1);
    p.runeshapes[0].order = 3;
    for (const auto name : {"Detonate Living", "Unique Belt", "5x Random Currency"}) {
        PricedReward rw;
        rw.name = name;
        rw.count = 1;
        p.runeshapes[0].rewards.push_back(rw);
    }
    const std::vector<Key> rows = {{"Random Currency", 5}, {"[Rarity|Unique] Belt", 1}, {"Skill: Detonate Living", 1}};
    for (int want : {2, 1, 0}) {
        const auto picks = MatchPanelRecipes(p, rows);
        CHECK(picks.size() == 1 && picks[0].row == want);
        std::rotate(p.runeshapes[0].rewards.begin(), p.runeshapes[0].rewards.begin() + 1, p.runeshapes[0].rewards.end());
    }
    CHECK(FormatPanelLog(p, rows).find("PICK row 3 for #3") != std::string::npos);
}

static void AdviceSurvivesDetonation() {
    Fixture f;
    f.settings.ActivePreset = RoutePreset::RuneFinale;
    // Same list twice. "Power" is everyone's best alone, so one must take Cold.
    for (const uint32_t id : {10u, 11u}) {
        f.Station(id, id == 10 ? 590.f : 660.f, 500, 3, 1);
        f.Reward(id, "A", 1, "Power", 200);
        f.Reward(id, "B", 1, "Cold");
    }
    f.Station(12, 740, 500, 9, 0);
    f.Reward(12, "End", 1, "Soul");
    CheckFinaleLast(f.Run(), 12);
    std::map<uint64_t, std::pair<int, std::string>> before;
    const auto advice = [&] {
        std::map<uint64_t, std::pair<int, std::string>> out;
        for (const auto& rs : f.analyzer.LastPlan().runeshapes) out[rs.entityId] = {rs.order, rs.bestName};
        return out;
    };
    before = advice();
    CHECK(before[10].second != before[11].second && before[12].first == 3);
    const std::vector<std::pair<std::string, int>> rows = {{"A", 1}, {"B", 1}};
    CHECK(MatchPanelRecipes(f.analyzer.LastPlan(), rows).size() == 2);

    // Detonated: the detonator is gone, then remnants complete one by one.
    f.snap.Entities.erase(f.snap.Entities.begin() + 0);
    f.Run();
    CHECK(!f.analyzer.LastPlan().canPlan && advice() == before);
    CHECK(Info(f.analyzer.LastPlan(), 12).finale && f.analyzer.LastPlan().inheritedRunes == 2);
    stations[0].completed = 1;
    f.Run();
    CHECK(advice() == before && MatchPanelRecipes(f.analyzer.LastPlan(), rows).size() == 1);

    // If planning goes on after a remnant completes, numbers never repeat.
    f.snap.Entities.insert(f.snap.Entities.begin(), Entity(2, L"Metadata/MiscellaneousObjects/Expedition/ExpeditionDetonator", 500, 500));
    f.Run();
    std::unordered_set<int> orders;
    for (const auto& rs : f.analyzer.LastPlan().runeshapes) CHECK(rs.order > 0 && orders.insert(rs.order).second);

    // Another preset or another area starts clean.
    f.settings.ActivePreset = RoutePreset::RuneStacking;
    f.analyzer.InvalidateRoute();
    CHECK(Info(f.Run(), 11).order == 0);
}

static void RuneFinaleSingleCharge() {
    Fixture f;
    f.settings.ActivePreset = RoutePreset::RuneFinale;
    f.settings.AutoCalcParams = false;
    f.settings.NormalProfile = {1, 215.0f, 87.5f};
    f.Station(10, 640, 500, 9, 0);
    f.Reward(10, "End", 1, "Soul");
    f.Station(11, 700, 600, 3, 0);
    f.Reward(11, "Side A", 1, "Power");
    f.Station(12, 580, 590, 3, 0);
    f.Reward(12, "Side B", 1, "Cold");
    const auto& p = f.Run();
    CHECK(p.route.size() == 1 && Info(p, 10).finale);
    CHECK(Info(p, 10).inRoute && Info(p, 11).inRoute && Info(p, 12).inRoute);
}

static void RuneFinaleRecipeValue() {
    Fixture f;
    f.settings.ActivePreset = RoutePreset::RuneFinale;
    f.Station(10, 600, 500, 9, 0);
    const auto add = [&](const char* name, float chaos, int weight, int size) {
        f.Reward(10, name, chaos, "Power", weight);
        recipes[10].back().recipe_size = size;
    };
    add("Shorter", 9000, 200, 8);
    add("Orb of Chance", 5, 200, 9);
    add("Mirror of Kalandra", 5000, 0, 9);
    // Same length: value beats the rune weight. A longer recipe still beats value.
    CHECK(Info(f.Run(), 10).bestName == "Mirror of Kalandra");
}

static void RuneFinalePriority() {
    CHECK(ClassifyRune("Opulent") == RuneTier::SPlus && ClassifyRune("Opulence") == RuneTier::SPlus);
    for (const auto r : {"Power", "death", "Rune of Bond"}) CHECK(ClassifyRune(r) == RuneTier::S);
    for (const auto r : {"Time", "Oath", "Rebirth"}) CHECK(ClassifyRune(r) == RuneTier::A);
    for (const auto r : {"Soul", "Cold", "Sometimes", ""}) CHECK(ClassifyRune(r) == RuneTier::B);

    // One carrier: the recipe follows the tier, not price or the host's weight.
    const char* order[] = {"Opulent", "Bond", "Rebirth", "Cold"};
    for (int first = 0; first < 4; ++first) {
        Fixture f;
        f.settings.ActivePreset = RoutePreset::RuneFinale;
        f.Station(10, 600, 500, 4, 0);
        for (int r = 3; r >= first; --r) f.Reward(10, order[r], 100.f * r, order[r], r == 3 ? 200 : 0);
        f.Station(11, 700, 500, 9, 0);
        f.Reward(11, "End", 1, "Soul");
        CHECK(Info(f.Run(), 10).bestName == order[first]);
        CheckFinaleLast(f.analyzer.LastPlan(), 11);
    }
    // Two B runes still beat one S+ when only one of the two routes fits.
    Fixture f;
    f.settings.ActivePreset = RoutePreset::RuneFinale;
    f.settings.AutoCalcParams = false;
    f.settings.NormalProfile.MaxCharges = 3;
    f.Station(10, 600, 500, 3, 0);
    f.Reward(10, "B1", 1, "Cold");
    f.Station(11, 700, 500, 3, 0);
    f.Reward(11, "B2", 1, "Soul");
    f.Station(12, 600, 620, 3, 0);
    f.Reward(12, "Best", 1, "Opulent");
    f.Station(13, 800, 500, 9, 0);
    f.Reward(13, "End", 1, "Time");
    CHECK(f.Run().inheritedRunes == 2 && !Info(f.analyzer.LastPlan(), 12).inRoute);
}

int main() {
    try {
        RewardsAndOverrides();
        Stacking();
        SameCountAndPlacementBudget();
        Lifecycle();
        FinishedLogbookAndSecondEncounter();
        DetonationKeepsUnclaimedRecipes();
        NoStationsAndCancellation();
        RuneFinaleOrder();
        RuneFinaleBudgetAndReplan();
        RuneFinalePriority();
        RuneFinaleRecipeValue();
        ExpeditionMods();
        LateExpeditionMods();
        PanelRecipe();
        PanelNames();
        AdviceSurvivesDetonation();
        RuneFinaleRarityOrder();
        RuneFinaleSingleCharge();
        std::cout << "All router tests passed.\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
