#pragma once
// Persistent settings for ExpeditionPlanner (saved to config/settings.json).

#include "SimpleJson.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

enum class RoutePreset : int {
    Auto = 0,
    RuneshapeOnly = 1,
    RuneshapeCurrencyWaystone = 2,
    RuneStacking = 3,
    RuneFinale = 4
};

struct ExpeditionModeProfile {
    int   MaxCharges      = 15;
    float MaxStepDist     = 107.5f;
    float ExplosiveRadius = 35.0f;
};

struct PlannerSettings {
    // poe.ninja settings
    std::string League = "Auto";

    // Runeshape tier thresholds (in Divine Orbs)
    float TierSDiv              = 1.00f;
    float TierADiv              = 0.25f;
    float TierBDiv              = 0.05f;
    float MinTargetRuneshapeDiv = 0.20f; // below this = "trash", build chain by chests/currency
    float MinMapWorthDiv        = 0.30f; // map-level profit verdict threshold (FARM vs SKIP)

    // Separate profiles for Grand Expedition (with Runeshapes) and Normal Expedition
    bool  AutoCalcParams   = true;
    ExpeditionModeProfile GrandProfile  { 15, 107.5f, 35.0f };
    ExpeditionModeProfile NormalProfile { 5,  107.5f, 35.0f };
    bool  AutoApplyMapMods = true;
    bool  IncludeSleeping  = true;

    // Target weights (Rune, Chests, Strongboxes, Waystones, Other, Relic + Karui sealed chest)
    float WeightRareCurrency  = 150.0f; // Chests: Rare Currency
    float WeightKaruiChest    = 180.0f; // Sealed / Karui high-currency chest
    float WeightCurrencyChest = 90.0f;  // Chests: Currency
    float WeightWaystoneChest = 115.0f; // Chests: Waystones / Maps
    float WeightStrongbox     = 120.0f; // Strongboxes / Unique Red chests
    float WeightRelic         = 35.0f;  // Expedition Relics (remnants)
    float WeightOther         = 25.0f;  // Other (Logbook flags, etc.)
    float WeightOtherChest    = 0.0f;   // Generic non-currency chests
    float RuneshapeDivWeight  = 1000.0f;

    RoutePreset ActivePreset  = RoutePreset::Auto;

    // UI & Overlay
    bool  ShowOverlayWindow    = true;
    bool  Minimized            = false;
    float MiniX                = -1.f;
    float MiniY                = -1.f;
    bool  AutoShowOnExpedition = true;
    float OverlayOpacity       = 0.90f;
    bool  DrawRouteOnLargeMap  = true;
    bool  DrawRouteInWorld     = true;
    bool  StepByStepGround     = true;
    bool  DrawBlastRadii       = false;
    bool  ShowPlacementDebug   = false;
    bool  DrawTargetMarkers       = true;
    bool  DrawRuneshapeLabels     = true;
    bool  HighlightRuneshapePanel = true;
    int   ToggleHotkeyVk          = 0;

    void Save(const std::filesystem::path& dir) const {
        const std::filesystem::path p = dir / "config" / "settings.json";
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream out(p, std::ios::binary);
        if (!out.is_open()) return;

        out << "{\n";
        out << "  \"League\": " << ExpJson::EscapeString(League) << ",\n";
        out << "  \"TierSDiv\": " << TierSDiv << ",\n";
        out << "  \"TierADiv\": " << TierADiv << ",\n";
        out << "  \"TierBDiv\": " << TierBDiv << ",\n";
        out << "  \"MinTargetRuneshapeDiv\": " << MinTargetRuneshapeDiv << ",\n";
        out << "  \"MinMapWorthDiv\": " << MinMapWorthDiv << ",\n";
        out << "  \"AutoCalcParams\": " << (AutoCalcParams ? "true" : "false") << ",\n";
        out << "  \"GrandMaxCharges\": " << GrandProfile.MaxCharges << ",\n";
        out << "  \"GrandMaxStepDist\": " << GrandProfile.MaxStepDist << ",\n";
        out << "  \"GrandExplosiveRadius\": " << GrandProfile.ExplosiveRadius << ",\n";
        out << "  \"NormalMaxCharges\": " << NormalProfile.MaxCharges << ",\n";
        out << "  \"NormalMaxStepDist\": " << NormalProfile.MaxStepDist << ",\n";
        out << "  \"NormalExplosiveRadius\": " << NormalProfile.ExplosiveRadius << ",\n";
        out << "  \"AutoApplyMapMods\": " << (AutoApplyMapMods ? "true" : "false") << ",\n";
        out << "  \"IncludeSleeping\": " << (IncludeSleeping ? "true" : "false") << ",\n";
        out << "  \"WeightRareCurrency\": " << WeightRareCurrency << ",\n";
        out << "  \"WeightKaruiChest\": " << WeightKaruiChest << ",\n";
        out << "  \"WeightCurrencyChest\": " << WeightCurrencyChest << ",\n";
        out << "  \"WeightWaystoneChest\": " << WeightWaystoneChest << ",\n";
        out << "  \"WeightStrongbox\": " << WeightStrongbox << ",\n";
        out << "  \"WeightRelic\": " << WeightRelic << ",\n";
        out << "  \"WeightOther\": " << WeightOther << ",\n";
        out << "  \"WeightOtherChest\": " << WeightOtherChest << ",\n";
        out << "  \"RuneshapeDivWeight\": " << RuneshapeDivWeight << ",\n";
        out << "  \"ActivePreset\": " << static_cast<int>(ActivePreset) << ",\n";
        out << "  \"ShowOverlayWindow\": " << (ShowOverlayWindow ? "true" : "false") << ",\n";
        out << "  \"Minimized\": " << (Minimized ? "true" : "false") << ",\n";
        out << "  \"MiniX\": " << MiniX << ",\n";
        out << "  \"MiniY\": " << MiniY << ",\n";
        out << "  \"AutoShowOnExpedition\": " << (AutoShowOnExpedition ? "true" : "false") << ",\n";
        out << "  \"OverlayOpacity\": " << OverlayOpacity << ",\n";
        out << "  \"DrawRouteOnLargeMap\": " << (DrawRouteOnLargeMap ? "true" : "false") << ",\n";
        out << "  \"DrawRouteInWorld\": " << (DrawRouteInWorld ? "true" : "false") << ",\n";
        out << "  \"StepByStepGround\": " << (StepByStepGround ? "true" : "false") << ",\n";
        out << "  \"DrawBlastRadii\": " << (DrawBlastRadii ? "true" : "false") << ",\n";
        out << "  \"DrawTargetMarkers\": " << (DrawTargetMarkers ? "true" : "false") << ",\n";
        out << "  \"DrawRuneshapeLabels\": " << (DrawRuneshapeLabels ? "true" : "false") << ",\n";
        out << "  \"HighlightRuneshapePanel\": " << (HighlightRuneshapePanel ? "true" : "false") << ",\n";
        out << "  \"ToggleHotkeyVk\": " << ToggleHotkeyVk << "\n";
        out << "}\n";
    }

