#pragma once

#include "ExpeditionRouter.h"
#include <functional>
#include "../../../POEFixer/imgui/imgui.h"

namespace PlannerUi {
namespace I18n = PluginSDK::I18n;

struct PanelCombo {
    std::string label;
    float totalDiv = 0.f;
    float totalChaos = 0.f;
    bool priced = false;
    bool isBest = false;
};

struct WindowState {
    std::optional<ImVec2> nextPosition;
    ImVec2 dragOrigin{};
    bool dragging = false;
    bool showCombos = true;
    bool showRunes = true;
    bool showOther = true;
};

// One frame of the planner. The planner and its compact button have separate
// windows so the host only captures input inside the surface being displayed.
struct Panel {
    WindowState& state;
    PlannerSettings& settings;
    ExpRouter::ExpeditionAnalyzer& analyzer;
    const ExpRouter::PlanResult& plan;
    NinjaPricerClient& prices;
    std::function<ImTextureID(int)> runeIcon;
    bool& diagnostics;
    bool& logRequested;
    const std::vector<PanelCombo>& panelCombos;

    const float u = (std::max)(1.f, ImGui::GetFontSize() / 15.f);
    bool capture = false;

    static constexpr ImU32 ink = IM_COL32(234, 237, 241, 255);
    static constexpr ImU32 muted = IM_COL32(157, 168, 183, 255);
    static constexpr ImU32 gold = IM_COL32(243, 197, 122, 255);
    static constexpr ImU32 mint = IM_COL32(105, 223, 175, 255);
    static constexpr ImU32 red = IM_COL32(255, 142, 128, 255);
    static constexpr ImU32 line = IM_COL32(168, 181, 202, 36);
    static constexpr ImU32 hover = IM_COL32(162, 185, 218, 29);

    static std::string Number(float value, int decimals = 0) {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%.*f", decimals, value);
        return buf;
    }

    std::string Progress() const {
        return std::to_string(plan.placedBombs.size()) + "/" + std::to_string(plan.effective.maxCharges);
    }

    static float Width(const std::string& text) { return ImGui::CalcTextSize(text.c_str()).x; }

    static void Label(ImDrawList* dl, float x, float centerY, ImU32 color, const std::string& text) {
        dl->AddText({std::floor(x), std::floor(centerY - 0.5f * ImGui::GetFontSize())}, color, text.c_str());
    }

