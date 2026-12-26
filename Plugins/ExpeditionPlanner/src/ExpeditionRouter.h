#pragma once
// Expedition entity tracker, Runeshape tier evaluator, map-mod scaler,
// and explosive chain router with cluster-packing & forward circle shifting.

#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "NinjaPricerClient.h"
#include "PlannerSettings.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <future>
#include <memory>
#include <optional>
#include <stop_token>
#include <tuple>
#include <unordered_set>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace ExpRouter {

enum class Tier : int {
    S = 0,
    A = 1,
    B = 2,
    Trash = 3
};

enum class TargetKind : int {
    Runeshape = 0,
    KaruiChest,
    RareCurrencyChest,
    WaystoneChest,
    Strongbox,
    CurrencyChest,
    Relic,
    OtherTarget,
    OtherChest
};

inline const char* TargetKindName(TargetKind k) {
    switch (k) {
        case TargetKind::Runeshape:         return "Runeshape";
        case TargetKind::KaruiChest:        return "KaruiChest";
        case TargetKind::RareCurrencyChest: return "RareCurrency";
        case TargetKind::WaystoneChest:     return "Waystone";
        case TargetKind::Strongbox:         return "Strongbox";
        case TargetKind::CurrencyChest:     return "Currency";
        case TargetKind::Relic:             return "Relic";
        case TargetKind::OtherTarget:       return "Other";
        default:                            return "OtherChest";
    }
}

struct PricedReward {
    std::string name;
    int         count       = 0;
    float       unitDiv     = 0.0f;
    float       totalDiv    = 0.0f;
    float       totalChaos  = 0.0f;
    bool        priced      = false;
    bool        fromNinja   = false;
    std::string propagatingRunes;
    int         propagatingCount = 0;
    bool        propagatingHasRare = false;
    bool        opulence = false;
    int         comboWeight = 0;
    int         recipeSize = 0;
    int         sourceIndex = -1;
};

struct RuneshapeInfo {
    uint64_t    entityId      = 0;
    uint32_t    color         = 0;
    std::string anchorName;
    int         holeCount     = 0;
    bool        isUnique      = false;
    bool        completed     = false;
    bool        forced        = false;
    bool        ignored       = false;
    bool        opulence      = false;
    bool        propagatingRare = false;
    uint32_t    propagationMask = 0;
    int         propagationCount = 0;
    int         comboWeight = 0;

    bool        hasCoords     = false;
    float       gridX         = 0.0f;
    float       gridY         = 0.0f;
    float       terrainZ      = 0.0f;
    float       distFromStart = 0.0f;

    std::vector<PricedReward> rewards;
    std::vector<int> runeIds;
    float       bestDiv       = 0.0f;
    float       bestChaos     = 0.0f;
    std::string bestName;
    int         bestCount     = 0;
    Tier        tier          = Tier::Trash;
    bool        isValuable    = false;
    bool        inRoute       = false;
    bool        finale        = false; // last stop of the RuneFinale preset
    int         order         = 0;     // position in the RuneFinale chain, from 1
    float       rarityBonus   = 0.0f;  // % monster rarity from remnants completed before it
    int         anchorRuneIdx = -1;
    int         hostBestIndex = -1;
    std::vector<int> hostRunes;
};

struct TargetPoint {
    uint32_t    entityId   = 0;
    TargetKind  kind       = TargetKind::OtherChest;
    float       gridX      = 0.0f;
    float       gridY      = 0.0f;
    float       terrainZ   = 0.0f;
    float       weight     = 0.0f;
    int         rarity     = 0;
    bool        opened     = false;
    bool        inRoute    = false;
    std::string pathNarrow;
    std::string animPath;
};

struct DiagEntity {
    uint32_t    id       = 0;
    int         type     = 0;
    int         subtype  = 0;
    int         rarity   = 0;
    bool        opened   = false;
    bool        sleeping = false;
    float       gridX    = 0.0f;
    float       gridY    = 0.0f;
    std::string path;
    std::string animPath;
    std::string tgtPath;
    std::string baseName;
};

struct AreaModInfo {
    std::string statId;
    int         value = 0;
    std::string text;
};

struct EffectiveParams {
    bool  isGrand    = false;
    int   maxCharges = 15;
    float maxStep    = 115.0f;
    float blastR     = 55.0f;
    int   bonusCharges = 0;
    float pctCharges   = 0.0f;
    float pctStep      = 0.0f;
    float pctRadius    = 0.0f;
    float rarityPerRemnant = 0.0f; // % monster rarity added by each completed remnant
    bool  runesPass    = true;
};

struct PlacedBomb {
    uint32_t entityId = 0;
    float    gridX    = 0.0f;
    float    gridY    = 0.0f;
    float    terrainZ = 0.0f;
    bool     sleeping = false;
};

struct RouteNode {
    int         index        = 0;
    float       gridX        = 0.0f;
    float       gridY        = 0.0f;
    float       terrainZ     = 0.0f;
    float       stepDist     = 0.0f;
    float       stepScore    = 0.0f;
    int         coveredCount = 0;
    bool        hitsValuableRuneshape = false;
    std::string note;
};

struct PlanResult {
    std::string areaName;
    uint64_t    areaCounter   = 0;
    bool        hasExpedition = false;
    bool        hasDetonator  = false;
    bool        canPlan       = false;
    bool        stacking      = false;
    bool        finaleMode    = false; // stacking that must end on the largest remnant
    int         finaleHoles   = 0;
    int         inheritedRunes = 0;    // distinct runes passed on to the finale
    float       startX        = 0.0f;
    float       startY        = 0.0f;
    float       startZ        = 0.0f;

    EffectiveParams effective;

    bool  targetingRuneshape = false;
    bool  hasBoss            = false;
    float totalRouteDiv      = 0.0f;
    float totalRouteScore    = 0.0f;

    int   coveredKarui       = 0;
    int   coveredRareCurr    = 0;
    int   coveredWaystones   = 0;
    int   coveredStrongbox   = 0;
    int   coveredCurrChests  = 0;
    int   coveredRelics      = 0;
    int   coveredOther       = 0;
    int   coveredOtherChests = 0;

    int   totalKarui         = 0;
    int   totalRareCurr      = 0;
    int   totalWaystones     = 0;
    int   totalStrongbox     = 0;
    int   totalCurrChests    = 0;
    int   totalRelics        = 0;
    int   totalOther         = 0;
    int   totalOtherChests   = 0;

    std::vector<RuneshapeInfo> runeshapes;
    std::vector<TargetPoint>   targets;
    std::vector<RouteNode>     route;
    std::vector<PlacedBomb>    placedBombs;
    bool                       hasIndicator = false;
    PlacedBomb                 indicator{};
    bool                       indicatorFail = false;
    std::vector<DiagEntity>    diagEntities;
    std::vector<AreaModInfo>   areaMods;
};

struct PanelPick {
    int row     = -1; // panel row to select
    int station = -1; // index into PlanResult::runeshapes
};

// One spelling for a reward. The host and the game panel differ in three ways:
//   "Detonate Living" x1      vs  "Skill: Detonate Living"
//   "Unique Belt" x1          vs  "[Rarity|Unique] Belt" x1
//   "5x Random Currency" x1   vs  "Random Currency" x5
inline std::pair<std::string, int> RewardKey(std::string_view raw, int count) {
    std::string name;
    for (size_t i = 0; i < raw.size(); ++i) {
        const size_t close = raw[i] == '[' ? raw.find(']', i) : std::string_view::npos;
        if (close == std::string_view::npos) {
            name += static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i])));
            continue;
        }
        auto shown = raw.substr(i + 1, close - i - 1);
        if (const auto bar = shown.rfind('|'); bar != std::string_view::npos) shown.remove_prefix(bar + 1);
        for (const unsigned char ch : shown) name += static_cast<char>(std::tolower(ch));
        i = close;
    }
    const auto trim = [&] {
        name.erase(0, name.find_first_not_of(' '));
        while (!name.empty() && name.back() == ' ') name.pop_back();
    };
    trim();
    if (name.starts_with("skill:")) {
        name.erase(0, 6);
        trim();
    }
    size_t digits = 0;
    int inner = 0;
    while (digits < name.size() && digits < 4 && name[digits] >= '0' && name[digits] <= '9')
        inner = inner * 10 + (name[digits++] - '0');
    if (digits && inner > 0 && name.compare(digits, 2, "x ") == 0) {
        count *= inner;
        name.erase(0, digits + 2);
        trim();
    }
    return {name, count};
}

// The game's recipe panel does not say which remnant it belongs to. Recognise
// it by the rewards listed. Remnants that share an anchor rune and size list the
// same rewards, and the plan gives them different recipes on purpose, so every
// remnant that fits equally well gets its own pick. Remnants still to be set off
// come first; one already completed is used only when nothing else fits.
inline std::vector<PanelPick> MatchPanelRecipes(const PlanResult& plan,
                                                const std::vector<std::pair<std::string, int>>& panelRows) {
    std::vector<PanelPick> picks;
    std::vector<std::pair<std::string, int>> rows;
    for (const auto& [name, count] : panelRows) rows.push_back(RewardKey(name, count));
    for (const bool completed : {false, true}) {
        int bestHits = 0, bestExtra = 0;
        for (int i = 0; i < static_cast<int>(plan.runeshapes.size()); ++i) {
            const auto& rs = plan.runeshapes[i];
            // Without an order the station is not on the route: no advice to give.
            if (rs.completed != completed || rs.rewards.empty() || rs.order <= 0) continue;
            int hits = 0;
            for (const auto& [name, count] : rows)
                hits += std::any_of(rs.rewards.begin(), rs.rewards.end(),
                                    [&](const auto& rw) { return RewardKey(rw.name, rw.count) == std::pair(name, count); });
            const int extra = std::abs(static_cast<int>(rs.rewards.size()) - static_cast<int>(rows.size()));
            // Either side can hold rows the other lacks (a scrolled list, a recipe the host does not know).
            if (hits * 2 <= static_cast<int>((std::min)(rows.size(), rs.rewards.size()))) continue;
            if (hits < bestHits || (hits == bestHits && extra > bestExtra)) continue;
            if (hits != bestHits || extra != bestExtra) picks.clear();
            bestHits = hits;
            bestExtra = extra;

            const auto want = RewardKey(rs.rewards.front().name, rs.rewards.front().count);
            int row = -1;
            for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
                if (rows[r] != want) continue;
                row = row == -1 ? r : -2; // listed twice: only the runes differ, which the text does not show
            }
            if (row >= 0) picks.push_back({row, i});
        }
        if (!picks.empty()) break;
    }
    std::sort(picks.begin(), picks.end(), [&](const auto& a, const auto& b) {
        return plan.runeshapes[a.station].order < plan.runeshapes[b.station].order;
    });
    return picks;
}

inline std::string ToAsciiLower(std::string_view src) {
    std::string s;
    s.reserve(src.size());
    for (unsigned char c : src) {
        s.push_back(static_cast<char>(std::tolower(c)));
    }
    return s;
}

inline std::string WideToAsciiLower(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) {
        if (c < 0x80) s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        else s.push_back('?');
    }
    return s;
}

inline bool HasOpulence(std::string_view runes) {
    const auto names = ToAsciiLower(runes);
    return names.find("opulence") != std::string::npos || names.find("opulent") != std::string::npos;
}

// What the open panel showed and how each remnant compared, for the debug log.
inline std::string FormatPanelLog(const PlanResult& plan, const std::vector<std::pair<std::string, int>>& rows) {
    std::ostringstream out;
    out << "\n-- Open recipe panel (" << rows.size() << " rows) --\n";
    for (const auto& [name, count] : rows) out << "  " << count << "x " << name << "\n";
    if (rows.empty()) return out.str();
    for (const auto& rs : plan.runeshapes) {
        int hits = 0;
        for (const auto& [name, count] : rows)
            hits += std::any_of(rs.rewards.begin(), rs.rewards.end(), [&](const auto& rw) {
                return RewardKey(rw.name, rw.count) == RewardKey(name, count);
            });
        out << "  id=" << rs.entityId << " order=" << rs.order << " completed=" << (rs.completed ? 1 : 0)
            << " hits=" << hits << "/" << rs.rewards.size();
        if (!rs.rewards.empty()) out << " advice=" << rs.rewards.front().count << "x " << rs.rewards.front().name;
        out << "\n";
    }
    for (const auto& pick : MatchPanelRecipes(plan, rows))
        out << "  PICK row " << pick.row + 1 << " for #" << plan.runeshapes[pick.station].order << "\n";
    return out.str();
}

// Apply the area's modifiers to the charge count, placement range and blast radius.
// Ids are those of the host's map-mod table. The keystone is a single stat whose
// id names none of the three things it changes.
inline void ApplyExpeditionMods(EffectiveParams& ep, const std::vector<AreaModInfo>& mods) {
    float pctArea = 0.0f;
    int   onlyCharges = 0; // "have only N Explosives" overrides every other bonus
    const auto limit = [&](int n) {
        if (n > 0) onlyCharges = onlyCharges ? (std::min)(onlyCharges, n) : n;
    };
    for (const auto& m : mods) {
        const std::string id = ToAsciiLower(m.statId);
        const auto has = [&](std::string_view part) { return id.find(part) != std::string::npos; };
        const float value = static_cast<float>(m.value);
        if (has("extreme_archaeology")) {
            if (m.value == 0) continue;
            limit(1);
            ep.pctRadius += 150.0f;
            ep.pctStep += 100.0f;
            continue;
        }
        if (!has("expedition") && !has("explosive")) continue;
        if (has("per_remnant_completed")) {
            ep.rarityPerRemnant += value;
        } else if (has("do_not_pass_runic_modifiers")) {
            if (m.value != 0) ep.runesPass = false;
        } else if (has("only_one_explosive")) {
            if (m.value != 0) limit(1);
        } else if (has("only_x_explosives")) {
            limit(m.value);
        } else if (has("explosion_area_of_effect")) {
            pctArea += value;
        } else if (has("radius")) {
            ep.pctRadius += value;
        } else if (has("placement") || has("range") || has("distance")) {
            ep.pctStep += value;
        } else if (has("explosive") && (has("count") || has("number") || has("extra") || has("+"))) {
            if (has("+%") || has("pct")) ep.pctCharges += value;
            else ep.bonusCharges += m.value;
        }
    }
    // More area grows the radius by its square root.
    ep.blastR *= (std::max)(0.25f, 1.0f + ep.pctRadius / 100.0f) *
                 std::sqrt((std::max)(0.0625f, 1.0f + pctArea / 100.0f));
    ep.maxStep *= (std::max)(0.25f, 1.0f + ep.pctStep / 100.0f);
    const float scaled = static_cast<float>(ep.maxCharges) * (1.0f + ep.pctCharges / 100.0f);
    ep.maxCharges = std::clamp(static_cast<int>(std::round(scaled)) + ep.bonusCharges, 1, 30);
    if (onlyCharges) ep.maxCharges = (std::min)(onlyCharges, 30);
}