    void Load(const std::filesystem::path& dir) {
        const std::filesystem::path p = dir / "config" / "settings.json";
        if (!std::filesystem::exists(p)) return;
        std::ifstream in(p, std::ios::binary);
        if (!in.is_open()) return;
        std::ostringstream ss;
        ss << in.rdbuf();

        ExpJson::Value root;
        if (!ExpJson::Parse(ss.str(), root) || !root.IsObject()) return;

        auto getBool = [&](const char* k, bool& dst) {
            if (const auto* v = root.Get(k)) dst = v->AsBool(dst);
        };
        auto getFloat = [&](const char* k, float& dst) {
            if (const auto* v = root.Get(k)) dst = v->AsFloat(dst);
        };
        auto getInt = [&](const char* k, int& dst) {
            if (const auto* v = root.Get(k)) dst = v->AsInt(dst);
        };

        if (const auto* v = root.Get("League"); v && v->IsString() && !v->AsString().empty())
            League = v->AsString();

        getFloat("TierSDiv", TierSDiv);
        getFloat("TierADiv", TierADiv);
        getFloat("TierBDiv", TierBDiv);
        getFloat("MinTargetRuneshapeDiv", MinTargetRuneshapeDiv);
        getFloat("MinMapWorthDiv", MinMapWorthDiv);

        getBool("AutoCalcParams", AutoCalcParams);
        getInt("GrandMaxCharges", GrandProfile.MaxCharges);
        getFloat("GrandMaxStepDist", GrandProfile.MaxStepDist);
        getFloat("GrandExplosiveRadius", GrandProfile.ExplosiveRadius);
        getInt("NormalMaxCharges", NormalProfile.MaxCharges);
        getFloat("NormalMaxStepDist", NormalProfile.MaxStepDist);
        getFloat("NormalExplosiveRadius", NormalProfile.ExplosiveRadius);
        getBool("AutoApplyMapMods", AutoApplyMapMods);
        getBool("IncludeSleeping", IncludeSleeping);

        getFloat("WeightRareCurrency", WeightRareCurrency);
        getFloat("WeightKaruiChest", WeightKaruiChest);
        getFloat("WeightCurrencyChest", WeightCurrencyChest);
        getFloat("WeightWaystoneChest", WeightWaystoneChest);
        getFloat("WeightStrongbox", WeightStrongbox);
        getFloat("WeightRelic", WeightRelic);
        getFloat("WeightOther", WeightOther);
        getFloat("WeightOtherChest", WeightOtherChest);
        getFloat("RuneshapeDivWeight", RuneshapeDivWeight);
        if (const auto* v = root.Get("ActivePreset")) {
            const int pval = v->AsInt(0);
            if (pval >= 0 && pval <= static_cast<int>(RoutePreset::RuneFinale)) ActivePreset = static_cast<RoutePreset>(pval);
        }

        getBool("ShowOverlayWindow", ShowOverlayWindow);
        getBool("Minimized", Minimized);
        getFloat("MiniX", MiniX);
        getFloat("MiniY", MiniY);
        getBool("AutoShowOnExpedition", AutoShowOnExpedition);
        getFloat("OverlayOpacity", OverlayOpacity);
        getBool("DrawRouteOnLargeMap", DrawRouteOnLargeMap);
        getBool("DrawRouteInWorld", DrawRouteInWorld);
        getBool("StepByStepGround", StepByStepGround);
        getBool("DrawBlastRadii", DrawBlastRadii);
        getBool("DrawTargetMarkers", DrawTargetMarkers);
        getBool("DrawRuneshapeLabels", DrawRuneshapeLabels);
        getBool("HighlightRuneshapePanel", HighlightRuneshapePanel);
        getInt("ToggleHotkeyVk", ToggleHotkeyVk);
    }
};