    static std::string Fit(const std::string& text, float width) {
        if (Width(text) <= width) return text;
        const float available = width - Width("...");
        if (available <= 0.f) return {};
        const char* end = nullptr;
        ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), available, 0.f, text.c_str(), nullptr, &end);
        return text.substr(0, end - text.c_str()) + "...";
    }

    void Tip(const std::string& text) const {
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) || !ImGui::BeginTooltip()) return;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 285.f * u);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    void Compass(ImDrawList* dl, ImVec2 c) const {
        const auto at = [&](float x, float y) { return ImVec2(c.x + x*u, c.y + y*u); };
        dl->AddCircle(c, 8.6f*u, IM_COL32(224, 179, 110, 198), 32, 1.25f*u);
        for (const float d : {-1.f, 1.f}) {
            dl->AddLine(at(d*7, 0), at(d*11, 0), gold, 1.4f*u);
            dl->AddLine(at(0, d*7), at(0, d*11), gold, 1.4f*u);
        }
        dl->AddTriangleFilled(at(6.7f, -6.7f), at(2.6f, 2.6f), at(-2.6f, -2.6f), gold);
        dl->AddTriangleFilled(at(-6.7f, 6.7f), at(2.6f, 2.6f), at(-2.6f, -2.6f), IM_COL32(170, 127, 74, 255));
        dl->AddCircleFilled(c, 1.4f*u, IM_COL32(25, 27, 32, 255));
    }

    static ImVec2 OnScreen(ImVec2 p, ImVec2 size) {
        const auto* vp = ImGui::GetMainViewport();
        return {std::clamp(p.x, vp->WorkPos.x, vp->WorkPos.x + (std::max)(0.f, vp->WorkSize.x-size.x)),
                std::clamp(p.y, vp->WorkPos.y, vp->WorkPos.y + (std::max)(0.f, vp->WorkSize.y-size.y))};
    }

    // Dragging a minimized button never triggers the release-to-restore action.
    void Drag(bool mini) {
        if (ImGui::IsItemActivated()) {
            state.dragOrigin = ImGui::GetWindowPos();
            state.dragging = false;
        }
        if (!ImGui::IsItemActive()) return;
        capture = true;
        if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left)) return;
        state.dragging = true;
        const auto delta = ImGui::GetMouseDragDelta();
        const auto pos = OnScreen({state.dragOrigin.x + delta.x, state.dragOrigin.y + delta.y}, ImGui::GetWindowSize());
        if (mini) {
            settings.MiniX = pos.x;
            settings.MiniY = pos.y;
        } else state.nextPosition = pos;
    }

    // Include below-threshold and skipped stations on the map. Only one
    // recommended recipe per available station can be collected.
    struct Valuation {
        int count = 0, hits = 0, priced = 0, routePriced = 0, weight = 0;
        float mapDiv = 0, mapChaos = 0, routeChaos = 0;
    };

    static Valuation Value(const ExpRouter::PlanResult& plan) {
        Valuation v;
        for (const auto& rs : plan.runeshapes) {
            if (rs.completed) continue;
            ++v.count;
            v.hits += rs.inRoute;
            if (rs.inRoute) v.weight += rs.comboWeight;
            if (rs.bestDiv <= 0.f && rs.bestChaos <= 0.f) continue;
            ++v.priced;
            v.mapDiv += rs.bestDiv;
            v.mapChaos += rs.bestChaos;
            if (rs.inRoute) {
                ++v.routePriced;
                v.routeChaos += rs.bestChaos;
            }
        }
        return v;
    }

    static void SortCombos(std::vector<PanelCombo>& combos) {
        std::stable_sort(combos.begin(), combos.end(), [](const PanelCombo& a, const PanelCombo& b) {
            if (a.priced != b.priced) return a.priced;
            if (a.totalDiv != b.totalDiv) return a.totalDiv > b.totalDiv;
            if (a.totalChaos != b.totalChaos) return a.totalChaos > b.totalChaos;
            if (a.isBest != b.isBest) return a.isBest;
            return false;
        });
    }

    static std::string Price(float div, float chaos) {
        if (div >= .01f) return Number(div, 2)+" div";
        if (chaos > 0) return chaos < .1f ? "<0.1 c" : Number(chaos, 1)+" c";
        if (div > 0) return "<0.01 div";
        return "?";
    }

    static std::string Total(float div, float chaos, int priced, int count) {
        if (!count) return "0 div";
        if (!priced) return "?";
        return Price(div, chaos) + (priced < count ? " + ?" : "");
    }

    void Mini(const Valuation& v) {
        const auto progress = v.count ? Total(v.mapDiv, v.mapChaos, v.priced, v.count)
            : (!panelCombos.empty() && panelCombos[0].priced
                ? Price(panelCombos[0].totalDiv, panelCombos[0].totalChaos)
                : Progress());
        const ImVec2 size{(std::max)(80.f*u, Width(progress)+54.f*u), 34.f*u};
        const auto pos = OnScreen({settings.MiniX, settings.MiniY}, size);
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(size);
        ImGui::SetNextWindowBgAlpha((std::max)(settings.OverlayOpacity, .85f));
        if (ImGui::Begin("##ExpPlannerMini", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
            const bool click = ImGui::InvisibleButton("##restore", size, ImGuiButtonFlags_EnableNav);
            Drag(true);
            const bool over = ImGui::IsItemHovered();
            capture |= over;
            auto* dl = ImGui::GetWindowDrawList();
            const auto p = ImGui::GetWindowPos();
            const float cy = p.y + size.y*.5f;
            if (over) dl->AddRectFilled(p, {p.x+size.x, p.y+size.y}, hover, 8*u);
            dl->AddRect(p, {p.x+size.x, p.y+size.y}, over ? gold : IM_COL32(219, 177, 108, 153), 8*u, 1.2f*u);
            Compass(dl, {p.x+18*u, cy});
            dl->AddLine({p.x+35*u, cy-8*u}, {p.x+35*u, cy+8*u}, line);
            Label(dl, p.x + (size.x+35*u-Width(progress))*.5f, cy, gold, progress);
            if (click && !state.dragging) settings.Minimized = false;
            if (!ImGui::IsItemActive()) Tip(I18n::Tr("mini_restore"));
        }
        ImGui::End();
    }

    enum class Icon { More, Minimize, Close, Recalc };

    bool IconButton(const char* id, Icon kind, const char* tip, float side = 28.f) {
        const auto p = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(id, {side*u, side*u}, ImGuiButtonFlags_EnableNav);
        auto* dl = ImGui::GetWindowDrawList();
        const bool over = ImGui::IsItemHovered();
        const auto color = over ? (kind == Icon::Close ? red : ink) : muted;
        auto at = [&](float x, float y) { return ImVec2(p.x+(side*.5f+x)*u, p.y+(side*.5f+y)*u); };
        if (over || kind == Icon::Recalc)
            dl->AddRectFilled(p, {p.x+side*u, p.y+side*u}, over ? hover : IM_COL32(44, 51, 62, 230), 5*u);
        if (kind == Icon::More) {
            dl->AddCircle(at(0,0), 4.7f*u, color, 20, 2.8f*u);
            for (int i=0; i<8; ++i) {
                const float a = i*.785398f;
                dl->AddLine(at(5*std::cos(a),5*std::sin(a)), at(7*std::cos(a),7*std::sin(a)),color,2.4f*u);
            }
        } else if (kind == Icon::Close) {
            dl->AddLine(at(-4.5f, -4.5f), at(4.5f, 4.5f), color, 1.6f*u);
            dl->AddLine(at(-4.5f, 4.5f), at(4.5f, -4.5f), color, 1.6f*u);
        } else if (kind == Icon::Minimize) {
            dl->AddLine(at(-5.5f, 2.f), at(5.5f, 2.f), color, 1.7f*u);
        } else {
            dl->PathArcTo(at(0, 0), 6*u, .12f, 5.55f, 26);
            dl->PathStroke(color, 1.5f*u);
            dl->AddTriangleFilled(at(6,-7), at(6,-1.5f), at(.5f,-2.5f), color);
        }
        Tip(tip);
        return pressed;
    }

    void Header(float width) {
        const auto p = ImGui::GetWindowPos();
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, {p.x+width,p.y+30*u}, IM_COL32(34,41,51,254), 6*u, ImDrawFlags_RoundCornersTop);
        Compass(dl, {p.x+17*u, p.y+15*u});
        Label(dl, p.x+34*u, p.y+15*u, ink, "Expedition Planner");
        ImGui::InvisibleButton("##drag", {width-92*u, 30*u});
        Drag(false);
        ImGui::SetCursorPos({width-90*u, 1*u});
        if (IconButton("##more", Icon::More, I18n::Tr("mini_more"))) ImGui::OpenPopup("##planner_menu");
        ImGui::SameLine(0, 0);
        if (IconButton("##minimize", Icon::Minimize, I18n::Tr("mini_minimize"))) {
            if (settings.MiniX < 0.f || settings.MiniY < 0.f) {
                settings.MiniX = p.x;
                settings.MiniY = p.y;
            }
            settings.Minimized = true;
        }
        ImGui::SameLine(0, 0);
        if (IconButton("##close", Icon::Close, I18n::Tr("mini_close"))) settings.ShowOverlayWindow = false;
    }

    std::string Mode() const {
        if (analyzer.Searching()) return I18n::Tr("win_searching");
        if (!plan.canPlan) return I18n::Tr("win_preview");
        if (plan.finaleMode && plan.finaleHoles > 0)
        {
            auto text = I18n::TrF("win_finale", {{"runes", std::to_string(plan.inheritedRunes)},
                                               {"slots", std::to_string(plan.finaleHoles)}});
            for (const auto& rs : plan.runeshapes)
                if (rs.finale && rs.rarityBonus > 0)
                    text += " · " + I18n::TrF("win_finale_rarity", {{"rarity", Number(rs.rarityBonus)}});
            return text;
        }
        if (plan.stacking) {
            const auto hits = std::count_if(plan.runeshapes.begin(), plan.runeshapes.end(),
                                            [](const auto& rs) { return rs.inRoute; });
            return I18n::TrF("win_stack", {{"count", std::to_string(hits)}});
        }
        if (plan.targetingRuneshape)
            return I18n::TrF("win_mode_rs", {{"div", Number(plan.totalRouteDiv, 2)}});
        return I18n::Tr("win_mode_loot");
    }

    std::string Stats() const {
        return I18n::TrF("win_stats", {
            {"mode", plan.effective.isGrand ? I18n::Tr("win_profile_grand") : I18n::Tr("win_profile_normal")},
            {"used", std::to_string(plan.route.size())}, {"max", std::to_string(plan.effective.maxCharges)},
            {"placed", std::to_string(plan.placedBombs.size())}, {"step", Number(plan.effective.maxStep)},
            {"rad", Number(plan.effective.blastR)}, {"det", plan.hasDetonator ? I18n::Tr("win_det_yes") : I18n::Tr("win_det_no")}
        });
    }

    bool WorthFarming(const Valuation& v) const {
        return v.mapDiv >= settings.MinMapWorthDiv || plan.totalKarui > 0 || plan.totalRareCurr >= 2;
    }

    void Summary(const Valuation& v, float width, int hits, int total) {
        const auto p = ImGui::GetWindowPos();
        auto* dl = ImGui::GetWindowDrawList();
        const float mid = p.x + width*.5f;
        const bool combosOnly = !v.count && !panelCombos.empty();
        const bool targetsOnly = !v.count && !combosOnly && total;
        const auto mapText = combosOnly
            ? (panelCombos[0].priced ? Price(panelCombos[0].totalDiv, panelCombos[0].totalChaos) : std::string("?"))
            : (targetsOnly ? std::to_string(total) : Total(v.mapDiv,v.mapChaos,v.priced,v.count));
        const auto routeText = combosOnly
            ? std::to_string(panelCombos.size())
            : (targetsOnly ? std::to_string(hits) : Total(plan.totalRouteDiv,v.routeChaos,v.routePriced,v.hits));
        Label(dl, p.x+12*u, p.y+44*u, muted, I18n::Tr("mini_map"));
        Label(dl, p.x+12*u, p.y+64*u, gold, Fit(mapText,width*.5f-17*u));
        dl->AddLine({mid,p.y+39*u}, {mid,p.y+71*u}, line);
        Label(dl, mid+12*u, p.y+44*u, muted, I18n::Tr("mini_route"));
        const bool pending = !combosOnly && (analyzer.Searching() || !plan.canPlan);
        Label(dl, mid+12*u, p.y+64*u, pending ? muted : mint, pending ? (analyzer.Searching() ? "..." : "-") : Fit(routeText,width*.5f-17*u));
        ImGui::SetCursorPos({6*u,31*u});
        ImGui::InvisibleButton("##summary", {width-12*u,46*u});
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            std::string text = targetsOnly ? I18n::Tr("mini_other") : I18n::Tr("mini_value_tip");
            if (v.count && !plan.stacking && v.priced == v.count) {
                text += "\n";
                text += WorthFarming(v) ? I18n::TrF("verdict_farm", {{"div", Number(v.mapDiv,2)}, {"chaos", Number(v.mapChaos)}})
                                        : I18n::TrF("verdict_skip", {{"div", Number(v.mapDiv,2)}});
            }
            Tip(text + "\n" + Mode() + "\n" + Stats());
        }
    }

    void Section(const char* id, const char* text, int hits, int total, bool& expanded, const std::string& note, ImU32 color) {
        const auto p = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        if (ImGui::InvisibleButton(id, {width,27*u},ImGuiButtonFlags_EnableNav)) expanded = !expanded;
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p,{p.x+width,p.y+26*u}, ImGui::IsItemHovered() ? IM_COL32(64,105,149,250) :
                          IM_COL32(45,76,111,245),4*u);
        const auto x = p.x+13*u, y = p.y+13*u;
        if (expanded) dl->AddTriangleFilled({x-5*u,y-3*u},{x+5*u,y-3*u},{x,y+3.5f*u},ink);
        else dl->AddTriangleFilled({x-3*u,y-5*u},{x-3*u,y+5*u},{x+3.5f*u,y},ink);
        const auto counts = hits < 0 ? std::to_string(total)
            : ((!plan.canPlan || analyzer.Searching() ? "" : std::to_string(hits)+"/")+std::to_string(total));
        const float right = p.x+width-9*u;
        const float end = right-Width(note);
        Label(dl, x+12*u, y, ink, Fit(std::string(text)+"  "+counts, end-x-18*u));
        Label(dl, end, y, color, note);
    }


    void Presets(float width, float y) {
        struct Option { RoutePreset value; const char* key; };
        static constexpr Option options[] = {
            {RoutePreset::Auto, I18n::Key("preset_auto")},
            {RoutePreset::RuneStacking, I18n::Key("preset_stack")},
            {RoutePreset::RuneFinale, I18n::Key("preset_finale")},
            {RoutePreset::RuneshapeOnly, I18n::Key("preset_rs_only")},
            {RoutePreset::RuneshapeCurrencyWaystone, I18n::Key("preset_rs_curr_way")}
        };
        ImGui::SetCursorPos({7*u,y});
        const float fieldW = width-50*u;
        const auto p = ImGui::GetCursorScreenPos();
        auto* dl = ImGui::GetWindowDrawList();
        if (ImGui::InvisibleButton("##preset", {fieldW, 30*u}, ImGuiButtonFlags_EnableNav))
            ImGui::OpenPopup("##presets");
        const bool over = ImGui::IsItemHovered();
        dl->AddRectFilled(p, {p.x+fieldW,p.y+30*u}, over ? IM_COL32(53,61,72,255) : IM_COL32(39,46,57,244), 5*u);
        dl->AddRect(p, {p.x+fieldW,p.y+30*u}, line, 5*u);
        const auto caption = Progress();
        const float start = p.x + 10*u;
        const float valueX = start + Width(caption) + 17*u;
        Label(dl, start, p.y+15*u, gold, caption);
        dl->AddLine({valueX-9*u,p.y+8*u},{valueX-9*u,p.y+22*u}, line);
        for (const auto& opt : options) {
            if (opt.value != settings.ActivePreset) continue;
            const auto title = I18n::Tr(opt.key);
            Label(dl, valueX, p.y+15*u, ink, Fit(title, p.x+fieldW-valueX-28*u));
            Tip(std::string(plan.finaleMode ? I18n::Tr("finale_tip") : plan.stacking ? I18n::Tr("stack_tip") : title)+"\n"+Stats());
        }
        const float chevronX = p.x+fieldW-15*u;
        dl->AddLine({chevronX-4*u,p.y+13*u},{chevronX,p.y+17*u}, muted, 1.6f*u);
        dl->AddLine({chevronX,p.y+17*u},{chevronX+4*u,p.y+13*u}, muted, 1.6f*u);
        ImGui::SetNextWindowPos(OnScreen({p.x,p.y+32*u}, {fieldW,172*u}), ImGuiCond_Appearing);
        ImGui::SetNextWindowSizeConstraints({fieldW,0},{FLT_MAX,FLT_MAX});
        if (ImGui::BeginPopup("##presets")) {
            capture = true;
            for (const auto& opt : options) {
                if (ImGui::Selectable(I18n::TrId(opt.key), opt.value == settings.ActivePreset, 0, {0, 23*u})) {
                    settings.ActivePreset = opt.value;
                    analyzer.InvalidateRoute();
                }
                if (opt.value == RoutePreset::RuneStacking) Tip(I18n::Tr("stack_tip"));
                if (opt.value == RoutePreset::RuneFinale) Tip(I18n::Tr("finale_tip"));
            }
            ImGui::EndPopup();
        }
        ImGui::SetCursorPos({width-37*u,y});
        if (IconButton("##recalc", Icon::Recalc, I18n::Tr("btn_recalc"), 30.f)) analyzer.InvalidateRoute();
    }

    void Menu() {
        ImGui::SetNextWindowSizeConstraints({292*u,0},{320*u, ImGui::GetIO().DisplaySize.y*.8f});
        if (!ImGui::BeginPopup("##planner_menu")) return;
        capture = true;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+280*u);
        ImGui::Checkbox(I18n::TrId("win_ground_guide"), &settings.DrawRouteInWorld);
        ImGui::BeginDisabled(!settings.DrawRouteInWorld);
        ImGui::Checkbox(I18n::TrId("win_step_mode"), &settings.StepByStepGround);
        ImGui::EndDisabled();
        ImGui::Separator();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(gold), "%s", Mode().c_str());
        ImGui::TextWrapped("%s", Stats().c_str());
        if (!plan.stacking) {
            const auto chests = I18n::TrF("win_chests", {
                {"score", Number(plan.totalRouteScore)},
                {"k1",std::to_string(plan.coveredKarui)}, {"k2",std::to_string(plan.totalKarui)},
                {"r1",std::to_string(plan.coveredRareCurr)}, {"r2",std::to_string(plan.totalRareCurr)},
                {"s1",std::to_string(plan.coveredStrongbox)}, {"s2",std::to_string(plan.totalStrongbox)},
                {"c1",std::to_string(plan.coveredCurrChests)}, {"c2",std::to_string(plan.totalCurrChests)},
                {"l1",std::to_string(plan.coveredRelics)}, {"l2",std::to_string(plan.totalRelics)}
            });
            ImGui::TextUnformatted(chests.c_str());
        }
        ImGui::Separator();
        const auto st = prices.GetStatus();
        const std::string status = st.loading ? I18n::Tr("win_ninja_loading") : !st.loaded ? I18n::Tr("win_ninja_offline") :
            I18n::TrF("win_ninja_ok", {{"league",st.league}, {"chaos",Number(st.chaosPerDiv)}});
        ImGui::TextUnformatted(status.c_str());
        ImGui::BeginDisabled(st.loading);
        if (ImGui::Button(I18n::TrId("btn_refresh"))) {
            prices.StartOrRefresh(settings.League);
            analyzer.InvalidateRoute();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(I18n::TrId("btn_log"))) {
            logRequested = true;
            analyzer.InvalidateRoute();
        }
        ImGui::Separator();
        if (ImGui::Checkbox(I18n::TrId("diag_paths"), &diagnostics)) analyzer.InvalidateRoute();
        ImGui::Checkbox(I18n::TrId("win_place_debug"), &settings.ShowPlacementDebug);
        ImGui::PopTextWrapPos();
        ImGui::EndPopup();
    }

    void Recipe(const ExpRouter::RuneshapeInfo& rs, const std::string& anchor, int overrideValue) {
        ImGui::SetNextWindowSizeConstraints({285*u,0},{320*u, ImGui::GetIO().DisplaySize.y*.75f});
        if (!ImGui::BeginPopup("##recipe")) return;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6*u,5*u});
        capture = true;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+277*u);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(gold), "%s", anchor.c_str());
        ImGui::TextUnformatted(I18n::TrF("rs_details", {{"dist", Number(rs.distFromStart)},
                                                       {"holes", std::to_string(rs.holeCount)}}).c_str());
        if (!rs.completed) {
            auto choice = [&](int value, const char* key) {
                if (value == overrideValue) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(47, 105, 89, 255));
                if (ImGui::Button(I18n::TrId(key))) {
                    analyzer.ManualOverrides[rs.entityId] = value;
                    analyzer.InvalidateRoute();
                    ImGui::CloseCurrentPopup();
                }
                if (value == overrideValue) ImGui::PopStyleColor();
            };
            choice(0, I18n::Key("ov_auto"));
            ImGui::SameLine();
            choice(1, I18n::Key("ov_force"));
            ImGui::SameLine();
            choice(-1, I18n::Key("ov_ignore"));
        }
        ImGui::Separator();
        bool hasIcons = false;
        for (const int id : rs.runeIds) {
            if (id < 0) continue;
            if (const auto tex = runeIcon(id)) {
                if (hasIcons && ImGui::GetItemRectMax().x+28*u < ImGui::GetWindowPos().x+ImGui::GetWindowWidth()-8*u)
                    ImGui::SameLine(0, 2*u);
                ImGui::Image(tex, {24*u,24*u});
                hasIcons = true;
            }
        }
        if (rs.rewards.empty()) ImGui::TextDisabled("%s", I18n::Tr("rs_no_rewards"));
        for (const auto& rw : rs.rewards) {
            if (plan.stacking) {
                const auto text = I18n::TrF("stack_recipe", {{"runes", rw.propagatingRunes.empty() ? "-" : rw.propagatingRunes},
                                                           {"weight", std::to_string(rw.comboWeight)}});
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(mint), "%s", text.c_str());
            }
            if (rw.priced) ImGui::TextUnformatted((std::to_string(rw.count)+"x "+rw.name+"   "+Number(rw.totalDiv,2)+
                                                " div ("+Number(rw.totalChaos)+" c)"+(rw.fromNinja ? "" : " [scout]")).c_str());
            else ImGui::Text("%dx %s   %s", rw.count, rw.name.c_str(), I18n::Tr("rs_no_price"));
        }
        ImGui::PopTextWrapPos();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    void Station(const ExpRouter::RuneshapeInfo& rs) {
        ImGui::PushID(static_cast<int>(rs.entityId));
        const auto p = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x, cy = p.y+22*u;
        const float right = p.x+width;
        const auto it = analyzer.ManualOverrides.find(rs.entityId);
        const int ov = it == analyzer.ManualOverrides.end() ? 0 : it->second;
        const bool clicked = ImGui::InvisibleButton("##station", {width,44*u}, ImGuiButtonFlags_EnableNav);
        if (clicked || ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##recipe");
        const auto anchor = rs.anchorName.empty() ? std::string("Unique") : rs.anchorName;
        if (ImGui::IsItemVisible()) {
            const auto name = rs.bestName.empty() ? std::string(I18n::Tr("rs_no_rewards"))
                : (rs.bestCount > 1 ? std::to_string(rs.bestCount)+"x " : "") + rs.bestName;
            const auto& rune = !rs.rewards.empty() && !rs.rewards.front().propagatingRunes.empty()
                ? rs.rewards.front().propagatingRunes : anchor;
            const auto price = Price(rs.bestDiv, rs.bestChaos);
            auto* dl = ImGui::GetWindowDrawList();
            if (ImGui::IsItemHovered() || ImGui::IsPopupOpen("##recipe"))
                dl->AddRectFilled(p,{right,p.y+44*u},hover,4*u);
            dl->AddLine({p.x+3*u,p.y+44*u-1}, {right-3*u,p.y+44*u-1}, line);
            ImU32 tier = rs.tier == ExpRouter::Tier::S ? gold :
                         rs.tier == ExpRouter::Tier::A ? IM_COL32(203,160,255,255) :
                         rs.tier == ExpRouter::Tier::B ? IM_COL32(116,196,247,255) : muted;
            if (plan.stacking) tier = rs.finale || rs.opulence ? gold : IM_COL32(116,196,247,255);
            if (ov < 0) tier = muted;
            const auto tag = rs.finale ? "="+std::to_string(rs.holeCount) : rs.order > 0 ? "#"+std::to_string(rs.order) : plan.stacking ? "+"+std::to_string(rs.propagationCount) :
                rs.tier == ExpRouter::Tier::Trash ? std::string("-") : std::string(ExpRouter::TierName(rs.tier));
            dl->AddRectFilled({p.x+3*u,cy-10*u},{p.x+25*u,cy+10*u},(tier & ~IM_COL32_A_MASK) | IM_COL32(0,0,0,36),4*u);
            Label(dl,p.x+14*u-Width(tag)*.5f,cy,tier,tag);
            const float nameX = p.x+32*u, priceX = right-25*u-Width(price);
            Label(dl,nameX,cy-9*u,ov < 0 ? muted : ink,Fit(name,priceX-nameX-5*u));
            Label(dl,priceX,cy-9*u,ov < 0 || price == "?" ? muted : gold,price);
            float x = nameX;
            int extra = 0;
            for (int id : rs.runeIds) {
                if (id < 0) continue;
                if (x+21*u > right-86*u) { ++extra; continue; }
                if (const auto tex = runeIcon(id)) {
                    dl->AddImage(tex,{x,cy-u},{x+21*u,cy+20*u});
                    x += 22*u;
                }
            }
            if (x != nameX) x += 3*u;
            const auto label = extra ? "+" + std::to_string(extra) + "  " + rune : rune;
            Label(dl,x,cy+9*u,rs.opulence ? gold : muted,Fit(label,right-25*u-x));
            const float cx = right-12*u;
            if (ov || rs.inRoute) {
                const auto col = ov < 0 ? red : mint;
                dl->AddCircleFilled({cx,cy},8*u,(col & ~IM_COL32_A_MASK) | IM_COL32(0,0,0,33));
                if (ov) {
                    dl->AddLine({cx-4*u,cy},{cx+4*u,cy},col,1.5f*u);
                    if (ov > 0) dl->AddLine({cx,cy-4*u},{cx,cy+4*u},col,1.5f*u);
                } else {
                    dl->AddLine({cx-4*u,cy},{cx-u,cy+3*u},col,1.7f*u);
                    dl->AddLine({cx-u,cy+3*u},{cx+4*u,cy-3*u},col,1.7f*u);
                }
            } else dl->AddCircle({cx,cy},6*u,IM_COL32(81,92,109,255),20,1.3f*u);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                const auto action = ov > 0 ? I18n::Tr("ov_force") : ov < 0 ? I18n::Tr("ov_ignore") : I18n::Tr("ov_auto");
                Tip(name+"   "+price+"\n"+anchor+"  "+rune+"\n"+action+(rs.inRoute ? std::string("  ")+I18n::Tr("rs_in_route") : ""));
            }
        }
        Recipe(rs,anchor,ov);
        ImGui::PopID();
    }

    struct Category { const char* label; int hits, total; };

    void Main(const Valuation& v) {
        const Category other[] = {
            {I18n::Tr("set_w_karui"),plan.coveredKarui,plan.totalKarui},
            {I18n::Tr("set_w_rare"),plan.coveredRareCurr,plan.totalRareCurr},
            {I18n::Tr("set_w_curr"),plan.coveredCurrChests,plan.totalCurrChests},
            {I18n::Tr("set_w_waystone"),plan.coveredWaystones,plan.totalWaystones},
            {I18n::Tr("set_w_strong"),plan.coveredStrongbox,plan.totalStrongbox},
            {I18n::Tr("set_w_relic"),plan.coveredRelics,plan.totalRelics},
            {I18n::Tr("set_w_other"),plan.coveredOther,plan.totalOther},
            {I18n::Tr("set_w_other_chest"),plan.coveredOtherChests,plan.totalOtherChests}
        };
        int rows = 0, hits = 0, total = 0;
        for (auto& row : other) {
            rows += row.total > 0;
            hits += row.hits;
            total += row.total;
        }
        const int comboCount = static_cast<int>(panelCombos.size());
        const float width = std::floor(292*u);
        const int list = (comboCount ? 27 + (state.showCombos ? 24*comboCount+4 : 0) : 0) +
                           (v.count ? 27 + (state.showRunes ? 44*v.count+4 : 0) : 0) +
                           (total ? 27 + (state.showOther ? 23*rows : 0) : 0) +
                           (!comboCount && !v.count && !total ? 46 : 0) + (diagnostics ? 106 : 0);
        const float h = std::floor((123.f+list)*u);
        const auto vp = ImGui::GetMainViewport();
        const float height = (std::min)({h, 445*u, (std::max)(184*u,vp->WorkSize.y-18*u)});
        ImGui::SetNextWindowSize({width,height});
        ImGui::SetNextWindowBgAlpha(settings.OverlayOpacity);
        if (state.nextPosition) {
            ImGui::SetNextWindowPos(OnScreen(*state.nextPosition,{width,height}));
            state.nextPosition.reset();
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
        const bool open = ImGui::Begin("Expedition Planner###ExpPlannerCompact",nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        if (open) {
            capture |= ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByPopup);
            const auto pos = ImGui::GetWindowPos();
            const auto clamped = OnScreen(pos,{width,height});
            if (clamped.x != pos.x || clamped.y != pos.y) state.nextPosition = clamped;
            Header(width);
            Summary(v,width,hits,total);
            Menu();

            ImGui::SetCursorPos({7*u,78*u});
            if (ImGui::BeginChild("##rewards",{width-14*u,height-121*u},0,ImGuiWindowFlags_NoBackground)) {
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,0});
                if (comboCount) {
                    const std::string bestNote = panelCombos[0].priced
                        ? ("BEST " + Price(panelCombos[0].totalDiv, panelCombos[0].totalChaos)) : std::string();
                    Section("##combos",I18n::Tr("mini_combos"),-1,comboCount,state.showCombos,bestNote,mint);
                    if (state.showCombos) {
                        for (int i = 0; i < comboCount; ++i) {
                            const auto& c = panelCombos[i];
                            ImGui::PushID(i);
                            const auto rp = ImGui::GetCursorScreenPos();
                            const float rw = ImGui::GetContentRegionAvail().x;
                            const float rh = 24*u;
                            const float cy = rp.y + rh*0.5f;
                            ImGui::InvisibleButton("##combo", {rw, rh});
                            if (ImGui::IsItemVisible()) {
                                auto* dl = ImGui::GetWindowDrawList();
                                const bool top = (i == 0) && (c.priced || c.isBest);
                                if (top) {
                                    dl->AddRectFilled(rp, {rp.x+rw, rp.y+rh}, IM_COL32(36, 92, 54, 110));
                                    dl->AddRectFilled(rp, {rp.x+3*u, rp.y+rh}, IM_COL32(80, 240, 120, 255));
                                }
                                if (ImGui::IsItemHovered())
                                    dl->AddRectFilled(rp, {rp.x+rw, rp.y+rh}, hover, 3*u);
                                const std::string rank = "#" + std::to_string(i + 1);
                                const std::string priceText = Price(c.totalDiv, c.totalChaos);
                                const float rankX = rp.x + 7*u;
                                const float labelX = rankX + Width(rank) + 7*u;
                                const float priceX = rp.x + rw - 7*u - Width(priceText);
                                Label(dl, rankX, cy, top ? mint : muted, rank);
                                Label(dl, labelX, cy, c.priced ? ink : muted, Fit(c.label, priceX - labelX - 6*u));
                                Label(dl, priceX, cy, top ? mint : (c.priced ? gold : muted), priceText);
                                dl->AddLine({rp.x+3*u, rp.y+rh-1}, {rp.x+rw-3*u, rp.y+rh-1}, line);
                                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                                    std::string tip = c.label;
                                    if (c.priced) {
                                        tip += "\n" + Number(c.totalDiv, 2) + " div";
                                        if (c.totalChaos > 0.f) tip += " (" + Number(c.totalChaos, 1) + " c)";
                                    } else {
                                        tip += "\n" + std::string(I18n::Tr("rs_no_price"));
                                    }
                                    Tip(tip);
                                }
                            }
                            ImGui::PopID();
                        }
                        ImGui::Dummy({1,4*u});
                    }
                }
                if (v.count) {
                    const bool farm = WorthFarming(v);
                    std::string note = plan.stacking ? I18n::TrF("mini_weight", {{"n",std::to_string(v.weight)}}) :
                                       farm ? I18n::Tr("mini_farm") : v.priced < v.count ? "?" : I18n::Tr("mini_skip");
                    if (plan.hasBoss) note += std::string("  ")+I18n::Tr("verdict_boss");
                    Section("##runes",I18n::Tr("mini_runes"),v.hits,v.count,state.showRunes,note,
                            plan.stacking || farm ? mint : v.priced < v.count ? gold : red);
                    if (state.showRunes) {
                        for (const auto& rs : plan.runeshapes) if (!rs.completed) Station(rs);
                        ImGui::Dummy({1,4*u});
                    }
                }
                if (total) {
                    Section("##other",I18n::Tr("mini_other"),hits,total,state.showOther,"",muted);
                    if (state.showOther) for (const auto& item : other) {
                        if (!item.total) continue;
                        const auto p = ImGui::GetCursorScreenPos();
                        const auto w = ImGui::GetContentRegionAvail().x;
                        const auto count = (!plan.canPlan || analyzer.Searching() ? "" : std::to_string(item.hits)+"/")
                            + std::to_string(item.total);
                        const float x = p.x+w-9*u-Width(count);
                        Label(ImGui::GetWindowDrawList(),p.x+10*u,p.y+12*u,ink,Fit(item.label,x-p.x-16*u));
                        Label(ImGui::GetWindowDrawList(),x,p.y+12*u,item.hits ? mint : muted,count);
                        ImGui::Dummy({w,23*u});
                    }
                }
                ImGui::PopStyleVar();
                if (!comboCount && !v.count && !total) ImGui::TextWrapped("%s",I18n::Tr("rs_empty"));
                if (diagnostics) {
                    ImGui::Separator();
                    ImGui::TextUnformatted(I18n::TrF("diag_header", {{"count",std::to_string(plan.targets.size())}}).c_str());
                    const size_t limit = (std::min)(size_t{30},plan.targets.size());
                    for (size_t i=0; i<limit; ++i) {
                        const auto& t = plan.targets[i];
                        ImGui::TextWrapped("id=%u k=%d (%.0f, %.0f) %s", t.entityId, static_cast<int>(t.kind),
                                           t.gridX,t.gridY,t.pathNarrow.c_str());
                    }
                    if (limit < plan.targets.size())
                        ImGui::TextWrapped("%s",I18n::TrF("diag_more", {{"count",std::to_string(plan.targets.size()-limit)}}).c_str());
                }
            }
            ImGui::EndChild();
            Presets(width,height-37*u);
        }
        ImGui::End();
    }

    bool Draw() {
        ImGui::PushStyleColor(ImGuiCol_WindowBg,IM_COL32(14,18,23,255));
        ImGui::PushStyleColor(ImGuiCol_PopupBg,IM_COL32(23,29,37,252));
        ImGui::PushStyleColor(ImGuiCol_Border,IM_COL32(83,96,112,142));
        ImGui::PushStyleColor(ImGuiCol_Text,ink);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled,muted);
        ImGui::PushStyleColor(ImGuiCol_CheckMark,mint);
        ImGui::PushStyleColor(ImGuiCol_Header,IM_COL32(49,83,119,255));
        ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(50,72,97,255));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,6*u);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,5*u);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,4*u);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,7*u);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{28*u,28*u});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{9*u,8*u});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{5*u,4*u});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{6*u,5*u});
        const auto v = Value(plan);
        if (settings.Minimized) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
            Mini(v);
            ImGui::PopStyleVar();
        } else Main(v);
        ImGui::PopStyleVar(8);
        ImGui::PopStyleColor(8);
        return capture && settings.ShowOverlayWindow;
    }
};
} // namespace PlannerUi