enum class RuneTier : int { B = 0, A = 1, S = 2, SPlus = 3 };

// Priority of a propagating rune in the RuneFinale preset. Edit the lists to retune.
inline RuneTier ClassifyRune(std::string_view rune) {
    if (HasOpulence(rune)) return RuneTier::SPlus;
    const auto name = ToAsciiLower(rune);
    const auto hasWord = [&](std::string_view word) {
        const auto letter = [](char c) { return c >= 'a' && c <= 'z'; };
        for (size_t at = name.find(word); at != std::string::npos; at = name.find(word, at + 1)) {
            const size_t end = at + word.size();
            if ((at == 0 || !letter(name[at - 1])) && (end == name.size() || !letter(name[end]))) return true;
        }
        return false;
    };
    for (const auto word : {"power", "death", "bond"}) if (hasWord(word)) return RuneTier::S;
    for (const auto word : {"time", "oath", "rebirth"}) if (hasWord(word)) return RuneTier::A;
    return RuneTier::B;
}

// Only the dedicated ground-loot preset trades recipe value for propagation.
inline bool BetterRecipe(const PricedReward& a, const PricedReward& b, bool stacking) {
    if (stacking) {
        if (a.opulence != b.opulence) return a.opulence;
        if (a.propagatingCount != b.propagatingCount) return a.propagatingCount > b.propagatingCount;
        if (a.comboWeight != b.comboWeight) return a.comboWeight > b.comboWeight;
        if (a.propagatingHasRare != b.propagatingHasRare) return a.propagatingHasRare;
        if (a.recipeSize != b.recipeSize) return a.recipeSize > b.recipeSize;
    }
    return a.totalDiv > b.totalDiv;
}

inline float Dist2D(float x1, float y1, float x2, float y2) {
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    return std::sqrt(dx * dx + dy * dy);
}

inline Tier ClassifyTier(float divVal, const PlannerSettings& s) {
    if (divVal >= s.TierSDiv) return Tier::S;
    if (divVal >= s.TierADiv) return Tier::A;
    if (divVal >= s.TierBDiv) return Tier::B;
    return Tier::Trash;
}

inline const char* TierName(Tier t) {
    switch (t) {
        case Tier::S:     return "S";
        case Tier::A:     return "A";
        case Tier::B:     return "B";
        default:          return "Trash";
    }
}

inline std::string FormatDebugLog(const PlanResult& plan, const PlannerSettings& s) {
    std::ostringstream out;
    out << "=== ExpeditionPlanner Route Log ===\n";
    out << "Area: " << plan.areaName << " (counter=" << plan.areaCounter << ")\n";
    out << "Profile: " << (plan.effective.isGrand ? "Grand" : "Normal")
        << " | EffectiveCharges=" << plan.effective.maxCharges
        << " EffectiveStep=" << plan.effective.maxStep
        << " EffectiveBlastR=" << plan.effective.blastR
        << " (mods: +charges=" << plan.effective.bonusCharges
        << " +" << plan.effective.pctCharges << "%"
        << " step+" << plan.effective.pctStep << "%"
        << " rad+" << plan.effective.pctRadius << "%)"
        << " RarityPerRemnant=" << plan.effective.rarityPerRemnant
        << " RunesPass=" << (plan.effective.runesPass ? 1 : 0) << "\n";
    out << "MinTargetDiv=" << s.MinTargetRuneshapeDiv << "\n";
    out << "Weights: Karui=" << s.WeightKaruiChest
        << " RareCurr=" << s.WeightRareCurrency
        << " Strongbox=" << s.WeightStrongbox
        << " Curr=" << s.WeightCurrencyChest
        << " Relic=" << s.WeightRelic
        << " Other=" << s.WeightOther
        << " OtherChest=" << s.WeightOtherChest << "\n";
    out << "Detonator: " << (plan.hasDetonator ? "FOUND" : "NOT FOUND")
        << " start=(" << plan.startX << ", " << plan.startY << ")\n";
    out << "Mode: " << (plan.finaleMode ? "RuneFinale" : plan.stacking ? "RuneStacking" : plan.targetingRuneshape ? "Runeshape+Loot" : "LootOnly")
        << " | RouteDiv=" << plan.totalRouteDiv
        << " Score=" << plan.totalRouteScore << "\n";
    if (plan.finaleMode)
        out << "Finale: slots=" << plan.finaleHoles << " inheritedRunes=" << plan.inheritedRunes << "\n";

    out << "\n-- Area Mods (" << plan.areaMods.size() << ") --\n";
    for (const auto& m : plan.areaMods) {
        out << "  statId=" << m.statId << " val=" << m.value << " | " << m.text << "\n";
    }

    out << "\n-- Runeshapes (" << plan.runeshapes.size() << ") --\n";
    for (const auto& rs : plan.runeshapes) {
        out << "  id=" << rs.entityId
            << " tier=" << TierName(rs.tier)
            << " valuable=" << (rs.isValuable ? 1 : 0)
            << " inRoute=" << (rs.inRoute ? 1 : 0)
            << " finale=" << (rs.finale ? 1 : 0)
            << " order=" << rs.order << " rarity+" << rs.rarityBonus << "%"
            << " completed=" << (rs.completed ? 1 : 0)
            << " opulence=" << rs.opulence << " propagation=" << rs.propagationCount
            << " combo=" << rs.comboWeight << " slots=" << rs.holeCount
            << " pos=(" << rs.gridX << ", " << rs.gridY << ")"
            << " dist=" << rs.distFromStart
            << " best=" << rs.bestCount << "x " << rs.bestName
            << " (" << rs.bestDiv << " div / " << rs.bestChaos << " c)\n";
    }

    out << "\n-- Targets (" << plan.targets.size() << ") --\n";
    for (const auto& tp : plan.targets) {
        out << "  id=" << tp.entityId
            << " kind=" << TargetKindName(tp.kind)
            << " w=" << tp.weight
            << " rar=" << tp.rarity
            << " inRoute=" << (tp.inRoute ? 1 : 0)
            << " pos=(" << tp.gridX << ", " << tp.gridY << ")"
            << " path=" << tp.pathNarrow
            << " anim=" << tp.animPath << "\n";
    }

    out << "\n-- Planned Route (" << plan.route.size() << " charges) --\n";
    for (const auto& nd : plan.route) {
        out << "  #" << nd.index
            << " pos=(" << nd.gridX << ", " << nd.gridY << ")"
            << " stepDist=" << nd.stepDist
            << " covered=" << nd.coveredCount
            << " score=" << nd.stepScore
            << " hitRS=" << (nd.hitsValuableRuneshape ? 1 : 0)
            << " [" << nd.note << "]\n";
    }

    out << "\n-- Placed Bombs (" << plan.placedBombs.size() << ") --\n";
    for (size_t i = 0; i < plan.placedBombs.size(); ++i) {
        const auto& pb = plan.placedBombs[i];
        const float dStart = Dist2D(plan.startX, plan.startY, pb.gridX, pb.gridY);
        const float dPrev = (i == 0) ? dStart : Dist2D(plan.placedBombs[i - 1].gridX, plan.placedBombs[i - 1].gridY, pb.gridX, pb.gridY);
        out << "  #" << (i + 1) << " id=" << pb.entityId
            << " pos=(" << pb.gridX << ", " << pb.gridY << ")"
            << " distStart=" << dStart << " distPrev=" << dPrev << "\n";
    }
    if (plan.hasIndicator) {
        const float dStart = Dist2D(plan.startX, plan.startY, plan.indicator.gridX, plan.indicator.gridY);
        out << "  [Indicator] pos=(" << plan.indicator.gridX << ", " << plan.indicator.gridY
            << ") distStart=" << dStart << " fail=" << (plan.indicatorFail ? 1 : 0) << "\n";
    }

    out << "\n-- Raw Expedition-Related Entities (" << plan.diagEntities.size() << ") --\n";
    for (const auto& de : plan.diagEntities) {
        out << "  id=" << de.id
            << " type=" << de.type
            << " sub=" << de.subtype
            << " rar=" << de.rarity
            << " open=" << (de.opened ? 1 : 0)
            << " slp=" << (de.sleeping ? 1 : 0)
            << " pos=(" << de.gridX << ", " << de.gridY << ")"
            << " path=" << de.path;
        if (!de.animPath.empty()) out << " anim=" << de.animPath;
        if (!de.tgtPath.empty())  out << " tgt=" << de.tgtPath;
        if (!de.baseName.empty()) out << " base=" << de.baseName;
        out << "\n";
    }
    return out.str();
}

struct WalkGridView {
    const uint8_t* data = nullptr;
    int            w = 0;
    int            h = 0;
    size_t         sizeBytes = 0;
    std::shared_ptr<const std::vector<uint8_t>> owner;

    WalkGridView Owned() const {
        if (!Valid() || (w & 1) != 0 || sizeBytes != static_cast<size_t>(w / 2) * h ||
            sizeBytes > 128u * 1024u * 1024u) return {};
        if (owner) return *this;
        auto copy = std::make_shared<const std::vector<uint8_t>>(data, data + sizeBytes);
        return {copy->data(), w, h, sizeBytes, copy};
    }

    static WalkGridView Capture(const PluginSDK::TerrainService& terrain) {
        // SDK v6 requires release before the next snapshot, even during area
        // loading. No host handle or pointer escapes this function.
        auto pinned = terrain.GetWalkableGrid();
        return WalkGridView{pinned.Data(), pinned.Width(), pinned.Height(), pinned.SizeBytes()}.Owned();
    }

    bool Valid() const { return data != nullptr && w > 0 && h > 0 && sizeBytes > 0; }

    bool IsWalkable(int gx, int gy) const {
        if (!Valid()) return true; // no grid => don't block
        if (gx < 0 || gy < 0 || gx >= w || gy >= h) return false;
        const size_t rowStride = static_cast<size_t>(w / 2);
        const size_t idx = static_cast<size_t>(gy) * rowStride + static_cast<size_t>(gx / 2);
        if (idx >= sizeBytes) return false;
        const uint8_t nib = (gx & 1) ? (data[idx] >> 4) : (data[idx] & 0x0F);
        return nib != 0;
    }

    bool IsWalkableF(float gx, float gy) const {
        return IsWalkable(static_cast<int>(std::lround(gx)), static_cast<int>(std::lround(gy)));
    }

    bool IsSafePlacement(int gx, int gy) const {
        if (!Valid()) return true;
        for (int dy = -3; dy <= 3; ++dy) {
            for (int dx = -3; dx <= 3; ++dx) {
                if (dx * dx + dy * dy > 10) continue;
                if (!IsWalkable(gx + dx, gy + dy)) return false;
            }
        }
        return true;
    }

    // Snap a coordinate to the nearest safe walkable cell (with 2-cell clearance) within maxRadius cells.
    bool SnapWalkable(float& gx, float& gy, int maxRadius = 14) const {
        if (!Valid()) return true;
        const int cx = static_cast<int>(std::lround(gx));
        const int cy = static_cast<int>(std::lround(gy));
        if (IsSafePlacement(cx, cy)) return true;

        for (int r = 1; r <= maxRadius; ++r) {
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::abs(dx) != r && std::abs(dy) != r) continue;
                    if (IsSafePlacement(cx + dx, cy + dy)) {
                        gx = static_cast<float>(cx + dx);
                        gy = static_cast<float>(cy + dy);
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // Line-of-sight check across the walkable grid: allows fuse wire to cross small props/tables,
    // rejects only wide solid walls/cliffs (>= ~16 grid units thick).
    bool HasClearPath(float x1, float y1, float x2, float y2) const {
        if (!Valid()) return true;
        const float dist = std::hypot(x2 - x1, y2 - y1);
        if (dist < 2.0f) return true;
        const int steps = static_cast<int>(std::ceil(dist / 2.0f));
        int blockedRun = 0;
        for (int i = 1; i < steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float px = x1 + (x2 - x1) * t;
            const float py = y1 + (y2 - y1) * t;
            if (!IsWalkableF(px, py)) {
                ++blockedRun;
                if (blockedRun >= 8) return false; // >= ~16 grid units of solid wall/cliff
            } else {
                blockedRun = 0;
            }
        }
        return true;
    }
};

class ExpeditionAnalyzer {
public:
    // Manual per-Runeshape overrides: +1 = force target, -1 = force ignore, 0 = auto
    std::unordered_map<uint64_t, int> ManualOverrides;

    void ResetArea(uint64_t areaCounter) {
        m_advice.clear();
        m_areaCounter = areaCounter;
        m_nextModCheck = {};
        m_areaModValues.clear();
        m_detonatorFound = false;
        m_bossFound      = false;
        m_detX = m_detY = m_detZ = 0.0f;
        CancelRoute();
        m_lastActiveDetId = 0;
        m_finished = false;
        m_previousDetonators.clear();
        m_cachedDetonators.clear();
        m_finishedDetonators.clear();
        m_lastRuneshapes.clear();
        m_gridData = nullptr;
        m_hasIndicator = false;
        m_cachedTargets.clear();
        m_cachedCoords.clear();
        m_diagEntities.clear();
        m_animatedCache.clear();
        m_seenTargets.clear();
        m_placedBombs.clear();
        ManualOverrides.clear();
        m_lastPlan = {};
        m_dirty = true;
    }

    uint64_t CurrentAreaCounter() const { return m_areaCounter; }
    void InvalidateRoute() { m_dirty = true; }
    bool NeedsUpdate() const { return m_dirty; }
    uint64_t PlanVersion() const { return m_planVersion; }

    const PlanResult& Update(const PluginSDK::Snapshot& snap,
                             const PluginSDK::Context* ctx,
                             const NinjaPricerClient& ninja,
                             const PlannerSettings& settings,
                             const WalkGridView& walkGrid,
                             bool forceRecompute, bool diagnostics = false) {
        if (snap.AreaChangeCounter != m_areaCounter) {
            ResetArea(snap.AreaChangeCounter);
        }

        auto stations = ctx->Runeshape.Runeshapes();
        std::unordered_set<uint32_t> stationIds;
        for (const auto& rs : stations) stationIds.insert(static_cast<uint32_t>(rs.entityId));
        std::unordered_map<uint32_t, PlacedBomb> frameBombs;
        std::unordered_set<uint32_t> seenDetonators;
        std::vector<PlacedBomb> detonationEvidence;
        m_seenTargets.clear();
        m_hasIndicator = false;
        m_indicatorFail = false;
        bool entityChanged = false;
        int animatedReadsLeft = 32;
        for (const auto& e : snap.Entities) {
            if (!e.IsValid) continue;

            if (stationIds.contains(e.Id)) {
                auto& coord = m_cachedCoords[e.Id];
                if (coord.x != e.GridPositionX || coord.y != e.GridPositionY || coord.z != e.TerrainHeight) {
                    coord = { e.GridPositionX, e.GridPositionY, e.TerrainHeight };
                    entityChanged = true;
                }
            }

            // Do not materialize diagnostic strings or read components for the
            // hundreds of monsters, projectiles and wires spawned after a chain.
            if (e.EntityType == PluginSDK::EntityType::Item || e.EntityType == PluginSDK::EntityType::Player)
                continue;
            const auto pathLower = WideToAsciiLower(e.Path);
            const bool isExpPath = pathLower.find("expedition") != std::string::npos ||
                                   pathLower.find("runeshape") != std::string::npos ||
                                   pathLower.find("kalguur") != std::string::npos;
            if (e.EntityType == PluginSDK::EntityType::Monster) {
                if (isExpPath && (e.Rarity >= 3 || pathLower.find("boss") != std::string::npos))
                    m_bossFound = true;
                if (!e.IsSleeping && pathLower.find("/monsters/leagueexpedition") != std::string::npos)
                    detonationEvidence.push_back({e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight});
                continue;
            }
            if (!isExpPath && e.EntityType != PluginSDK::EntityType::ExpeditionMarker &&
                e.EntityType != PluginSDK::EntityType::ExpeditionRemnant &&
                e.EntitySubtype != PluginSDK::EntitySubtype::ExpeditionChest) continue;

            // Cache detonators across the area so moving away or leaving the awake
            // bubble does not drop the active chain or reset placed bombs.
            if (pathLower.find("expeditiondetonator") != std::string::npos) {
                seenDetonators.insert(e.Id);
                auto it = m_cachedDetonators.find(e.Id);
                if (it == m_cachedDetonators.end()) {
                    m_cachedDetonators[e.Id] = {e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight, e.IsSleeping};
                    entityChanged = true;
                } else {
                    if (it->second.gridX != e.GridPositionX || it->second.gridY != e.GridPositionY) {
                        entityChanged = true;
                    }
                    it->second.gridX = e.GridPositionX;
                    it->second.gridY = e.GridPositionY;
                    it->second.terrainZ = e.TerrainHeight;
                    it->second.sleeping = e.IsSleeping;
                }
                continue;
            }

            if (pathLower.find("expeditionplacementindicator") != std::string::npos) {
                if (e.IsSleeping) continue;
                m_hasIndicator = true;
                m_indicator = {e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight};
                if (settings.ShowPlacementDebug && e.Components.HasAnimated()) {
                    const auto anim = ctx->Components.ReadAnimated(e.Components.Animated);
                    m_indicatorFail = anim.Valid && ToAsciiLower(anim.Path).find("fail") != std::string::npos;
                }
                continue;
            }
            if (pathLower.find("expeditionexplosive") != std::string::npos &&
                pathLower.find("fuse") == std::string::npos && pathLower.find("indicator") == std::string::npos) {
                frameBombs[e.Id] = {e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight};
                continue;
            }
            if (e.EntityType != PluginSDK::EntityType::ExpeditionMarker &&
                e.EntityType != PluginSDK::EntityType::ExpeditionRemnant &&
                e.EntityType != PluginSDK::EntityType::Chest &&
                e.EntitySubtype != PluginSDK::EntitySubtype::ExpeditionChest &&
                pathLower.find("expeditionrelic") == std::string::npos) continue;

            std::string animLower;
            if (auto ait = m_animatedCache.find(e.Id); ait != m_animatedCache.end()) {
                animLower = ait->second;
            } else if (e.Components.HasAnimated() && animatedReadsLeft > 0) {
                --animatedReadsLeft;
                const auto an = ctx->Components.ReadAnimated(e.Components.Animated);
                if (an.Valid) m_animatedCache[e.Id] = animLower = ToAsciiLower(an.Path);
            }
            if (diagnostics) {
                auto& de = m_diagEntities[e.Id];
                de.id = e.Id;
                de.type = static_cast<int>(e.EntityType);
                de.subtype = static_cast<int>(e.EntitySubtype);
                de.rarity = e.Rarity;
                de.opened = e.IsChestOpened;
                de.sleeping = e.IsSleeping;
                de.gridX = e.GridPositionX;
                de.gridY = e.GridPositionY;
                de.path = pathLower;
                de.animPath = animLower;
                de.tgtPath = ToAsciiLower(e.TgtPath);
            }

            // 2. Classify chests, strongboxes, waystones, relics, and special markers
            TargetKind kind;
            bool isTarget = false;
            const std::string combined = pathLower + " " + animLower + " " + ToAsciiLower(e.TgtPath);

            if (e.EntityType == PluginSDK::EntityType::ExpeditionRemnant ||
                pathLower.find("expeditionrelic") != std::string::npos) {
                isTarget = true;
                kind = TargetKind::Relic;
            } else if (e.EntityType == PluginSDK::EntityType::Chest ||
                       e.EntitySubtype == PluginSDK::EntitySubtype::ExpeditionChest) {
                if (isExpPath || e.EntitySubtype == PluginSDK::EntitySubtype::ExpeditionChest) {
                    isTarget = true;
                    if (combined.find("karui") != std::string::npos ||
                        combined.find("sealed") != std::string::npos ||
                        combined.find("kalguur") != std::string::npos) {
                        kind = TargetKind::KaruiChest;
                    } else if (combined.find("waystone") != std::string::npos ||
                               combined.find("chestmaps") != std::string::npos ||
                               combined.find("_maps") != std::string::npos ||
                               combined.find("/maps") != std::string::npos ||
                               combined.find("mapchest") != std::string::npos) {
                        kind = TargetKind::WaystoneChest;
                    } else if (combined.find("strongbox") != std::string::npos ||
                               combined.find("unique") != std::string::npos) {
                        kind = TargetKind::Strongbox;
                    } else if (combined.find("rarecurrency") != std::string::npos ||
                               combined.find("rare_currency") != std::string::npos ||
                               (combined.find("currency") != std::string::npos && e.Rarity >= 2)) {
                        kind = TargetKind::RareCurrencyChest;
                    } else if (combined.find("currency") != std::string::npos) {
                        kind = TargetKind::CurrencyChest;
                    } else {
                        kind = TargetKind::OtherChest;
                    }
                }
            } else if (e.EntityType == PluginSDK::EntityType::ExpeditionMarker) {
                // Only capture markers that actually represent chests/logbooks/flags (skip plain monster markers)
                if (combined.find("karui") != std::string::npos ||
                    combined.find("sealed") != std::string::npos) {
                    isTarget = true;
                    kind = TargetKind::KaruiChest;
                } else if (combined.find("rarecurrency") != std::string::npos ||
                           combined.find("rare_currency") != std::string::npos) {
                    isTarget = true;
                    kind = TargetKind::RareCurrencyChest;
                } else if (combined.find("currency") != std::string::npos) {
                    isTarget = true;
                    kind = TargetKind::CurrencyChest;
                } else if (combined.find("waystone") != std::string::npos ||
                           combined.find("chestmaps") != std::string::npos ||
                           combined.find("_maps") != std::string::npos ||
                           combined.find("/maps") != std::string::npos ||
                           combined.find("mapchest") != std::string::npos) {
                    isTarget = true;
                    kind = TargetKind::WaystoneChest;
                } else if (combined.find("strongbox") != std::string::npos ||
                           combined.find("unique") != std::string::npos) {
                    isTarget = true;
                    kind = TargetKind::Strongbox;
                } else if (combined.find("logbook") != std::string::npos ||
                           combined.find("flag") != std::string::npos ||
                           combined.find("boss") != std::string::npos) {
                    isTarget = true;
                    kind = TargetKind::OtherTarget;
                }
            }

            if (isTarget) {
                if (e.IsChestOpened && !e.IsSleeping && e.EntitySubtype == PluginSDK::EntitySubtype::ExpeditionChest)
                    detonationEvidence.push_back({e.Id, e.GridPositionX, e.GridPositionY, e.TerrainHeight});
                m_seenTargets.insert(e.Id);
                auto it = m_cachedTargets.find(e.Id);
                if (it == m_cachedTargets.end()) {
                    TargetPoint tp;
                    tp.entityId   = e.Id;
                    tp.kind       = kind;
                    tp.gridX      = e.GridPositionX;
                    tp.gridY      = e.GridPositionY;
                    tp.terrainZ   = e.TerrainHeight;
                    tp.rarity     = e.Rarity;
                    tp.opened     = e.IsChestOpened;
                    tp.pathNarrow = pathLower;
                    tp.animPath   = animLower;
                    m_cachedTargets[e.Id] = std::move(tp);
                    entityChanged = true;
                } else {
                    if (it->second.opened != e.IsChestOpened || it->second.kind != kind ||
                        it->second.gridX != e.GridPositionX || it->second.gridY != e.GridPositionY) {
                        it->second.kind = kind;
                        it->second.animPath = animLower;
                        it->second.opened = e.IsChestOpened;
                        entityChanged = true;
                    }
                    it->second.gridX    = e.GridPositionX;
                    it->second.gridY    = e.GridPositionY;
                    it->second.terrainZ = e.TerrainHeight;
                }
            }
        }

        if (!diagnostics) m_diagEntities.clear();
        if (snap.Player.IsValid) {
            const auto removed = std::erase_if(m_cachedTargets, [&](const auto& entry) {
                const auto& t = entry.second;
                return !m_seenTargets.contains(entry.first) &&
                       Dist2D(snap.Player.GridPositionX, snap.Player.GridPositionY, t.gridX, t.gridY) < 180.f;
            });
            entityChanged |= removed != 0;
            const auto removedDet = std::erase_if(m_cachedDetonators, [&](const auto& entry) {
                const auto& d = entry.second;
                return !seenDetonators.contains(entry.first) &&
                       Dist2D(snap.Player.GridPositionX, snap.Player.GridPositionY, d.gridX, d.gridY) < 180.f;
            });
            entityChanged |= removedDet != 0;
        }

        // Match to the closest current encounter. Never substitute the player
        // position for a missing detonator or reuse a previous area's origin.
        std::vector<PlacedBomb> detonators;
        detonators.reserve(m_cachedDetonators.size());
        for (const auto& [id, det] : m_cachedDetonators) detonators.push_back(det);
        std::sort(detonators.begin(), detonators.end(), [](const auto& a, const auto& b) {
            return a.entityId < b.entityId;
        });
        entityChanged |= !std::equal(detonators.begin(), detonators.end(),
            m_previousDetonators.begin(), m_previousDetonators.end(), [](const auto& a, const auto& b) {
                return a.entityId == b.entityId && a.gridX == b.gridX && a.gridY == b.gridY;
            });
        auto nearest = [&](float x, float y) -> const PlacedBomb* {
            const PlacedBomb* result = nullptr;
            float best = 1e9f;
            for (const auto& det : detonators) {
                const float d = Dist2D(x, y, det.gridX, det.gridY);
                if (d < best) { best = d; result = &det; }
            }
            return result;
        };
        const PlacedBomb* active = nullptr;
        if (!m_placedBombs.empty() && m_lastActiveDetId != 0 && !m_finishedDetonators.contains(m_lastActiveDetId)) {
            for (const auto& det : detonators) {
                if (det.entityId == m_lastActiveDetId) { active = &det; break; }
            }
        }
        if (!active) {
            active = snap.Player.IsValid
                ? nearest(snap.Player.GridPositionX, snap.Player.GridPositionY)
                : (detonators.empty() ? nullptr : &detonators.front());
        }
        const uint32_t activeDetId = active ? active->entityId : 0;
        const bool switched = activeDetId != m_lastActiveDetId;
        if (switched) m_placedBombs.clear();
        m_lastActiveDetId = activeDetId;
        m_detonatorFound = active != nullptr;
        if (active) {
            m_detX = active->gridX;
            m_detY = active->gridY;
            m_detZ = active->terrainZ;
        }

        // A spawned expedition monster or opened expedition chest confirms detonation.
        // Simply losing a charge can also mean Undo, so never latch on loss alone.
        if (active && !m_hasIndicator && !m_placedBombs.empty()) {
            for (const auto& object : detonationEvidence) {
                if (std::any_of(m_placedBombs.begin(), m_placedBombs.end(), [&](const auto& entry) {
                    const auto& pb = entry.second;
                    return !frameBombs.contains(entry.first) &&
                           Dist2D(object.gridX, object.gridY, pb.gridX, pb.gridY) <= m_lastPlan.effective.blastR;
                })) {
                    m_finishedDetonators.insert(activeDetId);
                    break;
                }
            }
        }
        for (const auto& [id, pb] : frameBombs) {
            if (active && (detonators.size() == 1 || nearest(pb.gridX, pb.gridY) == active))
                m_placedBombs[id] = pb;
        }

        // Prune undone bombs: if a previously seen bomb is within 180 grid units of the player
        // (inside the awake bubble) and is no longer in frameBombs, it was undone or removed.
        if (snap.Player.IsValid) {
            for (auto it = m_placedBombs.begin(); it != m_placedBombs.end(); ) {
                if (frameBombs.find(it->first) == frameBombs.end() &&
                    Dist2D(snap.Player.GridPositionX, snap.Player.GridPositionY,
                           it->second.gridX, it->second.gridY) < 180.0f) {
                    it = m_placedBombs.erase(it);
                } else {
                    ++it;
                }
            }
        }

        // Deduplicate live placed bombs
        std::vector<PlacedBomb> liveBombs;
        {
            std::vector<PlacedBomb> rawBombs;
            rawBombs.reserve(m_placedBombs.size());
            for (const auto& [id, pb] : m_placedBombs) rawBombs.push_back(pb);
            std::sort(rawBombs.begin(), rawBombs.end(),
                      [](const PlacedBomb& a, const PlacedBomb& b) { return a.entityId < b.entityId; });
            for (const auto& pb : rawBombs) {
                bool dup = false;
                for (const auto& ex : liveBombs) {
                    if (Dist2D(pb.gridX, pb.gridY, ex.gridX, ex.gridY) < 6.0f) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) liveBombs.push_back(pb);
            }
        }

        if (detonators.size() > 1) {
            std::erase_if(stations, [&](const PluginSDK::Runeshape& rs) {
                const auto it = m_cachedCoords.find(static_cast<uint32_t>(rs.entityId));
                return it != m_cachedCoords.end() && nearest(it->second.x, it->second.y) != active;
            });
        }
        std::sort(stations.begin(), stations.end(), [](const auto& a, const auto& b) { return a.entityId < b.entityId; });
        const bool stationsChanged = !std::equal(stations.begin(), stations.end(),
            m_lastRuneshapes.begin(), m_lastRuneshapes.end(), [](const auto& a, const auto& b) {
                return a.entityId == b.entityId && a.completed == b.completed && a.comboWeight == b.comboWeight &&
                       a.rewardCount == b.rewardCount && a.bestIndex == b.bestIndex && a.holeCount == b.holeCount &&
                       a.anchorName == b.anchorName && a.anchorRuneIdx == b.anchorRuneIdx &&
                       a.propagatingSlots == b.propagatingSlots && a.bestRunes == b.bestRunes;
            });
        const bool allDone = !stations.empty() &&
            std::all_of(stations.begin(), stations.end(), [](const auto& rs) { return rs.completed; });
        if (allDone && active) m_finishedDetonators.insert(activeDetId);
        const bool finished = allDone || m_finishedDetonators.contains(activeDetId);
        if (!active || finished) liveBombs.clear();
        if (finished) m_placedBombs.clear();
        const bool canPlan = active && !finished && snap.Player.IsValid;
        const bool bombsChanged = !std::equal(liveBombs.begin(), liveBombs.end(),
            m_lastPlan.placedBombs.begin(), m_lastPlan.placedBombs.end(), [](const auto& a, const auto& b) {
                return a.entityId == b.entityId && a.gridX == b.gridX && a.gridY == b.gridY;
            });
        const auto ninjaRevision = ninja.Revision();
        const auto hostRevision = ctx->Prices.GetRevision();
        // The host can resolve map modifiers after the first plan. Ranges depend
        // on them, so look again once a second.
        bool modsChanged = false;
        if (canPlan && settings.AutoApplyMapMods) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= m_nextModCheck) {
                m_nextModCheck = now + std::chrono::seconds(1);
                std::vector<std::pair<std::string, int>> mods;
                for (const auto& m : ctx->Game.GetAreaMods()) mods.emplace_back(m.statId, m.value);
                modsChanged = mods != m_areaModValues;
                m_areaModValues = std::move(mods);
            }
        }
        if (entityChanged || switched || forceRecompute || m_dirty || modsChanged || bombsChanged || stationsChanged ||
            canPlan != m_lastPlan.canPlan || finished != m_finished || diagnostics != m_diagnostics ||
            ninjaRevision != m_ninjaRevision || hostRevision != m_hostRevision ||
            walkGrid.data != m_gridData || m_bossFound != m_lastPlan.hasBoss) {
            m_previousDetonators = std::move(detonators);
            m_finished = finished;
            m_diagnostics = diagnostics;
            m_lastRuneshapes = std::move(stations);
            m_ninjaRevision = ninjaRevision;
            m_hostRevision = hostRevision;
            m_gridData = walkGrid.data;
            CancelRoute();
            RebuildPlan(snap, ctx, m_lastRuneshapes, liveBombs, ninja, settings, walkGrid, canPlan);
            RestoreAdvice();
            m_dirty = false;
            ++m_planVersion;
        }
        m_lastPlan.placedBombs   = std::move(liveBombs);
        m_lastPlan.hasIndicator  = m_hasIndicator;
        m_lastPlan.indicator     = m_indicator;
        m_lastPlan.indicatorFail = m_indicatorFail;
        return m_lastPlan;
    }

    const PlanResult& LastPlan() const { return m_lastPlan; }

    // Only the UI thread touches host services. At most one search runs and
    // one replacement waits, even while the user is moving sliders or undoing.
    void PollRoute() {
        if (m_search.valid()) {
            if (m_search.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            auto result = m_search.get();
            if (!m_cancel.stop_requested()) {
                result.hasIndicator = m_hasIndicator;
                result.indicator = m_indicator;
                result.indicatorFail = m_indicatorFail;
                m_lastPlan = std::move(result);
                RememberAdvice();
                ++m_planVersion;
            }
        }
        if (!m_nextSearch) return;
        auto job = std::move(*m_nextSearch);
        m_nextSearch.reset();
        m_cancel = std::stop_source{};
        m_search = std::async(std::launch::async,
            [plan = m_lastPlan, job = std::move(job), stop = m_cancel.get_token()]() mutable {
                BuildRouteInternal(plan, job.settings, job.view, stop);
                return std::move(plan);
            });
    }

    bool Searching() const { return m_nextSearch.has_value() || m_search.valid(); }

    void Shutdown() {
        ResetArea(0);
        if (m_search.valid()) m_search.wait();
        m_search = {};
    }

    ~ExpeditionAnalyzer() { Shutdown(); }

private:
    struct CachedCoord {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };

    uint64_t m_areaCounter = 0;
    bool     m_detonatorFound = false;
    bool     m_bossFound      = false;
    float    m_detX = 0.0f, m_detY = 0.0f, m_detZ = 0.0f;
    std::vector<PlacedBomb> m_previousDetonators;
    std::unordered_map<uint32_t, PlacedBomb> m_cachedDetonators;
    std::unordered_set<uint32_t> m_finishedDetonators;
    std::unordered_set<uint32_t> m_seenTargets;
    uint32_t m_lastActiveDetId = 0;

    std::unordered_map<uint32_t, TargetPoint> m_cachedTargets;
    std::unordered_map<uint32_t, CachedCoord> m_cachedCoords;
    std::unordered_map<uint32_t, DiagEntity>  m_diagEntities;
    std::unordered_map<uint32_t, std::string> m_animatedCache;
    std::unordered_map<uint32_t, PlacedBomb>  m_placedBombs;
    bool                                      m_hasIndicator  = false;
    PlacedBomb                                m_indicator{};
    bool                                      m_indicatorFail = false;

    std::vector<PluginSDK::Runeshape> m_lastRuneshapes;
    uint64_t m_ninjaRevision = 0, m_hostRevision = 0;
    bool m_finished = false;
    bool m_diagnostics = false;
    struct Advice {
        int recipe = -1; // PricedReward::sourceIndex
        int order = 0;
        bool finale = false;
        float rarityBonus = 0.0f;
    };
    std::unordered_map<uint64_t, Advice> m_advice;
    int m_adviceHoles = 0, m_adviceRunes = 0;
    std::chrono::steady_clock::time_point m_nextModCheck{};
    std::vector<std::pair<std::string, int>> m_areaModValues;
    bool       m_dirty = true;
    uint64_t   m_planVersion = 0;
    PlanResult m_lastPlan;

    struct SearchJob {
        PlannerSettings settings;
        WalkGridView view;
    };
    const uint8_t* m_gridData = nullptr;
    std::optional<SearchJob> m_nextSearch;
    std::stop_source m_cancel;
    std::future<PlanResult> m_search;

    void CancelRoute() {
        m_cancel.request_stop();
        m_nextSearch.reset();
    }

    static float WeightForKind(TargetKind k, const PlannerSettings& s) {
        switch (k) {
            case TargetKind::KaruiChest:        return s.WeightKaruiChest;
            case TargetKind::RareCurrencyChest: return s.WeightRareCurrency;
            case TargetKind::WaystoneChest:     return s.WeightWaystoneChest;
            case TargetKind::Strongbox:         return s.WeightStrongbox;
            case TargetKind::CurrencyChest:     return s.WeightCurrencyChest;
            case TargetKind::Relic:             return s.WeightRelic;
            case TargetKind::OtherTarget:       return s.WeightOther;
            case TargetKind::OtherChest:        return s.WeightOtherChest;
            default:                            return 0.0f;
        }
    }

    static EffectiveParams ComputeEffectiveParams(const PluginSDK::Context* ctx,
                                                  bool isGrand,
                                                  const PlannerSettings& s,
                                                  std::vector<AreaModInfo>& outMods) {
        EffectiveParams ep;
        ep.isGrand = isGrand;
        if (s.AutoCalcParams) {
            ep.maxCharges = isGrand ? 15 : 5;
            ep.maxStep    = 107.5f;
            ep.blastR     = 35.0f;
        } else {
            const ExpeditionModeProfile& prof = isGrand ? s.GrandProfile : s.NormalProfile;
            ep.maxCharges = std::clamp(prof.MaxCharges, 1, 25);
            ep.maxStep    = (std::max)(20.0f, prof.MaxStepDist);
            ep.blastR     = (std::max)(10.0f, prof.ExplosiveRadius);
        }

        outMods.clear();
        if (ctx) {
            for (const auto& m : ctx->Game.GetAreaMods()) {
                AreaModInfo am;
                am.statId = m.statId;
                am.value  = m.value;
                am.text   = m.text;
                outMods.push_back(am);
            }
        }
        if (s.AutoApplyMapMods) ApplyExpeditionMods(ep, outMods);
        return ep;
    }

    // Publish rewards.front() as the station's recommended recipe.
    static void ApplyFrontRecipe(RuneshapeInfo& info) {
        info.runeIds.clear();
        if (!info.rewards.empty()) {
            const auto& best = info.rewards.front();
            // The SDK exposes a full rune sequence only for its own choice.
            // Our price or stacking preset can recommend another recipe.
            if (best.sourceIndex == info.hostBestIndex) info.runeIds = info.hostRunes;
            info.bestDiv = best.totalDiv;
            info.bestChaos = best.totalChaos;
            info.bestName = best.name;
            info.bestCount = best.count;
            info.propagationCount = best.propagatingCount;
            info.propagatingRare = best.propagatingHasRare;
            info.opulence = HasOpulence(info.anchorName) || best.opulence;
            if (best.comboWeight != 0) info.comboWeight = best.comboWeight;
        }
        if (info.runeIds.empty() && info.anchorRuneIdx >= 0)
            info.runeIds.push_back(info.anchorRuneIdx);
    }

    // Runes are still being chosen after the chain is detonated, when no route is
    // searched any more. Keep the finale plan's advice so it does not vanish.
    void RememberAdvice() {
        if (!m_lastPlan.finaleMode) {
            m_advice.clear();
            return;
        }
        for (const auto& rs : m_lastPlan.runeshapes) {
            if (rs.order > 0 && !rs.rewards.empty())
                m_advice[rs.entityId] = {rs.rewards.front().sourceIndex, rs.order, rs.finale, rs.rarityBonus};
            else if (!rs.completed)
                m_advice.erase(rs.entityId); // the new route leaves it out
        }
        m_adviceHoles = m_lastPlan.finaleHoles;
        m_adviceRunes = m_lastPlan.inheritedRunes;
        RestoreAdvice(); // completed remnants are not part of the new search
    }

    void RestoreAdvice() {
        if (!m_lastPlan.finaleMode || m_advice.empty()) return;
        for (auto& rs : m_lastPlan.runeshapes) {
            const auto it = m_advice.find(rs.entityId);
            if (it == m_advice.end() || rs.order > 0 || rs.ignored) continue;
            const auto rw = std::find_if(rs.rewards.begin(), rs.rewards.end(),
                                         [&](const auto& r) { return r.sourceIndex == it->second.recipe; });
            if (rw == rs.rewards.end()) continue;
            std::rotate(rs.rewards.begin(), rw, rw + 1);
            ApplyFrontRecipe(rs);
            rs.order = it->second.order;
            rs.finale = it->second.finale;
            rs.rarityBonus = it->second.rarityBonus;
        }
        if (!m_lastPlan.finaleHoles) {
            m_lastPlan.finaleHoles = m_adviceHoles;
            m_lastPlan.inheritedRunes = m_adviceRunes;
        }
    }

    void RebuildPlan(const PluginSDK::Snapshot& snap,
                     const PluginSDK::Context* ctx,
                     const std::vector<PluginSDK::Runeshape>& rawRuneshapes,
                     const std::vector<PlacedBomb>& liveBombs,
                     const NinjaPricerClient& ninja,
                     const PlannerSettings& s,
                     const WalkGridView& walkGrid, bool canPlan) {
        PlanResult res;
        res.areaName      = snap.CurrentAreaName;
        res.areaCounter   = snap.AreaChangeCounter;
        res.hasDetonator  = m_detonatorFound;
        res.hasBoss       = m_bossFound;
        res.placedBombs   = liveBombs;
        res.canPlan = canPlan;
        res.finaleMode = s.ActivePreset == RoutePreset::RuneFinale;
        res.stacking = res.finaleMode || s.ActivePreset == RoutePreset::RuneStacking;
        res.hasExpedition = !m_finished && (m_detonatorFound || !rawRuneshapes.empty());
        // The player can still be choosing a recipe after placement ends.
        // Preserve prices for unclaimed stations without resuming routing.
        if (!res.hasExpedition && std::none_of(rawRuneshapes.begin(), rawRuneshapes.end(),
                                                [](const auto& rs) { return !rs.completed; })) {
            m_lastPlan = std::move(res);
            return;
        }

        const std::string areaLower = ToAsciiLower(snap.CurrentAreaName);
        const bool isGrand = (areaLower.find("logbook") != std::string::npos) ||
                             (areaLower.find("grand") != std::string::npos);
        res.effective = ComputeEffectiveParams(ctx, isGrand, s, res.areaMods);

        for (const auto& [id, de] : m_diagEntities) {
            res.diagEntities.push_back(de);
        }

        if (m_detonatorFound) {
            res.startX = m_detX;
            res.startY = m_detY;
            res.startZ = m_detZ;
        }

        // 1. Evaluate Runeshapes
        const float chaosPerDiv = ninja.ChaosPerDiv(ctx);
        for (const auto& rs : rawRuneshapes) {
            RuneshapeInfo info;
            info.entityId   = rs.entityId;
            info.color      = rs.color;
            info.anchorName = rs.anchorName;
            info.holeCount  = rs.holeCount;
            info.isUnique   = rs.isUnique;
            info.completed  = rs.completed;
            const auto ov = ManualOverrides.find(info.entityId);
            info.forced = ov != ManualOverrides.end() && ov->second > 0;
            info.ignored = ov != ManualOverrides.end() && ov->second < 0;
            for (const int slot : rs.propagatingSlots) {
                if (slot >= 0 && slot < 32) info.propagationMask |= 1u << slot;
            }

            auto cit = m_cachedCoords.find(static_cast<uint32_t>(rs.entityId));
            if (cit != m_cachedCoords.end()) {
                info.hasCoords = true;
                info.gridX     = cit->second.x;
                info.gridY     = cit->second.y;
                info.terrainZ  = cit->second.z;
            } else if (auto ent = ctx->Entities.FindById(static_cast<uint32_t>(rs.entityId))) {
                info.hasCoords = true;
                info.gridX     = ent->GridPositionX;
                info.gridY     = ent->GridPositionY;
                info.terrainZ  = ent->TerrainHeight;
            }
            if (info.hasCoords) {
                info.distFromStart = Dist2D(res.startX, res.startY, info.gridX, info.gridY);
            }

            const auto rawRewards = ctx->Runeshape.Rewards(rs.entityId);
            for (int idx = 0; idx < static_cast<int>(rawRewards.size()); ++idx) {
                const auto& rw = rawRewards[idx];
                PricedReward pr;
                pr.sourceIndex      = idx;
                pr.name             = rw.name;
                pr.count            = rw.count;
                pr.propagatingRunes = rw.propagatingRunes;
                pr.propagatingCount = rw.propagatingCount;
                pr.propagatingHasRare = rw.propagatingHasRare;
                pr.comboWeight = rw.comboWeight;
                pr.recipeSize = rw.recipeSize;
                pr.opulence = HasOpulence(rw.propagatingRunes);

                const auto lk = ninja.Lookup(rw.name, ctx);
                if (lk.found) {
                    pr.priced     = true;
                    pr.fromNinja  = lk.fromNinja;
                    pr.unitDiv    = lk.unitDiv;
                    pr.totalDiv   = lk.unitDiv * static_cast<float>(rw.count);
                    pr.totalChaos = (lk.unitChaos > 0.0f)
                        ? (lk.unitChaos * static_cast<float>(rw.count))
                        : (pr.totalDiv * chaosPerDiv);
                } else if (rw.priced && rw.totalChaos > 0.0f) {
                    pr.priced     = true;
                    pr.totalChaos = rw.totalChaos;
                    pr.totalDiv   = (chaosPerDiv > 0.0f) ? (rw.totalChaos / chaosPerDiv) : 0.0f;
                    pr.unitDiv    = (rw.count > 0) ? (pr.totalDiv / static_cast<float>(rw.count)) : 0.0f;
                }

                info.rewards.push_back(std::move(pr));
            }
            std::stable_sort(info.rewards.begin(), info.rewards.end(), [&](const auto& a, const auto& b) {
                return BetterRecipe(a, b, res.stacking);
            });
            info.opulence = HasOpulence(info.anchorName);
            info.comboWeight = rs.comboWeight;
            info.hostBestIndex = rs.bestIndex;
            info.hostRunes = rs.bestRunes;
            info.anchorRuneIdx = rs.anchorName.empty() ? -1 : rs.anchorRuneIdx;
            ApplyFrontRecipe(info);
            if (!info.propagationCount) info.propagationCount = std::popcount(info.propagationMask);
            info.tier = ClassifyTier(info.bestDiv, s);
            if (!info.completed && !info.ignored) {
                info.isValuable = info.forced || res.stacking || info.bestDiv >= s.MinTargetRuneshapeDiv;
            }

            res.runeshapes.push_back(std::move(info));
        }

        std::sort(res.runeshapes.begin(), res.runeshapes.end(), [&](const RuneshapeInfo& a, const RuneshapeInfo& b) {
            if (a.completed != b.completed) return !a.completed;
            if (a.ignored != b.ignored) return !a.ignored;
            if (a.forced != b.forced) return a.forced;
            if (res.stacking) {
                if (a.opulence != b.opulence) return a.opulence;
                if (a.propagationCount != b.propagationCount) return a.propagationCount > b.propagationCount;
                if (a.comboWeight != b.comboWeight) return a.comboWeight > b.comboWeight;
                if (a.propagatingRare != b.propagatingRare) return a.propagatingRare;
                if (a.holeCount != b.holeCount) return a.holeCount < b.holeCount;
            }
            if (a.bestDiv != b.bestDiv) return a.bestDiv > b.bestDiv;
            if (a.bestChaos != b.bestChaos) return a.bestChaos > b.bestChaos;
            return a.distFromStart < b.distFromStart;
        });

        if (!res.hasExpedition) {
            m_lastPlan = std::move(res);
            return;
        }

        // 2. Collect targets
        for (const auto& [id, tp] : m_cachedTargets) {
            if (tp.opened) continue;
            if (m_previousDetonators.size() > 1) {
                const float distance = Dist2D(tp.gridX, tp.gridY, res.startX, res.startY);
                if (std::any_of(m_previousDetonators.begin(), m_previousDetonators.end(), [&](const auto& det) {
                    return Dist2D(tp.gridX, tp.gridY, det.gridX, det.gridY) < distance;
                })) continue;
            }
            TargetPoint copy = tp;
            copy.weight = WeightForKind(copy.kind, s);
            switch (copy.kind) {
                case TargetKind::KaruiChest:        ++res.totalKarui; break;
                case TargetKind::RareCurrencyChest: ++res.totalRareCurr; break;
                case TargetKind::WaystoneChest:     ++res.totalWaystones; break;
                case TargetKind::Strongbox:         ++res.totalStrongbox; break;
                case TargetKind::CurrencyChest:     ++res.totalCurrChests; break;
                case TargetKind::Relic:             ++res.totalRelics; break;
                case TargetKind::OtherTarget:       ++res.totalOther; break;
                case TargetKind::OtherChest:        ++res.totalOtherChests; break;
                default: break;
            }
            if (!res.stacking) res.targets.push_back(std::move(copy));
        }

        if (canPlan && (!res.targets.empty() || !res.runeshapes.empty())) {
            m_nextSearch = SearchJob{s, walkGrid.Owned()};
        }

        m_lastPlan = std::move(res);
    }

    struct WeightedObj {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float weight = 0.0f;
        int   runeshapeIdx = -1;
        int   targetIdx    = -1;
    };

    struct Candidate {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };

    // Which recipe should each visited remnant use so the chain carries the
    // most different runes? A repeated rune adds nothing, so taking every
    // station's individual best is wrong: this is an assignment problem.
    // Each mask keeps a small frontier of (rune set, bonus) and is memoized.
    class RuneAssigner {
    public:
        static constexpr double kRemnant = 1e6;

        struct Entry {
            uint64_t runes = 0;
            double   bonus = 0.0;
            std::vector<std::pair<int, int>> picks; // object index, reward index
        };

        RuneAssigner(const PlanResult& res, const std::vector<WeightedObj>& objs) : m_options(objs.size()) {
            for (size_t k = 0; k < objs.size(); ++k) {
                const auto& rs = res.runeshapes[objs[k].runeshapeIdx];
                const double base = kRemnant + (rs.forced ? 1e9 : 0.0);
                auto& options = m_options[k];
                for (int r = 0; r < static_cast<int>(rs.rewards.size()); ++r) {
                    const auto& rw = rs.rewards[r];
                    const uint64_t runes = res.effective.runesPass ? Parse(rw.propagatingRunes) : 0;
                    const double bonus = base + 100.0 * std::clamp(rw.recipeSize, 0, 10) + (rw.propagatingHasRare ? 20.0f : 0.0f) +
                        0.05f * static_cast<float>(std::clamp(rw.comboWeight, 0, 200)) +
                        std::clamp(rw.totalDiv, 0.0f, 1.0f);
                    auto same = std::find_if(options.begin(), options.end(),
                                             [&](const auto& o) { return o.runes == runes; });
                    if (same == options.end()) options.push_back({runes, bonus, r});
                    else if (bonus > same->bonus) *same = {runes, bonus, r};
                }
                // Known to propagate, but the host has not resolved the rune.
                if (options.empty()) options.push_back({0, base + (res.effective.runesPass && rs.propagationCount > 0 ? 0.5 * kRemnant : 0.0), -1});
            }
            m_memo[0] = {Entry{}};
        }

        double Score(uint64_t mask) { return Value(Frontier(mask).front()); }
        const Entry& Best(uint64_t mask) { return Frontier(mask).front(); }

    private:
        struct Option { uint64_t runes; double bonus; int reward; };

        // One more remnant (rarity and rare modifiers for everything after it)
        // and one more different rune count the same and come first. Tiers then
        // decide which runes: one S+ outweighs every S, one S every A, and one A
        // outweighs recipe length, visiting order, rarity and user weights.
        double Value(const Entry& e) const {
            return 1e6 * std::popcount(e.runes) + ((e.runes & Mask(RuneTier::SPlus)) ? 4e5 : 0.0) +
                   1.2e5 * std::popcount(e.runes & Mask(RuneTier::S)) +
                   3e4 * std::popcount(e.runes & Mask(RuneTier::A)) + e.bonus;
        }
        uint64_t Mask(RuneTier tier) const { return m_tiers[static_cast<int>(tier)]; }

        uint64_t Parse(std::string_view names) {
            uint64_t bits = 0;
            while (!names.empty()) {
                const size_t comma = names.find(',');
                auto name = ToAsciiLower(names.substr(0, comma));
                names = comma == std::string_view::npos ? std::string_view{} : names.substr(comma + 1);
                name.erase(0, name.find_first_not_of(' '));
                if (const auto end = name.find_last_not_of(' '); end != std::string::npos) name.erase(end + 1);
                if (name.empty()) continue;
                const auto [it, added] = m_ids.try_emplace(name, static_cast<int>(m_ids.size()));
                if (it->second >= 64) continue;
                const uint64_t bit = uint64_t{1} << it->second;
                if (added) m_tiers[static_cast<int>(ClassifyRune(name))] |= bit;
                bits |= bit;
            }
            return bits;
        }

        const std::vector<Entry>& Frontier(uint64_t mask) {
            if (const auto it = m_memo.find(mask); it != m_memo.end()) return it->second;
            const int k = std::countr_zero(mask);
            const auto& base = Frontier(mask & (mask - 1));
            std::unordered_map<uint64_t, Entry> merged;
            for (const auto& entry : base) {
                for (const auto& option : m_options[k]) {
                    const uint64_t runes = entry.runes | option.runes;
                    const double bonus = entry.bonus + option.bonus;
                    const auto it = merged.find(runes);
                    if (it != merged.end() && it->second.bonus >= bonus) continue;
                    Entry next{runes, bonus, entry.picks};
                    next.picks.push_back({k, option.reward});
                    merged[runes] = std::move(next);
                }
            }
            std::vector<Entry> result;
            result.reserve(merged.size());
            for (auto& [runes, entry] : merged) result.push_back(std::move(entry));
            std::sort(result.begin(), result.end(), [&](const auto& a, const auto& b) {
                const double va = Value(a), vb = Value(b);
                return va != vb ? va > vb : a.runes < b.runes;
            });
            if (result.size() > 48) result.resize(48);
            return m_memo.emplace(mask, std::move(result)).first->second;
        }

        std::vector<std::vector<Option>> m_options;
        std::unordered_map<std::string, int> m_ids;
        std::unordered_map<uint64_t, std::vector<Entry>> m_memo;
        uint64_t m_tiers[4] = {};
    };

    // RuneFinale preset. A remnant passes its rune only to later charges, so the
    // remnant with the most slots (the most waves) must be the last one hit.
    // Every completed remnant also makes the later ones richer, so among equal
    // chains the small remnants go first and the large ones late.
    // Search over whole chains: no charge but the last may touch the finale, and
    // every partial chain must keep enough charges to get there.
    template <class Navigate>
    static std::vector<Candidate> BuildFinaleChain(PlanResult& res, const std::vector<WeightedObj>& objs,
                                                   const std::vector<Candidate>& candidates,
                                                   const std::vector<bool>& placed, Candidate start, int budget,
                                                   float maxStep, float blastR, const WalkGridView& walkGrid,
                                                   const Navigate& navigate, std::stop_token stop) {
        const int count = static_cast<int>((std::min)(objs.size(), size_t{64}));
        const auto holes = [&](int k) { return res.runeshapes[objs[k].runeshapeIdx].holeCount; };
        const auto bit = [](int k) { return uint64_t{1} << k; };
        const auto stepsTo = [&](float x, float y, int k) {
            const float d = Dist2D(x, y, objs[k].x, objs[k].y);
            return d <= blastR ? 0 : static_cast<int>(std::ceil((d - blastR) / maxStep));
        };
        const auto hitMask = [&](float x, float y) {
            uint64_t hits = 0;
            for (int k = 0; k < count; ++k)
                if (Dist2D(x, y, objs[k].x, objs[k].y) <= blastR) hits |= bit(k);
            return hits;
        };

        RuneAssigner assigner(res, objs);
        uint64_t placedMask = 0;
        int placedFinale = -1;
        for (int k = 0; k < count; ++k) {
            if (!placed[k]) continue;
            placedMask |= bit(k);
            if (placedFinale < 0 || holes(k) > holes(placedFinale)) placedFinale = k;
        }

        const int alreadyDone = static_cast<int>(std::count_if(res.runeshapes.begin(), res.runeshapes.end(),
                                                               [](const auto& rs) { return rs.completed; }));
        // Slots (waves) of the remnants hit now, scaled by how many came before.
        // One blast sets off its remnants together: they do not enrich each other.
        const double growth = res.effective.rarityPerRemnant > 0.0f ? res.effective.rarityPerRemnant / 100.0 : 0.5;
        const auto lootOf = [&](uint64_t before, uint64_t hits) {
            int slots = 0;
            for (uint64_t fresh = hits & ~before; fresh; fresh &= fresh - 1) slots += holes(std::countr_zero(fresh));
            return slots * (1.0 + growth * (std::popcount(before) + alreadyDone));
        };
        constexpr double kOrder = 8.0;

        // Once the largest remnant is under a charge, smaller ones must not follow it.
        std::vector<int> finales;
        for (int k = 0; k < count; ++k)
            if (!placed[k] && (placedFinale < 0 || holes(k) >= holes(placedFinale)) &&
                stepsTo(start.x, start.y, k) <= budget) finales.push_back(k);
        std::stable_sort(finales.begin(), finales.end(), [&](int a, int b) { return holes(a) > holes(b); });

        struct Node { Candidate at; int parent; };
        struct State { Candidate at; uint64_t mask; int node; double rank; float goalDist; double loot; };
        struct Result { int finale = -1; uint64_t mask = 0; double score = -1.0; std::vector<Candidate> steps; } best;
        constexpr size_t kBeam = 1000, kDirect = 80;

        std::vector<std::vector<Candidate>> covering(count);
        std::vector<uint64_t> candidateHits;
        candidateHits.reserve(candidates.size());
        for (const auto& c : candidates) {
            candidateHits.push_back(hitMask(c.x, c.y));
            for (int k = 0; k < count; ++k) if (candidateHits.back() & bit(k)) covering[k].push_back(c);
        }
        // Prefer a last charge that also catches other remnants. This matters
        // with a large blast, above all when there is only one charge.
        for (auto& options : covering)
            std::stable_sort(options.begin(), options.end(), [&](const auto& a, const auto& b) {
                return std::popcount(hitMask(a.x, a.y)) > std::popcount(hitMask(b.x, b.y));
            });

        for (const int goal : finales) {
            // Fall back to fewer slots only when no larger remnant can be reached.
            if (best.finale >= 0 && holes(goal) < holes(best.finale)) break;
            std::vector<Node> nodes;
            std::vector<State> beam{{start, placedMask, -1, 0.0, 0.0f, 0.0}};

            for (int depth = 0; depth < budget && !beam.empty(); ++depth) {
                const int left = budget - depth - 1;
                std::vector<State> next;
                std::unordered_map<uint64_t, std::unordered_map<uint64_t, size_t>> seen;

                for (const auto& st : beam) {
                    if (stop.stop_requested()) return {};
                    const auto reachable = [&](const Candidate& c) {
                        const float d = Dist2D(st.at.x, st.at.y, c.x, c.y);
                        return d >= 4.0f && d <= maxStep;
                    };
                    const auto finish = [&](const Candidate& c) {
                        const double score = assigner.Score(st.mask) + kOrder * (st.loot + lootOf(st.mask, hitMask(c.x, c.y)));
                        const size_t length = static_cast<size_t>(depth) + 1;
                        if (score < best.score || (score == best.score && length >= best.steps.size())) return;
                        best = {goal, st.mask, score, {c}};
                        for (int n = st.node; n >= 0; n = nodes[n].parent) best.steps.push_back(nodes[n].at);
                        std::reverse(best.steps.begin(), best.steps.end());
                    };
                    const auto extend = [&](const Candidate& c, uint64_t hits) {
                        if ((hits & bit(goal)) || stepsTo(c.x, c.y, goal) > left) return;
                        const uint64_t mask = st.mask | hits;
                        const uint64_t cell = (static_cast<uint64_t>(static_cast<uint32_t>(std::lround(c.x / 8.0f))) << 32) |
                                              static_cast<uint32_t>(std::lround(c.y / 8.0f));
                        // Same remnants, same place: keep whichever order pays more.
                        const double loot = st.loot + lootOf(st.mask, hits);
                        const auto [slot, fresh] = seen[mask].try_emplace(cell, next.size());
                        if (!fresh && next[slot->second].loot >= loot) return;
                        // Rank by what is carried now plus the best next pickup
                        // that still leaves enough charges for the finale.
                        const double carried = assigner.Score(mask);
                        double promise = 0.0;
                        for (int k = 0; k < count; ++k) {
                            if (k == goal || (mask & bit(k))) continue;
                            const int cost = (std::max)(1, stepsTo(c.x, c.y, k));
                            const float onward = Dist2D(objs[k].x, objs[k].y, objs[goal].x, objs[goal].y) - 2.0f * blastR;
                            if (cost + (std::max)(1, static_cast<int>(std::ceil(onward / maxStep))) > left) continue;
                            promise = (std::max)(promise, (assigner.Score(mask | bit(k)) - carried) / cost);
                        }
                        const float goalDist = Dist2D(c.x, c.y, objs[goal].x, objs[goal].y);
                        nodes.push_back({c, st.node});
                        const State state{c, mask, static_cast<int>(nodes.size()) - 1,
                                          carried + kOrder * loot + 0.5 * promise - goalDist, goalDist, loot};
                        if (fresh) next.push_back(state);
                        else next[slot->second] = state;
                    };

                    if (stepsTo(st.at.x, st.at.y, goal) <= 1) {
                        for (const auto& c : covering[goal]) {
                            if (!reachable(c) || !walkGrid.HasClearPath(st.at.x, st.at.y, c.x, c.y)) continue;
                            finish(c);
                            break;
                        }
                    }
                    if (left == 0) continue;
                    for (size_t i = 0; i < candidates.size(); ++i) {
                        const auto& c = candidates[i];
                        if (!(candidateHits[i] & ~st.mask) || (candidateHits[i] & bit(goal)) || !reachable(c)) continue;
                        if (stepsTo(c.x, c.y, goal) > left || !walkGrid.HasClearPath(st.at.x, st.at.y, c.x, c.y)) continue;
                        extend(c, candidateHits[i]);
                    }
                    for (int k = 0; k < count; ++k) {
                        if ((st.mask & bit(k)) || stepsTo(st.at.x, st.at.y, k) > left + 1) continue;
                        Candidate c;
                        if (!navigate(st.at.x, st.at.y, st.at.z, objs[k].x, objs[k].y, objs[k].z, maxStep, c.x, c.y, c.z))
                            continue;
                        const uint64_t hits = hitMask(c.x, c.y);
                        if (k == goal && (hits & bit(goal))) finish(c);
                        else extend(c, hits);
                    }
                }

                // Keep the richest chains, plus some that simply head for the
                // finale so terrain cannot leave every survivor stranded.
                if (next.size() > kBeam + kDirect) {
                    std::partial_sort(next.begin(), next.begin() + kBeam, next.end(),
                                      [](const auto& a, const auto& b) { return a.rank > b.rank; });
                    std::partial_sort(next.begin() + kBeam, next.begin() + kBeam + kDirect, next.end(),
                                      [](const auto& a, const auto& b) { return a.goalDist < b.goalDist; });
                    next.resize(kBeam + kDirect);
                }
                beam = std::move(next);
            }
        }

        const int finale = best.finale >= 0 ? best.finale : placedFinale;
        if (finale < 0) return {};
        const uint64_t carriers = (best.finale >= 0 ? best.mask : placedMask) & ~bit(finale);
        const auto& chosen = assigner.Best(carriers);
        for (const auto& [k, reward] : chosen.picks) {
            auto& rs = res.runeshapes[objs[k].runeshapeIdx];
            if (reward < 0) continue;
            std::rotate(rs.rewards.begin(), rs.rewards.begin() + reward, rs.rewards.begin() + reward + 1);
            ApplyFrontRecipe(rs);
        }
        auto& last = res.runeshapes[objs[finale].runeshapeIdx];
        last.finale = true;
        // Nothing follows the finale: take its longest recipe, then the most valuable one.
        std::stable_sort(last.rewards.begin(), last.rewards.end(), [](const auto& a, const auto& b) {
            if (a.recipeSize != b.recipeSize) return a.recipeSize > b.recipeSize;
            if (a.totalDiv != b.totalDiv) return a.totalDiv > b.totalDiv;
            return a.comboWeight > b.comboWeight;
        });
        ApplyFrontRecipe(last);
        // Number the remnants in the order the chain sets them off.
        int done = alreadyDone, position = alreadyDone;
        const auto number = [&](float x, float y) {
            int hit = 0;
            for (uint64_t hits = hitMask(x, y); hits; hits &= hits - 1) {
                auto& rs = res.runeshapes[objs[std::countr_zero(hits)].runeshapeIdx];
                if (rs.order) continue;
                rs.order = ++position;
                rs.rarityBonus = res.effective.rarityPerRemnant * done;
                ++hit;
            }
            done += hit;
        };
        for (const auto& pb : res.placedBombs) number(pb.gridX, pb.gridY);
        for (const auto& step : best.steps) number(step.x, step.y);
        res.finaleHoles = last.holeCount;
        res.inheritedRunes = std::popcount(chosen.runes);
        res.totalRouteDiv = 0.0f;
        for (const auto& rs : res.runeshapes) if (rs.inRoute) res.totalRouteDiv += rs.bestDiv;
        return best.steps;
    }

    static void BuildRouteInternal(PlanResult& res, const PlannerSettings& s, const WalkGridView& walkGrid,
                                   std::stop_token stop) {
        const int maxCharges = res.effective.maxCharges;
        const float maxStep  = res.effective.maxStep;
        const float blastR   = res.effective.blastR;
        const float maxTotalReach = static_cast<float>(maxCharges) * maxStep + blastR;

        std::vector<WeightedObj> objs;
        std::vector<int> valuableRsIndices;

        // MinMapWorthDiv is a map verdict, not a second station threshold.
        // Price presets never use sockets to override a reward or a manual Skip.
        const bool onlyStations = res.stacking || s.ActivePreset == RoutePreset::RuneshapeOnly;
        for (int i = 0; i < static_cast<int>(res.runeshapes.size()); ++i) {
            const auto& rs = res.runeshapes[i];
            if (!rs.hasCoords || rs.completed || rs.ignored || (!onlyStations && !rs.isValuable)) continue;
            if (rs.distFromStart > maxTotalReach) continue;
            WeightedObj wo;
            wo.x = rs.gridX;
            wo.y = rs.gridY;
            wo.z = rs.terrainZ;
            wo.weight = res.stacking
                ? 100.f + 40.f * rs.propagationCount + (rs.opulence ? 200.f : 0.f) + (rs.propagatingRare ? 20.f : 0.f)
                : (std::max)(1.f, rs.bestDiv * s.RuneshapeDivWeight);
            wo.runeshapeIdx = i;
            valuableRsIndices.push_back(static_cast<int>(objs.size()));
            objs.push_back(wo);
        }
        res.targetingRuneshape = !valuableRsIndices.empty();

        if (!onlyStations) {
            for (int i = 0; i < static_cast<int>(res.targets.size()); ++i) {
                const auto& t = res.targets[i];
                if (t.weight <= 0.0f) continue;
                if (Dist2D(res.startX, res.startY, t.gridX, t.gridY) > maxTotalReach) continue;
                if (s.ActivePreset == RoutePreset::RuneshapeCurrencyWaystone) {
                    if (t.kind != TargetKind::KaruiChest &&
                        t.kind != TargetKind::RareCurrencyChest &&
                        t.kind != TargetKind::CurrencyChest &&
                        t.kind != TargetKind::WaystoneChest) {
                        continue;
                    }
                }
                WeightedObj wo;
                wo.x = t.gridX;
                wo.y = t.gridY;
                wo.z = t.terrainZ;
                wo.weight = t.weight;
                wo.targetIdx = i;
                objs.push_back(wo);
            }
        }

        if (objs.empty()) return;

        auto recordHit = [&](size_t k) {
            if (objs[k].runeshapeIdx >= 0) {
                auto& rs = res.runeshapes[objs[k].runeshapeIdx];
                rs.inRoute = true;
                res.totalRouteDiv += rs.bestDiv;
            } else if (objs[k].targetIdx >= 0) {
                auto& tp = res.targets[objs[k].targetIdx];
                tp.inRoute = true;
                switch (tp.kind) {
                    case TargetKind::KaruiChest:        ++res.coveredKarui; break;
                    case TargetKind::RareCurrencyChest: ++res.coveredRareCurr; break;
                    case TargetKind::WaystoneChest:     ++res.coveredWaystones; break;
                    case TargetKind::Strongbox:         ++res.coveredStrongbox; break;
                    case TargetKind::CurrencyChest:     ++res.coveredCurrChests; break;
                    case TargetKind::Relic:             ++res.coveredRelics; break;
                    case TargetKind::OtherTarget:       ++res.coveredOther; break;
                    case TargetKind::OtherChest:        ++res.coveredOtherChests; break;
                    default: break;
                }
            }
        };

        // Build rich candidate circle centers:
        // 1) Each object's center
        // 2) Pair midpoints within 2*blastR
        // 3) Triple centroids within 2*blastR
        // 4) 8-way offset ring around high-value objects (0.65 * blastR) to catch off-center clusters
        std::vector<Candidate> candidates;
        const size_t nObj = objs.size();
        candidates.reserve(nObj * 6);

        for (const auto& o : objs) {
            candidates.push_back({ o.x, o.y, o.z });
        }
        for (size_t i = 0; i < nObj; ++i) {
            if (stop.stop_requested()) return;
            for (size_t j = i + 1; j < nObj; ++j) {
                const float dij = Dist2D(objs[i].x, objs[i].y, objs[j].x, objs[j].y);
                if (dij > 1.0f && dij <= blastR * 1.96f) {
                    const float mx = 0.5f * (objs[i].x + objs[j].x);
                    const float my = 0.5f * (objs[i].y + objs[j].y);
                    const float mz = 0.5f * (objs[i].z + objs[j].z);
                    candidates.push_back({ mx, my, mz });

                    // Edge-intersection points of the two blast circles (covers both objects at maximum reach)
                    const float halfD = 0.5f * dij;
                    const float maxR  = blastR * 0.96f;
                    if (maxR > halfD + 1.0f) {
                        const float h = std::sqrt(maxR * maxR - halfD * halfD);
                        const float nx = -(objs[j].y - objs[i].y) / dij;
                        const float ny =  (objs[j].x - objs[i].x) / dij;
                        candidates.push_back({ mx + nx * h, my + ny * h, mz });
                        candidates.push_back({ mx - nx * h, my - ny * h, mz });
                    }

                    // On dense maps pair intersections already supply cluster
                    // centers. Bound the cubic centroid pass.
                    for (size_t k = j + 1; nObj <= 48 && k < nObj; ++k) {
                        if (Dist2D(objs[i].x, objs[i].y, objs[k].x, objs[k].y) <= blastR * 2.0f &&
                            Dist2D(objs[j].x, objs[j].y, objs[k].x, objs[k].y) <= blastR * 2.0f) {
                            candidates.push_back({
                                (objs[i].x + objs[j].x + objs[k].x) / 3.0f,
                                (objs[i].y + objs[j].y + objs[k].y) / 3.0f,
                                (objs[i].z + objs[j].z + objs[k].z) / 3.0f
                            });
                        }
                    }
                }
            }
        }
        // Edge-clipping ring (0.88 * blastR) + mid ring (0.55 * blastR) around every weighted object
        for (const auto& o : objs) {
            if (o.weight < 30.0f && o.runeshapeIdx < 0) continue;
            for (const float scale : { 0.55f, 0.88f }) {
                const float off = blastR * scale;
                for (int d = 0; d < 8; ++d) {
                    const float ang = (6.2831853f * static_cast<float>(d)) / 8.0f;
                    candidates.push_back({ o.x + std::cos(ang) * off, o.y + std::sin(ang) * off, o.z });
                }
            }
        }

        auto clearOfPillars = [&](float x, float y) {
            if (Dist2D(x, y, res.startX, res.startY) < 6.f) return false;
            return std::none_of(res.runeshapes.begin(), res.runeshapes.end(), [&](const auto& rs) {
                return rs.hasCoords && Dist2D(x, y, rs.gridX, rs.gridY) < 5.f;
            });
        };

        // Deduplicate candidates, snap to safe walkable cells (3-cell clearance),
        // and avoid placing directly on top of Detonator / Runeshape pillars.
        std::vector<Candidate> uniqueCands;
        uniqueCands.reserve(candidates.size());
        for (auto c : candidates) {
            if (stop.stop_requested()) return;
            if (!walkGrid.SnapWalkable(c.x, c.y, 12)) continue;
            if (res.hasDetonator && Dist2D(c.x, c.y, res.startX, res.startY) < 6.0f) continue;
            bool tooCloseToPillar = false;
            for (const auto& rs : res.runeshapes) {
                if (rs.hasCoords && Dist2D(c.x, c.y, rs.gridX, rs.gridY) < 5.0f) {
                    // Nudge 7 units away toward start so it still covers rs within blastR
                    const float d = Dist2D(res.startX, res.startY, rs.gridX, rs.gridY);
                    if (d > 1.0f) {
                        c.x = rs.gridX + (res.startX - rs.gridX) * (7.0f / d);
                        c.y = rs.gridY + (res.startY - rs.gridY) * (7.0f / d);
                        if (!walkGrid.SnapWalkable(c.x, c.y, 8)) tooCloseToPillar = true;
                    } else {
                        tooCloseToPillar = true;
                    }
                    break;
                }
            }
            if (tooCloseToPillar || !clearOfPillars(c.x, c.y)) continue;
            bool dup = false;
            for (const auto& u : uniqueCands) {
                if (Dist2D(c.x, c.y, u.x, u.y) < 4.0f) {
                    dup = true;
                    break;
                }
            }
            if (!dup) uniqueCands.push_back(c);
        }
        candidates = std::move(uniqueCands);

        std::vector<bool> covered(nObj, false);
        struct RawStep {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            std::string note;
        };
        std::vector<RawStep> rawSteps;

        // Dynamic re-routing: start remaining chain from the last manually placed bomb,
        // and mark everything already within blastR of any placed bomb as already covered!
        const int alreadyPlaced = static_cast<int>(res.placedBombs.size());
        const int remainingCharges = (std::max)(0, maxCharges - alreadyPlaced);

        float curX = res.startX;
        float curY = res.startY;
        float curZ = res.startZ;
        if (!res.placedBombs.empty()) {
            const auto& lastBomb = res.placedBombs.back();
            curX = lastBomb.gridX;
            curY = lastBomb.gridY;
            curZ = lastBomb.terrainZ;
            for (const auto& pb : res.placedBombs) {
                for (size_t k = 0; k < nObj; ++k) {
                    if (!covered[k] && Dist2D(pb.gridX, pb.gridY, objs[k].x, objs[k].y) <= blastR) {
                        covered[k] = true;
                        recordHit(k);
                        res.totalRouteScore += objs[k].weight;
                    }
                }
            }
        }

        const float chainStartX = curX;
        const float chainStartY = curY;

        if (remainingCharges <= 0 && !res.finaleMode) return;
        // The beam mutates covered while solving mandatory goals. Replay the
        // final path from actual placements only, or Phase 1 disappears from
        // the route badges, node counts, prices and score.
        const auto placedCoverage = covered;

        // Try direct step or angled detour steps around obstacles toward (gx, gy)
        auto findNavigableStepToward = [&](float sx, float sy, float sz,
                                           float gx, float gy, float gz,
                                           float maxLen,
                                           float& outX, float& outY, float& outZ) -> bool {
            const float dGoal = Dist2D(sx, sy, gx, gy);
            if (dGoal < 1.0f) return false;
            const float baseAng = std::atan2(gy - sy, gx - sx);
            static constexpr float kAngOffsets[] = { 0.0f, 0.45f, -0.45f, 0.90f, -0.90f, 1.35f, -1.35f };
            static constexpr float kLenScales[]  = { 0.995f, 0.78f };

            for (float scale : kLenScales) {
                const float stepLen = (std::min)(dGoal, maxLen * scale);
                for (float da : kAngOffsets) {
                    const float ang = baseAng + da;
                    float nx = sx + std::cos(ang) * stepLen;
                    float ny = sy + std::sin(ang) * stepLen;
                    if (!walkGrid.SnapWalkable(nx, ny, 8)) continue;
                    if (Dist2D(sx, sy, nx, ny) > maxLen || !clearOfPillars(nx, ny)) continue;
                    if (!walkGrid.HasClearPath(sx, sy, nx, ny)) continue;
                    outX = nx;
                    outY = ny;
                    outZ = sz + (gz - sz) * (stepLen / dGoal);
                    return true;
                }
            }
            return false;
        };

        auto minStepsToCover = [&](float px, float py, float gx, float gy) -> int {
            const float d = Dist2D(px, py, gx, gy);
            if (d <= blastR) return 0;
            const float reachDist = d - blastR;
            return static_cast<int>(std::ceil(reachDist / maxStep));
        };

        if (res.finaleMode) {
            const auto chain = BuildFinaleChain(res, objs, candidates, placedCoverage, {curX, curY, curZ},
                                                remainingCharges, maxStep, blastR, walkGrid,
                                                findNavigableStepToward, stop);
            for (size_t i = 0; i < chain.size(); ++i)
                rawSteps.push_back({chain[i].x, chain[i].y, chain[i].z, i + 1 == chain.size() ? "Finale" : "Stack"});
        }

        struct BeamState {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            float score = 0.0f;
            float heuristic = 0.0f;
            std::vector<bool> covered;
            std::vector<Candidate> steps;
        };

        // Phase 1: approach the priority station first. In stacking mode,
        // re-rank after each actual hit, including incidental hits and Undo.
        // Prefer fresh propagating slots and leave large receivers for later.
        for (size_t next = 0; !res.finaleMode && next < valuableRsIndices.size(); ++next) {
            if (res.stacking) {
                uint32_t occupied = 0;
                for (int k : valuableRsIndices) {
                    if (covered[k]) occupied |= res.runeshapes[objs[k].runeshapeIdx].propagationMask;
                }
                auto rank = [&](int k) {
                    const auto& rs = res.runeshapes[objs[k].runeshapeIdx];
                    const int fresh = rs.propagationMask ? std::popcount(rs.propagationMask & ~occupied)
                                                         : rs.propagationCount;
                    const float distance = Dist2D(curX, curY, rs.gridX, rs.gridY);
                    const int cost = (std::max)(1, minStepsToCover(curX, curY, rs.gridX, rs.gridY));
                    return std::tuple{!covered[k], rs.forced, rs.opulence && (fresh || !rs.propagationMask),
                                      fresh > 0, static_cast<float>(fresh) / cost, rs.comboWeight,
                                      rs.propagatingRare, -cost, -rs.holeCount, -distance};
                };
                auto first = valuableRsIndices.begin() + next;
                auto best = std::max_element(first, valuableRsIndices.end(), [&](int a, int b) {
                    return rank(a) < rank(b);
                });
                std::iter_swap(first, best);
            }
            const int rsObjIdx = valuableRsIndices[next];
            if (covered[rsObjIdx]) continue;
            const int remBudget = remainingCharges - static_cast<int>(rawSteps.size());
            if (remBudget <= 0) break;

            const auto& goal = objs[rsObjIdx];
            if (minStepsToCover(curX, curY, goal.x, goal.y) > remBudget) continue;

            const bool leadWithOpulence = res.stacking && res.runeshapes[goal.runeshapeIdx].opulence;
            constexpr size_t kGoalBeam = 32;
            std::vector<BeamState> beam(1);
            beam[0].x = curX;
            beam[0].y = curY;
            beam[0].z = curZ;
            beam[0].covered = covered;

            std::vector<BeamState> finished;

            for (int depth = 0; depth < remBudget; ++depth) {
                const int leftAfterThis = remBudget - depth - 1;
                std::vector<BeamState> nextBeam;
                nextBeam.reserve(beam.size() * 16);

                for (const auto& st : beam) {
                    if (stop.stop_requested()) return;
                    if (st.covered[rsObjIdx]) {
                        finished.push_back(st);
                        continue;
                    }
                    for (const auto& c : candidates) {
                        const float dStep = Dist2D(st.x, st.y, c.x, c.y);
                        if (dStep < 4.0f || dStep > maxStep) continue;
                        if (minStepsToCover(c.x, c.y, goal.x, goal.y) > leftAfterThis) continue;
                        if (!walkGrid.HasClearPath(st.x, st.y, c.x, c.y)) continue;

                        BeamState nxt = st;
                        nxt.x = c.x;
                        nxt.y = c.y;
                        nxt.z = c.z;
                        float gain = 0.0f;
                        for (size_t k = 0; k < nObj; ++k) {
                            if (!nxt.covered[k] && Dist2D(c.x, c.y, objs[k].x, objs[k].y) <= blastR) {
                                nxt.covered[k] = true;
                                gain += objs[k].weight;
                            }
                        }
                        if (gain <= 0.0f && !nxt.covered[rsObjIdx]) continue;
                        if (leadWithOpulence && !nxt.covered[rsObjIdx]) gain = -gain;

                        nxt.score += gain;
                        nxt.steps.push_back(c);
                        nxt.heuristic = nxt.score - 0.10f * Dist2D(c.x, c.y, goal.x, goal.y);
                        if (nxt.covered[rsObjIdx]) finished.push_back(std::move(nxt));
                        else nextBeam.push_back(std::move(nxt));
                    }

                    float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                    if (findNavigableStepToward(st.x, st.y, st.z, goal.x, goal.y, goal.z, maxStep, nx, ny, nz)) {
                        if (minStepsToCover(nx, ny, goal.x, goal.y) <= leftAfterThis) {
                            BeamState nxt = st;
                            nxt.x = nx;
                            nxt.y = ny;
                            nxt.z = nz;
                            float gain = 0.0f;
                            for (size_t k = 0; k < nObj; ++k) {
                                if (!nxt.covered[k] && Dist2D(nx, ny, objs[k].x, objs[k].y) <= blastR) {
                                    nxt.covered[k] = true;
                                    gain += objs[k].weight;
                                }
                            }
                            if (leadWithOpulence && !nxt.covered[rsObjIdx]) gain = -gain;
                            nxt.score += gain;
                            nxt.steps.push_back({ nx, ny, nz });
                            nxt.heuristic = nxt.score - 0.10f * Dist2D(nx, ny, goal.x, goal.y);
                            if (nxt.covered[rsObjIdx]) finished.push_back(std::move(nxt));
                            else nextBeam.push_back(std::move(nxt));
                        }
                    }
                }

                // Stop at the first successful depth. Previously a detour for
                // low-value loot could consume the entire placement budget.
                if (!finished.empty() || nextBeam.empty()) break;
                if (nextBeam.size() > kGoalBeam) {
                    std::partial_sort(nextBeam.begin(), nextBeam.begin() + kGoalBeam, nextBeam.end(),
                        [](const auto& a, const auto& b) { return a.heuristic > b.heuristic; });
                    nextBeam.resize(kGoalBeam);
                }
                beam = std::move(nextBeam);
            }

            if (!finished.empty()) {
                const BeamState* best = &finished[0];
                for (const auto& st : finished) {
                    if (st.score > best->score + 1.0f ||
                        (std::fabs(st.score - best->score) <= 1.0f && st.steps.size() < best->steps.size())) {
                        best = &st;
                    }
                }
                covered = best->covered;
                for (size_t si = 0; si < best->steps.size(); ++si) {
                    const bool isLast = (si + 1 == best->steps.size());
                    rawSteps.push_back({ best->steps[si].x, best->steps[si].y, best->steps[si].z,
                                         isLast ? "Runeshape" : "Step+Loot" });
                    curX = best->steps[si].x;
                    curY = best->steps[si].y;
                    curZ = best->steps[si].z;
                }
            }
        }

        // Phase 2: Beam Search for remaining charges (maximize total weight)
        const int remCharges = remainingCharges - static_cast<int>(rawSteps.size());
        if (remCharges > 0 && !onlyStations) {
            constexpr size_t kBeamWidth = 48;
            std::vector<BeamState> beam(1);
            beam[0].x = curX;
            beam[0].y = curY;
            beam[0].z = curZ;
            beam[0].covered = covered;

            for (int step = 0; step < remCharges; ++step) {
                std::vector<BeamState> nextBeam;
                nextBeam.reserve(beam.size() * 14);

                for (const auto& st : beam) {
                    if (stop.stop_requested()) return;
                    bool anyLocal = false;
                    for (const auto& c : candidates) {
                        const float d = Dist2D(st.x, st.y, c.x, c.y);
                        if (d < 4.0f || d > maxStep) continue;
                        if (!walkGrid.HasClearPath(st.x, st.y, c.x, c.y)) continue;

                        float gain = 0.0f;
                        for (size_t k = 0; k < nObj; ++k) {
                            if (!st.covered[k] && Dist2D(c.x, c.y, objs[k].x, objs[k].y) <= blastR) {
                                gain += objs[k].weight;
                            }
                        }
                        if (gain <= 0.0f) continue;

                        anyLocal = true;
                        BeamState nxt = st;
                        nxt.x = c.x;
                        nxt.y = c.y;
                        nxt.z = c.z;
                        nxt.score += gain;
                        for (size_t k = 0; k < nObj; ++k) {
                            if (!nxt.covered[k] && Dist2D(c.x, c.y, objs[k].x, objs[k].y) <= blastR) {
                                nxt.covered[k] = true;
                            }
                        }
                        nxt.steps.push_back(c);

                        float bestRem = 0.0f;
                        for (size_t k = 0; k < nObj; ++k) {
                            if (!nxt.covered[k]) {
                                const float dk = Dist2D(nxt.x, nxt.y, objs[k].x, objs[k].y);
                                bestRem = (std::max)(bestRem, objs[k].weight / (1.0f + dk * 0.02f));
                            }
                        }
                        nxt.heuristic = nxt.score - 0.12f * d + 0.15f * bestRem;
                        nextBeam.push_back(std::move(nxt));
                    }

                    int bestGoal = -1;
                    float bestGoalScore = -1.0f;
                    for (size_t k = 0; k < nObj; ++k) {
                        if (st.covered[k]) continue;
                        const float dk = Dist2D(st.x, st.y, objs[k].x, objs[k].y);
                        if (dk <= maxStep) continue;
                        if (minStepsToCover(st.x, st.y, objs[k].x, objs[k].y) > (remCharges - step)) continue;
                        const float val = objs[k].weight / (1.0f + dk * 0.005f);
                        if (val > bestGoalScore) {
                            bestGoalScore = val;
                            bestGoal = static_cast<int>(k);
                        }
                    }
                    if (bestGoal >= 0 && (!anyLocal || step + 1 < remCharges)) {
                        const auto& g = objs[bestGoal];
                        float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                        if (findNavigableStepToward(st.x, st.y, st.z, g.x, g.y, g.z, maxStep, nx, ny, nz)) {
                            BeamState nxt = st;
                            nxt.x = nx;
                            nxt.y = ny;
                            nxt.z = nz;
                            float gain = 0.0f;
                            for (size_t k = 0; k < nObj; ++k) {
                                if (!nxt.covered[k] && Dist2D(nxt.x, nxt.y, objs[k].x, objs[k].y) <= blastR) {
                                    nxt.covered[k] = true;
                                    gain += objs[k].weight;
                                }
                            }
                            nxt.score += gain;
                            nxt.heuristic = nxt.score + 0.25f * bestGoalScore;
                            nxt.steps.push_back({ nxt.x, nxt.y, nxt.z });
                            nextBeam.push_back(std::move(nxt));
                        }
                    }
                }

                if (nextBeam.empty()) break;
                if (nextBeam.size() > kBeamWidth) {
                    std::partial_sort(nextBeam.begin(), nextBeam.begin() + kBeamWidth, nextBeam.end(),
                        [](const auto& a, const auto& b) { return a.heuristic > b.heuristic; });
                    nextBeam.resize(kBeamWidth);
                }
                beam = std::move(nextBeam);
            }

            if (!beam.empty()) {
                const BeamState* best = &beam[0];
                for (const auto& st : beam) {
                    if (stop.stop_requested()) return;
                    if (st.score > best->score + 0.01f ||
                        (std::fabs(st.score - best->score) <= 0.01f && st.steps.size() < best->steps.size())) {
                        best = &st;
                    }
                }
                for (const auto& stp : best->steps) {
                    rawSteps.push_back({ stp.x, stp.y, stp.z, "Loot" });
                }
            }
        }

        // A failed bridge towards an unreachable target is not a placement.
        while (!rawSteps.empty()) {
            const auto& tail = rawSteps.back();
            bool useful = false;
            for (size_t k = 0; k < nObj && !useful; ++k) {
                if (placedCoverage[k] || Dist2D(tail.x, tail.y, objs[k].x, objs[k].y) > blastR) continue;
                useful = std::none_of(rawSteps.begin(), rawSteps.end() - 1, [&](const auto& step) {
                    return Dist2D(step.x, step.y, objs[k].x, objs[k].y) <= blastR;
                });
            }
            if (useful) break;
            rawSteps.pop_back();
        }
        if (rawSteps.empty()) return;

        // Phase 3: Forward-shift optimization!
        // Instead of placing a circle dead-center on a target, shift each circle as far toward
        // the next step as possible while still keeping all its assigned targets inside blastR
        // and keeping distance to the previous step <= maxStep.
        std::vector<std::vector<size_t>> assigned(rawSteps.size());
        {
            auto tmpCov = placedCoverage;
            for (size_t i = 0; i < rawSteps.size(); ++i) {
                for (size_t k = 0; k < nObj; ++k) {
                    if (!tmpCov[k] && Dist2D(rawSteps[i].x, rawSteps[i].y, objs[k].x, objs[k].y) <= blastR) {
                        tmpCov[k] = true;
                        assigned[i].push_back(k);
                    }
                }
            }
        }

        // Shifting could make an earlier charge clip the finale, so that preset keeps its exact chain.
        for (int pass = res.finaleMode ? 2 : 0; pass < 2; ++pass) {
            for (size_t i = 0; i + 1 < rawSteps.size(); ++i) {
                const float prevX = (i == 0) ? chainStartX : rawSteps[i - 1].x;
                const float prevY = (i == 0) ? chainStartY : rawSteps[i - 1].y;
                const float nextX = rawSteps[i + 1].x;
                const float nextY = rawSteps[i + 1].y;
                const float origX = rawSteps[i].x;
                const float origY = rawSteps[i].y;

                // Keep at least a small separation; if this step covers nothing (pure bridge),
                // keep it centered between prev and next instead of bunching up against next.
                if (assigned[i].empty()) {
                    float mx = 0.5f * (prevX + nextX);
                    float my = 0.5f * (prevY + nextY);
                    if (walkGrid.SnapWalkable(mx, my, 8) && clearOfPillars(mx, my) &&
                        Dist2D(prevX, prevY, mx, my) <= maxStep * 0.97f &&
                        Dist2D(mx, my, nextX, nextY) <= maxStep * 0.97f &&
                        walkGrid.HasClearPath(prevX, prevY, mx, my) &&
                        walkGrid.HasClearPath(mx, my, nextX, nextY)) {
                        rawSteps[i].x = mx;
                        rawSteps[i].y = my;
                    }
                    continue;
                }
                const float minSep = 26.0f;
                float lo = 0.0f, hi = 0.85f;
                for (int it = 0; it < 12; ++it) {
                    const float mid = 0.5f * (lo + hi);
                    const float tx = origX + (nextX - origX) * mid;
                    const float ty = origY + (nextY - origY) * mid;

                    bool ok = (Dist2D(prevX, prevY, tx, ty) <= maxStep * 0.97f) &&
                              (Dist2D(tx, ty, nextX, nextY) >= minSep) &&
                              clearOfPillars(tx, ty) &&
                              walkGrid.IsSafePlacement(static_cast<int>(std::lround(tx)), static_cast<int>(std::lround(ty))) &&
                              walkGrid.HasClearPath(prevX, prevY, tx, ty) &&
                              walkGrid.HasClearPath(tx, ty, nextX, nextY);
                    if (ok) {
                        for (size_t k : assigned[i]) {
                            if (Dist2D(tx, ty, objs[k].x, objs[k].y) > blastR * 0.95f) {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok) lo = mid;
                    else hi = mid;
                }
                rawSteps[i].x = origX + (nextX - origX) * lo;
                rawSteps[i].y = origY + (nextY - origY) * lo;
            }
        }

        // Remove redundant empty steps if prev -> next is already directly reachable
        for (size_t i = 0; !res.finaleMode && i < rawSteps.size(); ) {
            const float prevX = (i == 0) ? chainStartX : rawSteps[i - 1].x;
            const float prevY = (i == 0) ? chainStartY : rawSteps[i - 1].y;
            bool emptyCover = true;
            for (size_t k = 0; k < nObj; ++k) {
                if (Dist2D(rawSteps[i].x, rawSteps[i].y, objs[k].x, objs[k].y) <= blastR) {
                    // Check if any previous step already covered it or if this step is truly needed
                    bool already = placedCoverage[k];
                    for (size_t p = 0; p < i; ++p) {
                        if (Dist2D(rawSteps[p].x, rawSteps[p].y, objs[k].x, objs[k].y) <= blastR) {
                            already = true;
                            break;
                        }
                    }
                    if (!already) {
                        emptyCover = false;
                        break;
                    }
                }
            }
            if (emptyCover && i + 1 < rawSteps.size() &&
                Dist2D(prevX, prevY, rawSteps[i + 1].x, rawSteps[i + 1].y) <= maxStep * 0.97f &&
                walkGrid.HasClearPath(prevX, prevY, rawSteps[i + 1].x, rawSteps[i + 1].y)) {
                rawSteps.erase(rawSteps.begin() + static_cast<ptrdiff_t>(i));
                continue;
            }
            ++i;
        }

        // Materialize final RouteNodes & coverage stats (numbered after alreadyPlaced)
        auto finalCov = placedCoverage;
        float prevX = chainStartX;
        float prevY = chainStartY;
        for (size_t i = 0; i < rawSteps.size(); ++i) {
            RouteNode node;
            node.index    = alreadyPlaced + static_cast<int>(i) + 1;
            node.gridX    = rawSteps[i].x;
            node.gridY    = rawSteps[i].y;
            node.terrainZ = rawSteps[i].z;
            node.stepDist = Dist2D(prevX, prevY, node.gridX, node.gridY);
            node.note     = rawSteps[i].note;

            for (size_t k = 0; k < nObj; ++k) {
                if (finalCov[k]) continue;
                if (Dist2D(node.gridX, node.gridY, objs[k].x, objs[k].y) <= blastR) {
                    finalCov[k] = true;
                    node.stepScore += objs[k].weight;
                    ++node.coveredCount;
                    recordHit(k);
                    node.hitsValuableRuneshape |= objs[k].runeshapeIdx >= 0;
                }
            }
            res.totalRouteScore += node.stepScore;
            res.route.push_back(std::move(node));
            prevX = node.gridX;
            prevY = node.gridY;
        }
    }
};

}  // namespace ExpRouter
