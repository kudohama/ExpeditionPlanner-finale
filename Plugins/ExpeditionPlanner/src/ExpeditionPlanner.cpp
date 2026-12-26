// ExpeditionPlanner — POEFixer v6 plugin
// - Live PoE 2 price check from poe.ninja (with poe2scout fallback)
// - Tiered Runeshape overview on map entry (S / A / B / Trash)
// - Custom explosive chain planner with WalkableGrid obstacle avoidance,
//   forward circle shifting, and automatic map-mod scaling
// - Full multi-language UI via PluginI18n.h (English embedded, lang/*.json alongside DLL)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "lang_en.generated.h"
#include "../../../POEFixer/imgui/imgui.h"
#include "../../../POEFixer/imgui/IconsFontAwesome6.h"
#include "../../../POEFixer/plugin_sdk/PluginUi.h"

#include <d3d11.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "../../../POEFixer/imgui/stb_image.h"
#undef STB_IMAGE_IMPLEMENTATION

#include "ExpeditionRouter.h"
#include "NinjaPricerClient.h"
#include "PlannerSettings.h"
#include "RuneshapeLabel.h"
#include "PlannerWindow.h"
#include "RuneIcons.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace I18n = PluginSDK::I18n;

class ExpeditionPlannerPlugin : public PluginSDK::Plugin {
public:
    const char* GetName() const override { return "ExpeditionPlanner"; }
    bool        WantsOverlay() const override { return true; }

    void OnEnable(bool /*isGameAttached*/) override {
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }
        m_settings.Load(DirectoryPath());
        m_icons.Start();
        m_ninja.StartOrRefresh(m_settings.League);
        m_analyzer.InvalidateRoute();
        ctx()->Log.Info("ExpeditionPlanner enabled");
    }

    void OnDisable() override {
        ResetEncounter();
        m_analyzer.Shutdown();
        m_icons.Clear();
        ReleaseCurrencyTextures();
        m_rsWindowAddr = 0;
        m_rsListAddr   = 0;
        if (m_sleepingScanActive) {
            ctx()->Overlay.SetEntityScanFlags(0);
            m_sleepingScanActive = false;
        }
        if (m_wantsInputActive) {
            ctx()->Overlay.SetWantsOverlayInput(false);
            m_wantsInputActive = false;
        }
        m_ninja.Stop();
        ctx()->Log.Info("ExpeditionPlanner disabled");
    }

    void SaveSettings() override {
        m_settings.Save(DirectoryPath());
    }

    void DrawSettings() override {
        if (ctx()->ImGuiContext) {
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        }

        using namespace PluginUi;

        // 1. poe.ninja Card
        BeginCard("##ninja");
        Heading(ICON_FA_COINS, I18n::Tr("set_ninja_title"), I18n::Tr("set_ninja_help"));
        const auto st = m_ninja.GetStatus();
        {
            std::string statusLine;
            if (st.loading) {
                statusLine = I18n::Tr("set_ninja_loading");
            } else if (st.loaded) {
                statusLine = I18n::TrF("set_ninja_ok", {
                    { "league", st.league },
                    { "count", std::to_string(st.itemCount) },
                    { "chaos", FormatFloat(st.chaosPerDiv, 1) }
                });
            } else {
                statusLine = I18n::TrF("set_ninja_err", {
                    { "err", st.lastError.empty() ? "no data" : st.lastError }
                });
            }
            StatusPill(st.loaded ? "OK" : (st.loading ? "..." : "ERR"),
                       st.loaded ? IM_COL32(64, 217, 102, 255)
                                 : (st.loading ? IM_COL32(242, 191, 64, 255)
                                               : IM_COL32(242, 76, 76, 255)));
            ImGui::SameLine();
            ImGui::TextUnformatted(statusLine.c_str());
        }

        std::vector<std::string> leagueOptions;
        leagueOptions.push_back("Auto");
        for (const auto& l : st.availableLeagues) {
            leagueOptions.push_back(l);
        }
        int curLeagueIdx = 0;
        for (int i = 0; i < static_cast<int>(leagueOptions.size()); ++i) {
            if (leagueOptions[i] == m_settings.League) {
                curLeagueIdx = i;
                break;
            }
        }
        std::vector<const char*> leaguePtrs;
        leaguePtrs.reserve(leagueOptions.size());
        for (const auto& s : leagueOptions) leaguePtrs.push_back(s.c_str());

        const LabelColumn colNinja({ I18n::Tr("set_league") });
        colNinja.Row(I18n::Tr("set_league"));
        ImGui::BeginDisabled(st.loading);
        if (ImGui::Combo("##league", &curLeagueIdx, leaguePtrs.data(), static_cast<int>(leaguePtrs.size()))) {
            m_settings.League = leagueOptions[curLeagueIdx];
            m_ninja.StartOrRefresh(m_settings.League);
            m_analyzer.InvalidateRoute();
        }
        ImGui::SameLine();
        if (SubtleButton(I18n::Tr("btn_refresh_prices"))) {
            m_ninja.StartOrRefresh(m_settings.League);
            m_analyzer.InvalidateRoute();
        }
        ImGui::EndDisabled();
        EndCard();

        ImGui::Spacing();

        // 2. Runeshape Tiers Card
        BeginCard("##tiers");
        Heading(ICON_FA_LAYER_GROUP, I18n::Tr("set_tiers_title"), I18n::Tr("set_tiers_help"));
        const LabelColumn colTiers({
            I18n::Tr("set_tier_s"), I18n::Tr("set_tier_a"),
            I18n::Tr("set_tier_b"), I18n::Tr("set_min_target"),
            I18n::Tr("set_min_map_worth")
        });
        bool routeDirty = false;
        colTiers.Row(I18n::Tr("set_tier_s"));
        routeDirty |= ImGui::SliderFloat("##tierS", &m_settings.TierSDiv, 0.2f, 5.0f, "%.2f");
        colTiers.Row(I18n::Tr("set_tier_a"));
        routeDirty |= ImGui::SliderFloat("##tierA", &m_settings.TierADiv, 0.05f, 2.0f, "%.2f");
        colTiers.Row(I18n::Tr("set_tier_b"));
        routeDirty |= ImGui::SliderFloat("##tierB", &m_settings.TierBDiv, 0.01f, 0.5f, "%.2f");
        colTiers.Row(I18n::Tr("set_min_target"));
        routeDirty |= ImGui::SliderFloat("##minTarget", &m_settings.MinTargetRuneshapeDiv, 0.01f, 2.0f, "%.2f");
        Tip(I18n::Tr("set_min_target_tip"));
        colTiers.Row(I18n::Tr("set_min_map_worth"));
        ImGui::SliderFloat("##minWorth", &m_settings.MinMapWorthDiv, 0.05f, 3.0f, "%.2f");
        Tip(I18n::Tr("set_min_map_worth_tip"));
        EndCard();

        ImGui::Spacing();

        // 3. Explosive Chain Card (Auto-calculate by default + collapsible manual override)
        BeginCard("##chain");
        Heading(ICON_FA_BOMB, I18n::Tr("set_chain_title"), I18n::Tr("set_chain_help"));
        routeDirty |= Check(I18n::Tr("set_auto_calc"), "autoCalc", &m_settings.AutoCalcParams,
                            I18n::Tr("set_auto_calc_tip"));
        routeDirty |= Check(I18n::Tr("set_auto_mods"), "autoMods", &m_settings.AutoApplyMapMods,
                            I18n::Tr("set_auto_mods_tip"));
        routeDirty |= Check(I18n::Tr("set_include_sleeping"), "includeSleeping", &m_settings.IncludeSleeping,
              I18n::Tr("set_include_sleeping_tip"));

        if (Disclosure(I18n::Tr("set_manual_adv"), "##manual_chain", &m_manualChainOpen)) {
            ImGui::BeginDisabled(m_settings.AutoCalcParams);
            const LabelColumn colChain({
                I18n::Tr("set_g_charges"), I18n::Tr("set_g_step"), I18n::Tr("set_g_radius"),
                I18n::Tr("set_n_charges"), I18n::Tr("set_n_step"), I18n::Tr("set_n_radius")
            });
            colChain.Row(I18n::Tr("set_g_charges"));
            routeDirty |= ImGui::SliderInt("##gCharges", &m_settings.GrandProfile.MaxCharges, 1, 25);
            colChain.Row(I18n::Tr("set_g_step"));
            routeDirty |= ImGui::SliderFloat("##gStep", &m_settings.GrandProfile.MaxStepDist, 50.0f, 240.0f, "%.0f");
            colChain.Row(I18n::Tr("set_g_radius"));
            routeDirty |= ImGui::SliderFloat("##gRad", &m_settings.GrandProfile.ExplosiveRadius, 25.0f, 130.0f, "%.0f");

            ImGui::Separator();
            colChain.Row(I18n::Tr("set_n_charges"));
            routeDirty |= ImGui::SliderInt("##nCharges", &m_settings.NormalProfile.MaxCharges, 1, 20);
            colChain.Row(I18n::Tr("set_n_step"));
            routeDirty |= ImGui::SliderFloat("##nStep", &m_settings.NormalProfile.MaxStepDist, 50.0f, 240.0f, "%.0f");
            colChain.Row(I18n::Tr("set_n_radius"));
            routeDirty |= ImGui::SliderFloat("##nRad", &m_settings.NormalProfile.ExplosiveRadius, 25.0f, 130.0f, "%.0f");
            ImGui::EndDisabled();
        }
        EndCard();

        ImGui::Spacing();

        // 4. Target Weights Card
        BeginCard("##weights");
        Heading(ICON_FA_SCALE_BALANCED, I18n::Tr("set_weights_title"), I18n::Tr("set_weights_help"));
        const LabelColumn colW({
            I18n::Tr("set_w_karui"), I18n::Tr("set_w_rare"), I18n::Tr("set_w_waystone"),
            I18n::Tr("set_w_strong"), I18n::Tr("set_w_curr"), I18n::Tr("set_w_relic"),
            I18n::Tr("set_w_other"), I18n::Tr("set_w_other_chest")
        });
        colW.Row(I18n::Tr("set_w_karui"));
        routeDirty |= ImGui::SliderFloat("##wKarui", &m_settings.WeightKaruiChest, 0.0f, 350.0f, "%.0f");
        colW.Row(I18n::Tr("set_w_rare"));
        routeDirty |= ImGui::SliderFloat("##wRare", &m_settings.WeightRareCurrency, 0.0f, 350.0f, "%.0f");
        colW.Row(I18n::Tr("set_w_waystone"));
        routeDirty |= ImGui::SliderFloat("##wWaystone", &m_settings.WeightWaystoneChest, 0.0f, 350.0f, "%.0f");
        colW.Row(I18n::Tr("set_w_strong"));
        routeDirty |= ImGui::SliderFloat("##wStrong", &m_settings.WeightStrongbox, 0.0f, 350.0f, "%.0f");
        colW.Row(I18n::Tr("set_w_curr"));
        routeDirty |= ImGui::SliderFloat("##wCurr", &m_settings.WeightCurrencyChest, 0.0f, 300.0f, "%.0f");
        colW.Row(I18n::Tr("set_w_relic"));
        routeDirty |= ImGui::SliderFloat("##wRelic", &m_settings.WeightRelic, 0.0f, 200.0f, "%.0f");
        colW.Row(I18n::Tr("set_w_other"));
        routeDirty |= ImGui::SliderFloat("##wOtherT", &m_settings.WeightOther, 0.0f, 200.0f, "%.0f");
        colW.Row(I18n::Tr("set_w_other_chest"));
        routeDirty |= ImGui::SliderFloat("##wOtherC", &m_settings.WeightOtherChest, 0.0f, 100.0f, "%.0f");
        EndCard();

        ImGui::Spacing();

        // 5. Visuals Card
        BeginCard("##visuals");
        Heading(ICON_FA_EYE, I18n::Tr("set_vis_title"), I18n::Tr("set_vis_help"));
        if (Check(I18n::Tr("set_show_win"), "showWin", &m_settings.ShowOverlayWindow))
            m_settings.Minimized = false;
        Check(I18n::Tr("set_auto_show"), "autoShow", &m_settings.AutoShowOnExpedition);
        Check(I18n::Tr("set_draw_map"), "drawMap", &m_settings.DrawRouteOnLargeMap);
        Check(I18n::Tr("set_draw_world"), "drawWorld", &m_settings.DrawRouteInWorld);
        Check(I18n::Tr("set_step_by_step"), "stepByStep", &m_settings.StepByStepGround,
              I18n::Tr("set_step_by_step_tip"));
        Check(I18n::Tr("set_draw_radii"), "drawRadii", &m_settings.DrawBlastRadii);
        Check(I18n::Tr("set_draw_targets"), "drawTargets", &m_settings.DrawTargetMarkers);
        Check(I18n::Tr("set_draw_rs_labels"), "drawRsLabels", &m_settings.DrawRuneshapeLabels);
        Check(I18n::Tr("set_rs_panel_hl"), "rsPanelHl", &m_settings.HighlightRuneshapePanel,
              I18n::Tr("set_rs_panel_hl_tip"));

        const LabelColumn colVis({ I18n::Tr("set_alpha"), I18n::Tr("set_hotkey") });
        colVis.Row(I18n::Tr("set_alpha"));
        ImGui::SliderFloat("##alpha", &m_settings.OverlayOpacity, 0.35f, 1.0f, "%.2f");
        colVis.Row(I18n::Tr("set_hotkey"));
        HotkeyCapture("##hotkey", &m_settings.ToggleHotkeyVk, I18n::Tr("set_hotkey_tip"));
        EndCard();

        if (routeDirty) {
            m_analyzer.InvalidateRoute();
        }
    }

    void DrawUI() override {
        if (!ctx()->ImGuiContext || !ctx()->Game.IsInGame() || ctx()->Game.IsTownOrHideout()) {
            ResetEncounter();
            SetSleepingScan(false);
            SetWantsInput(false);
            return;
        }
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));

        if (m_settings.ToggleHotkeyVk != 0 && !PluginUi::IsCapturingHotkey()) {
            const bool down = (GetAsyncKeyState(m_settings.ToggleHotkeyVk) & 0x8000) != 0;
            if (down && !m_hotkeyWasDown) {
                m_settings.ShowOverlayWindow = m_settings.Minimized || !m_settings.ShowOverlayWindow;
                m_settings.Minimized = false;
            }
            m_hotkeyWasDown = down;
        }

        SetSleepingScan(m_settings.IncludeSleeping);
        const auto now = std::chrono::steady_clock::now();
        const auto area = ctx()->Game.GetAreaChangeCounter();
        if (m_snapshot && area != m_snapshot->AreaChangeCounter) ResetEncounter();

        // Discard ground loot before the SDK reads paths and names. The local
        // player is supplied separately in the snapshot header.
        if (!m_snapshot || now >= m_nextScan || m_analyzer.NeedsUpdate()) {
            auto snap = ctx()->Game.GetSnapshot(std::nullopt, [](const EntityInfoAbi& e) {
                return e.is_valid && e.entity_type != PSDK_ENTITY_TYPE_ITEM && e.entity_type != PSDK_ENTITY_TYPE_PLAYER;
            });
            if (snap.State != PluginSDK::GameState::InGame || snap.IsTown || snap.IsHideout ||
                snap.AreaChangeCounter != area || !snap.Player.IsValid ||
                !ctx()->Game.IsInGame() || ctx()->Game.GetAreaChangeCounter() != area) {
                ResetEncounter();
                SetSleepingScan(false);
                SetWantsInput(false);
                return;
            }
            if (!m_walkable.Valid() && (m_analyzer.LastPlan().canPlan ||
                std::any_of(snap.Entities.begin(), snap.Entities.end(), [](const auto& e) {
                    return e.IsValid && (e.EntityType == PluginSDK::EntityType::ExpeditionMarker ||
                                         e.Path.find(L"ExpeditionDetonator") != std::wstring::npos);
                }))) {
                m_walkable = ExpRouter::WalkGridView::Capture(ctx()->Terrain);
            }
            const auto& current = m_analyzer.Update(snap, ctx(), m_ninja, m_settings, m_walkable, false,
                                                      m_showDiagEntities || m_logRequested);
            if (!ctx()->Game.IsInGame() || ctx()->Game.GetAreaChangeCounter() != area) {
                ResetEncounter();
                SetWantsInput(false);
                SetSleepingScan(false);
                return;
            }
            // Slow host reads must not consume the cooldown and trigger a
            // fresh enumeration every frame. Release entity buffers first.
            decltype(snap.Entities){}.swap(snap.Entities);
            m_snapshot = std::move(snap);
            const auto done = std::chrono::steady_clock::now();
            const auto cost = std::chrono::duration_cast<std::chrono::milliseconds>(done - now);
            m_nextScan = done + std::clamp(cost * 3, std::chrono::milliseconds(current.canPlan ? 80 : 250),
                                            std::chrono::milliseconds(500));
        }
        m_analyzer.PollRoute();
        const auto& plan = m_analyzer.LastPlan();
        const auto& snap = *m_snapshot;
        if (plan.hasExpedition || !plan.runeshapes.empty()) {
            m_areaHadExpedition = true;
        }
        if (plan.hasExpedition && !m_analyzer.Searching() &&
            (m_logRequested || (m_showDiagEntities && m_analyzer.PlanVersion() != m_lastLoggedVersion && now >= m_nextLog))) {
            m_logRequested = false;
            m_lastLoggedVersion = m_analyzer.PlanVersion();
            m_nextLog = now + std::chrono::seconds(2);
            WriteDebugLog(plan);
        }
        if (m_settings.HighlightRuneshapePanel) {
            const bool allowProbe = std::chrono::steady_clock::now() - now < std::chrono::milliseconds(8);
            const bool fastDiscover = m_areaHadExpedition || plan.hasExpedition || !plan.runeshapes.empty();
            if (auto* bg = ImGui::GetBackgroundDrawList()) {
                DrawRuneshapePanelPrices(bg, allowProbe, fastDiscover);
            }
        }
        const bool hasPanelCombos = !m_sortedCombos.empty();
        if (!plan.hasExpedition && !hasPanelCombos) {
            SetWantsInput(false);
            return;
        }

        if (plan.hasExpedition) {
            if (m_settings.AutoShowOnExpedition && m_lastAutoShownArea != snap.AreaChangeCounter) {
                m_lastAutoShownArea = snap.AreaChangeCounter;
                m_settings.ShowOverlayWindow = true;
            }

            ImDrawList* bg = ImGui::GetBackgroundDrawList();
            if (bg) {
                if (m_settings.DrawRouteOnLargeMap && ctx()->Render.GetLargeMapTransform().IsVisible) {
                    DrawLargeMapOverlay(bg, snap, plan);
                }
                // Sleeping entities and a previous chain are never evidence that
                // the player is currently placing a charge.
                if (m_settings.DrawRouteInWorld && plan.canPlan && plan.hasIndicator) {
                    DrawWorldOverlay(bg, plan);
                }
            }
        }

        if (m_settings.ShowOverlayWindow) {
            DrawPlannerWindow(plan);
        } else {
            SetWantsInput(false);
        }
    }

private:
    PlannerSettings               m_settings;
    NinjaPricerClient             m_ninja;
    ExpRouter::ExpeditionAnalyzer m_analyzer;
    ExpRouter::WalkGridView m_walkable;

    bool     m_sleepingScanActive = false;
    bool     m_wantsInputActive   = false;
    bool     m_hotkeyWasDown      = false;
    bool     m_manualChainOpen    = false;
    uint64_t m_lastAutoShownArea  = 0xFFFFFFFFFFFFFFFFull;
    uint64_t m_lastLoggedVersion  = 0;
    std::optional<PluginSDK::Snapshot> m_snapshot;
    std::chrono::steady_clock::time_point m_nextScan{}, m_nextLog{};

    bool     m_areaHadExpedition  = false;
    void ResetEncounter() {
        if (!m_snapshot && !m_walkable.Valid() && !m_analyzer.LastPlan().hasExpedition &&
            !m_areaHadExpedition && !m_rsWindowAddr && !m_rsListAddr && m_panelRows.empty()) return;
        m_snapshot.reset();
        m_analyzer.ResetArea(0);
        m_walkable = {};
        m_lastAutoShownArea = ~uint64_t{0};
        m_areaHadExpedition = false;
        m_rsWindowAddr = m_rsListAddr = 0;
        m_rsScan = {};
        m_panelRows.clear();
        m_sortedCombos.clear();
        m_bestRow = -1;
        m_panelList = 0;
        m_hasPanelClip = false;
        m_nextPanelProbe = m_nextPanelRead = {};
        m_logRequested = false;
        m_lastRsDiscover = {};
    }
    bool     m_showDiagEntities   = false;
    bool     m_logRequested       = false;

    // In-game "Runeshape Combinations" UI panel overlay cache
    struct CurrencyTex {
        ID3D11ShaderResourceView* srv   = nullptr;
        ImTextureID               id    = 0;
        int                       w     = 0;
        int                       h     = 0;
        bool                      valid = false;
    };
    void*       m_lastD3DDevice = nullptr;
    CurrencyTex m_currencyTex[3]{};      // 0 = Divine, 1 = Chaos, 2 = Exalted
    bool        m_currencyTexTried[3]{};

    void LoadCurrencyTexture(int idx) {
        if (!ctx() || !ctx()->D3DDevice) return;
        auto* device = static_cast<ID3D11Device*>(ctx()->D3DDevice);

        static const wchar_t* kFiles[3]    = { L"Divine Orb.png", L"Chaos Orb.png", L"Exalted Orb.png" };
        static const wchar_t* kOldFiles[3] = { L"divine.png",     L"chaos.png",     L"exalted.png" };

        wchar_t exePath[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) return;
        const std::filesystem::path folder = std::filesystem::path(exePath).parent_path()
            / L"Resources" / L"currency" / L"poe2";

        std::ifstream f(folder / kFiles[idx], std::ios::binary);
        if (!f.is_open()) f.open(folder / kOldFiles[idx], std::ios::binary);
        if (!f.is_open()) return;

        f.seekg(0, std::ios::end);
        const std::streamoff sz = f.tellg();
        if (sz <= 0 || sz > 8 * 1024 * 1024) return;
        f.seekg(0, std::ios::beg);
        std::vector<unsigned char> bytes(static_cast<size_t>(sz));
        if (!f.read(reinterpret_cast<char*>(bytes.data()), sz)) return;

        int w = 0, h = 0;
        unsigned char* data = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, nullptr, 4);
        if (!data) return;

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width              = static_cast<UINT>(w);
        desc.Height             = static_cast<UINT>(h);
        desc.MipLevels          = 1;
        desc.ArraySize          = 1;
        desc.Format             = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count   = 1;
        desc.Usage              = D3D11_USAGE_DEFAULT;
        desc.BindFlags          = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem     = data;
        init.SysMemPitch = static_cast<UINT>(w * 4);

        ID3D11Texture2D* tex = nullptr;
        HRESULT hr = device->CreateTexture2D(&desc, &init, &tex);
        stbi_image_free(data);
        if (FAILED(hr) || !tex) return;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format                    = desc.Format;
        srvDesc.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels       = 1;

        ID3D11ShaderResourceView* srv = nullptr;
        hr = device->CreateShaderResourceView(tex, &srvDesc, &srv);
        tex->Release();
        if (FAILED(hr) || !srv) return;

        m_currencyTex[idx].srv   = srv;
        m_currencyTex[idx].id    = reinterpret_cast<ImTextureID>(srv);
        m_currencyTex[idx].w     = w;
        m_currencyTex[idx].h     = h;
        m_currencyTex[idx].valid = true;
    }

    const CurrencyTex* GetCurrencyTex(int idx) {
        if (idx < 0 || idx > 2 || !ctx()) return nullptr;
        if (ctx()->D3DDevice != m_lastD3DDevice) {
            ReleaseCurrencyTextures();
            m_lastD3DDevice = ctx()->D3DDevice;
        }
        if (!m_currencyTexTried[idx]) {
            m_currencyTexTried[idx] = true;
            LoadCurrencyTexture(idx);
        }
        return m_currencyTex[idx].valid ? &m_currencyTex[idx] : nullptr;
    }

    void ReleaseCurrencyTextures() {
        for (int i = 0; i < 3; ++i) {
            if (m_currencyTex[i].srv) m_currencyTex[i].srv->Release();
            m_currencyTex[i] = CurrencyTex{};
            m_currencyTexTried[i] = false;
        }
    }

    uintptr_t m_rsWindowAddr = 0;
    uintptr_t m_rsListAddr   = 0;
    uint64_t  m_rsAreaCounter = 0;
    std::chrono::steady_clock::time_point m_lastRsDiscover{};
    std::chrono::steady_clock::time_point m_lastRsTexts{};
    uint64_t  m_rsTextsLang = 0;
    std::vector<std::string> m_rsTitles;
    std::vector<std::string> m_rsTemplates;

    void RefreshRsTexts() {
        const auto now = std::chrono::steady_clock::now();
        const uint64_t langRev = ctx()->Lang.GameLanguage().revision;
        if (!m_rsTitles.empty() && langRev == m_rsTextsLang &&
            (now - m_lastRsTexts) < std::chrono::seconds(2)) return;
        m_lastRsTexts = now;
        m_rsTextsLang = langRev;
        const std::string title = ctx()->Lang.GameString(std::string(NinjaRuneshape::kTitleId).c_str());
        const std::string label = ctx()->Lang.GameString(std::string(NinjaRuneshape::kLabelId).c_str());
        m_rsTitles    = NinjaRuneshape::Candidates(title, NinjaRuneshape::kEnglishTitle);
        m_rsTemplates = NinjaRuneshape::Candidates(label, NinjaRuneshape::kEnglishTemplate);
    }

    uintptr_t GetRsRowLabel(uintptr_t row) const {
        if (!row) return 0;
        for (uintptr_t c : ctx()->Ui.GetChildren(row)) {
            if (c && !ctx()->Ui.GetStringId(c).empty()) return c;
        }
        return 0;
    }

    bool RsRowHasSymbol(uintptr_t row) const {
        if (!row) return false;
        for (uintptr_t c : ctx()->Ui.GetChildren(row)) {
            if (!c) continue;
            const auto e = ctx()->Ui.Read(c);
            if (e.Valid && e.UnscaledWidth >= 30.0f && e.UnscaledWidth <= 80.0f &&
                e.UnscaledHeight >= 30.0f && e.UnscaledHeight <= 80.0f) {
                return true;
            }
        }
        return false;
    }

    struct PanelScan {
        uintptr_t root = 0, window = 0;
        size_t head = 0;
        std::vector<uintptr_t> queue;
        std::unordered_set<uintptr_t> seen;

        void Begin(uintptr_t node) {
            head = 0;
            queue = {node};
            seen.clear();
            seen.insert(node);
        }
    };
    PanelScan m_rsScan;

    // Both discovery passes used to walk up to 20,000 host UI nodes in one
    // DrawUI call. Resume the same traversal on later frames instead.
    uintptr_t FindRuneshapeList(bool fastDiscover) {
        using namespace std::chrono;
        const auto now = steady_clock::now();
        if (m_rsListAddr) {
            if (ctx()->Ui.IsVisible(m_rsWindowAddr))
                return m_rsListAddr;
            m_rsWindowAddr = m_rsListAddr = 0;
            m_lastRsDiscover = {};
        }
        auto& scan = m_rsScan;
        if (!scan.root) {
            const auto cooldown = fastDiscover ? milliseconds(800) : milliseconds(5000);
            if (now - m_lastRsDiscover < cooldown) return 0;
            m_lastRsDiscover = now;
            const auto hud = ctx()->Ui.GetUiRoot();
            if (!hud) return 0;
            scan.root = ctx()->Ui.Read(hud).ParentAddress;
            if (!scan.root) return 0;
            RefreshRsTexts();
            scan.Begin(scan.root);
        }
        if (scan.window && !ctx()->Ui.IsVisible(scan.window)) {
            scan = {};
            m_lastRsDiscover = now;
            return 0;
        }
        const auto deadline = now + milliseconds(2);
        for (int n = 0; n < 128 && scan.head < scan.queue.size(); ++n) {
            if (steady_clock::now() >= deadline) return 0;
            const auto node = scan.queue[scan.head++];
            if (!scan.window && node != scan.root && !ctx()->Ui.IsVisible(node)) continue;
            const auto id = ctx()->Ui.GetStringId(node);
            if (!scan.window && !id.empty() && NinjaRuneshape::TitleMatches(id, m_rsTitles)) {
                scan.window = node;
                for (int i = 0; i < 16; ++i) {
                    const auto parent = ctx()->Ui.Read(scan.window).ParentAddress;
                    if (!parent || parent == scan.root) break;
                    scan.window = parent;
                }
                if (!ctx()->Ui.IsVisible(scan.window)) {
                    scan = {};
                    m_lastRsDiscover = now;
                    return 0;
                }
                scan.Begin(scan.window);
                continue;
            }
            if (scan.window && !id.empty()) {
                int qty = 0;
                std::string name;
                if (NinjaRuneshape::ParseReward(id, m_rsTitles, m_rsTemplates, qty, name)) {
                    const auto row = ctx()->Ui.Read(node).ParentAddress;
                    const auto list = row ? ctx()->Ui.Read(row).ParentAddress : 0;
                    if (list && RsRowHasSymbol(row) && ctx()->Ui.IsVisible(scan.window)) {
                        m_rsWindowAddr = scan.window;
                        m_rsListAddr = list;
                        scan = {};
                        return list;
                    }
                }
            }
            for (const auto child : ctx()->Ui.GetChildren(node)) {
                if (scan.queue.size() >= (scan.window ? 8000u : 20000u)) break;
                if (child && scan.seen.insert(child).second) scan.queue.push_back(child);
            }
        }
        if (scan.head == scan.queue.size()) {
            scan = {};
            m_lastRsDiscover = now;
        }
        return 0;
    }

    void DrawRuneshapePanelPrices(ImDrawList* dl, bool allowProbe, bool fastDiscover) {
        if (m_analyzer.CurrentAreaCounter() != m_rsAreaCounter) {
            m_rsAreaCounter = m_analyzer.CurrentAreaCounter();
            m_rsScan = {};
            m_lastRsDiscover = {};
            m_rsWindowAddr  = 0;
            m_rsListAddr    = 0;
            m_panelRows.clear();
            m_sortedCombos.clear();
            m_bestRow = -1;
            m_panelList = 0;
            m_hasPanelClip = false;
        }
        using namespace std::chrono;
        const auto start = steady_clock::now();
        if (allowProbe && start >= m_nextPanelProbe) {
            const uintptr_t listAddr = FindRuneshapeList(fastDiscover);
            if (!listAddr) {
                m_panelRows.clear();
                m_sortedCombos.clear();
                m_bestRow = -1;
                m_panelList = 0;
                m_hasPanelClip = false;
            } else if (start >= m_nextPanelRead || m_panelList != listAddr) {
                m_panelList = listAddr;
                ReadPanelRows(listAddr);
                m_nextPanelRead = steady_clock::now() + milliseconds(120);
            }
            // Host UI reads can stall independently of the entity scan. Back
            // off expensive probes even if plans keep changing while placing.
            const auto done = steady_clock::now();
            const auto cost = duration_cast<milliseconds>(done-start);
            m_nextPanelProbe = done + (cost >= milliseconds(5) ?
                std::min(cost*3,milliseconds(400)) : milliseconds(0));
        }
        if (!m_panelRows.empty()) DrawPanelRows(dl, m_panelRows, m_bestRow);
    }

    struct RowItem {
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        float totalDiv   = 0.0f;
        float totalEx    = 0.0f;
        float totalChaos = 0.0f;
        bool  priced     = false;
        std::string label;
    };
    std::vector<RowItem> m_panelRows;
    std::vector<PlannerUi::PanelCombo> m_sortedCombos;
    int m_bestRow = -1;
    std::vector<std::pair<std::string, int>> m_panelRewards;
    std::unordered_map<int, std::string> m_rowBadges; // row -> RuneFinale advice
    std::string RowBadge(int row) const {
        const auto it = m_rowBadges.find(row);
        return it == m_rowBadges.end() ? "BEST" : it->second;
    }
    uintptr_t m_panelList = 0;
    bool  m_hasPanelClip = false;
    float m_panelClipX0 = 0.0f, m_panelClipY0 = 0.0f, m_panelClipX1 = 0.0f, m_panelClipY1 = 0.0f;
    std::chrono::steady_clock::time_point m_nextPanelRead{}, m_nextPanelProbe{};

    void ReadPanelRows(uintptr_t listAddr) {
        auto& rows = m_panelRows;
        rows.clear();
        m_bestRow = -1;
        m_hasPanelClip = false;

        const auto screen = ctx()->Game.GetScreenSize();
        if (screen.Width > 0.0f && screen.Height > 0.0f) {
            float cx0 = 0.0f, cy0 = 0.0f;
            float cx1 = screen.Width, cy1 = screen.Height;
            uintptr_t node = listAddr;
            bool anyRect = false;
            for (int i = 0; node && i < 8; ++i) {
                float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
                if (ctx()->Ui.ComputeScreenRect(node, x, y, w, h) && w > 1.0f && h > 1.0f) {
                    cx0 = (std::max)(cx0, x);
                    cy0 = (std::max)(cy0, y);
                    cx1 = (std::min)(cx1, x + w);
                    cy1 = (std::min)(cy1, y + h);
                    anyRect = true;
                }
                if (node == m_rsWindowAddr) break;
                node = ctx()->Ui.Read(node).ParentAddress;
            }
            if (anyRect && cx1 > cx0 && cy1 > cy0) {
                m_hasPanelClip = true;
                m_panelClipX0 = cx0;
                m_panelClipY0 = cy0;
                m_panelClipX1 = cx1;
                m_panelClipY1 = cy1;
            }
        }

        const auto& plan = m_analyzer.LastPlan();
        const bool useStackingMatch = plan.stacking && std::any_of(
            plan.runeshapes.begin(), plan.runeshapes.end(),
            [](const auto& rs) { return !rs.completed && !rs.ignored && !rs.rewards.empty(); });
        const ExpRouter::PricedReward* bestRecipe = nullptr;
        auto& panelRewards = m_panelRewards;
        panelRewards.clear();
        int bestPriceRow = -1;
        float bestDiv = 0.0f;
        float bestChaos = 0.0f;

        RefreshRsTexts();
        const float chaosPerDiv = m_ninja.ChaosPerDiv(ctx());
        const float exaltPerDiv = m_ninja.ExaltPerDiv(ctx());

        for (uintptr_t row : ctx()->Ui.GetChildren(listAddr)) {
            if (rows.size() >= 256) break;
            if (!row || !ctx()->Ui.IsVisible(row)) continue;
            const uintptr_t lbl = GetRsRowLabel(row);
            if (!lbl) continue;
            const std::string text = ctx()->Ui.GetStringId(lbl);
            int qty = 0;
            std::string name;
            if (!NinjaRuneshape::ParseReward(text, m_rsTitles, m_rsTemplates, qty, name)) {
                // Skill rewards have no price, but RuneFinale can still recommend one.
                if (!plan.finaleMode || text.rfind("Skill:", 0) != 0) continue;
                qty = 1;
                name = text;
            }

            float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
            if (!ctx()->Ui.ComputeScreenRect(row, rx, ry, rw, rh) || rw <= 10.0f || rh <= 5.0f) continue;

            RowItem item;
            item.x = rx; item.y = ry; item.w = rw; item.h = rh;
            item.label = std::to_string(qty) + "x " + name;
            const auto lk = m_ninja.Lookup(name, ctx());
            if (lk.found) {
                item.priced     = true;
                item.totalDiv   = lk.unitDiv * static_cast<float>(qty);
                item.totalChaos = (lk.unitChaos > 0.0f)
                    ? (lk.unitChaos * static_cast<float>(qty))
                    : (item.totalDiv * chaosPerDiv);
                item.totalEx    = (exaltPerDiv > 0.0f) ? (item.totalDiv * exaltPerDiv) : 0.0f;
                if ((item.totalDiv > 0.0f || item.totalChaos > 0.0f) &&
                    (item.totalDiv > bestDiv || (item.totalDiv == bestDiv && item.totalChaos > bestChaos))) {
                    bestDiv = item.totalDiv;
                    bestChaos = item.totalChaos;
                    bestPriceRow = static_cast<int>(rows.size());
                }
            }
            if (useStackingMatch) {
                // A price-only BEST badge conflicts with the selected preset.
                // Only recommend unambiguous rows that match a resolved recipe.
                const ExpRouter::PricedReward* match = nullptr;
                bool ambiguous = false;
                for (const auto& rs : plan.runeshapes) {
                    if (rs.completed || rs.ignored) continue;
                    for (const auto& reward : rs.rewards) {
                        if (reward.count != qty || reward.name != name) continue;
                        if (match && (match->propagatingRunes != reward.propagatingRunes ||
                                      match->comboWeight != reward.comboWeight)) ambiguous = true;
                        match = &reward;
                    }
                }
                if (!ambiguous && match && (!bestRecipe || ExpRouter::BetterRecipe(*match, *bestRecipe, true))) {
                    bestRecipe = match;
                    m_bestRow = static_cast<int>(rows.size());
                }
            }
            panelRewards.emplace_back(name, qty);
            rows.push_back(std::move(item));
        }
        if (!useStackingMatch) m_bestRow = bestPriceRow;
        m_rowBadges.clear();
        if (plan.finaleMode) {
            const auto picks = ExpRouter::MatchPanelRecipes(plan, panelRewards);
            for (const auto& pick : picks) {
                const auto& rs = plan.runeshapes[pick.station];
                const auto& runes = rs.rewards.front().propagatingRunes;
                auto& badge = m_rowBadges[pick.row];
                badge += badge.empty() ? "PICK " : ", ";
                badge += rs.finale ? "END" : "#" + std::to_string(rs.order);
                if (!rs.finale && !runes.empty()) badge += " " + runes;
            }
            if (!picks.empty()) m_bestRow = picks.front().row;
            else if (useStackingMatch) m_bestRow = -1; // a guessed badge would mislead
        }
        m_sortedCombos.clear();
        if (rows.empty()) {
            m_rsWindowAddr = m_rsListAddr = 0;
            m_hasPanelClip = false;
        } else {
            m_sortedCombos.reserve(rows.size());
            for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
                const auto& r = rows[i];
                m_sortedCombos.push_back({ r.label, r.totalDiv, r.totalChaos, r.priced, i == m_bestRow });
            }
            PlannerUi::Panel::SortCombos(m_sortedCombos);
        }
    }

    void DrawPanelRows(ImDrawList* dl, const std::vector<RowItem>& rows, int bestIdx) {
        auto inViewport = [&](const RowItem& r) {
            if (!m_hasPanelClip) return true;
            const float cx = r.x + r.w * 0.5f;
            const float cy = r.y + r.h * 0.5f;
            return cx >= m_panelClipX0 && cx <= m_panelClipX1 &&
                   cy >= m_panelClipY0 && cy <= m_panelClipY1;
        };

        // Align all price pills into one clean vertical column to the right of the rows
        float colX = 0.0f;
        bool hasVisible = false;
        for (const auto& r : rows) {
            if (!inViewport(r)) continue;
            colX = (std::max)(colX, r.x + r.w + 10.0f);
            hasVisible = true;
        }
        if (!hasVisible) {
            if (!m_hasPanelClip) return;
            colX = m_panelClipX1 + 10.0f;
        }

        const float lineH = ImGui::GetTextLineHeight();
        const float iconSz = lineH;
        const float rowGap = 2.0f;
        const CurrencyTex* texDiv = GetCurrencyTex(0);
        const CurrencyTex* texCh  = GetCurrencyTex(1);
        const CurrencyTex* texEx  = GetCurrencyTex(2);

        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            const auto& r = rows[i];
            if (!inViewport(r)) continue;
            const bool isBest = i == bestIdx || m_rowBadges.contains(i);

            if (isBest) {
                // Soft emerald glow + crisp border + left accent bar on the winning row
                dl->AddRectFilled(
                    ImVec2(r.x - 1.0f, r.y - 1.0f),
                    ImVec2(r.x + r.w + 1.0f, r.y + r.h + 1.0f),
                    IM_COL32(60, 220, 105, 28), 5.0f);
                dl->AddRect(
                    ImVec2(r.x - 1.0f, r.y - 1.0f),
                    ImVec2(r.x + r.w + 1.0f, r.y + r.h + 1.0f),
                    IM_COL32(80, 240, 120, 235), 5.0f, 0, 2.2f);
                dl->AddRectFilled(
                    ImVec2(r.x - 1.0f, r.y + 3.0f),
                    ImVec2(r.x + 4.0f, r.y + r.h - 3.0f),
                    IM_COL32(80, 245, 125, 255), 2.0f);
            }

            // Stack 3 lines vertically in column:
            //   [div icon] 0.94
            //   [chaos icon] 25
            //   [ex icon] 142
            struct LineItem {
                const CurrencyTex* tex;
                const char*        fallbackTag;
                std::string        valStr;
                ImU32              col;
            };
            std::vector<LineItem> lines;

            if (r.priced) {
                char bDiv[24], bCh[24], bEx[24];
                if (r.totalDiv >= 0.10f) std::snprintf(bDiv, sizeof(bDiv), "%.2f", r.totalDiv);
                else                     std::snprintf(bDiv, sizeof(bDiv), "%.3f", r.totalDiv);

                if (r.totalChaos >= 10.0f) std::snprintf(bCh, sizeof(bCh), "%.0f", r.totalChaos);
                else                       std::snprintf(bCh, sizeof(bCh), "%.1f", r.totalChaos);

                if (r.totalEx >= 10.0f)      std::snprintf(bEx, sizeof(bEx), "%.0f", r.totalEx);
                else if (r.totalEx >= 0.1f)  std::snprintf(bEx, sizeof(bEx), "%.1f", r.totalEx);
                else                         std::snprintf(bEx, sizeof(bEx), "%.2f", r.totalEx);

                lines.push_back({ texDiv, "div", bDiv, IM_COL32(250, 205, 95, 255) });
                if (r.totalChaos > 0.0f) {
                    lines.push_back({ texCh, "c", bCh, IM_COL32(230, 180, 130, 255) });
                }
                if (r.totalEx > 0.0f) {
                    lines.push_back({ texEx, "ex", bEx, IM_COL32(150, 210, 255, 255) });
                }
            } else {
                lines.push_back({ nullptr, "", "?", IM_COL32(150, 155, 165, 210) });
            }

            float maxLineW = 0.0f;
            for (const auto& ln : lines) {
                const float iconW = ln.tex ? (iconSz + 5.0f)
                                           : (ln.fallbackTag[0] ? (ImGui::CalcTextSize(ln.fallbackTag).x + 6.0f) : 0.0f);
                const float w = iconW + ImGui::CalcTextSize(ln.valStr.c_str()).x;
                maxLineW = (std::max)(maxLineW, w);
            }

            const float padX = 9.0f;
            const float padY = 5.0f;
            const float pillW = padX * 2.0f + maxLineW;
            const float contentH = static_cast<float>(lines.size()) * lineH +
                                   static_cast<float>(lines.size() - 1) * rowGap;
            const float pillH = padY * 2.0f + contentH;
            const float by = r.y + (r.h - pillH) * 0.5f;
            const ImVec2 bmin(colX, by);
            const ImVec2 bmax(colX + pillW, by + pillH);

            dl->AddRectFilled(bmin, bmax,
                              isBest ? IM_COL32(16, 44, 24, 240) : IM_COL32(16, 18, 24, 226), 6.0f);
            dl->AddRect(bmin, bmax,
                        isBest ? IM_COL32(80, 240, 120, 245) : IM_COL32(90, 96, 115, 175),
                        6.0f, 0, isBest ? 1.8f : 1.0f);

            float curY = by + padY;
            for (const auto& ln : lines) {
                float curX = colX + padX;
                if (ln.tex) {
                    const float aspect = (ln.tex->h > 0) ? (static_cast<float>(ln.tex->w) / static_cast<float>(ln.tex->h)) : 1.0f;
                    const float iw = iconSz * aspect;
                    dl->AddImage(ln.tex->id, ImVec2(curX, curY), ImVec2(curX + iw, curY + iconSz));
                    curX += iw + 5.0f;
                } else if (ln.fallbackTag[0]) {
                    dl->AddText(ImVec2(curX, curY), ln.col, ln.fallbackTag);
                    curX += ImGui::CalcTextSize(ln.fallbackTag).x + 6.0f;
                }
                dl->AddText(ImVec2(curX, curY), ln.col, ln.valStr.c_str());
                curY += lineH + rowGap;
            }

            if (isBest) {
                const std::string badgeText = RowBadge(i);
                const char* bestBadge = badgeText.c_str();
                const ImVec2 bsz = ImGui::CalcTextSize(bestBadge);
                const float bw = bsz.x + 12.0f;
                const float bh = lineH + 4.0f;
                const ImVec2 pmin(bmax.x + 6.0f, r.y + (r.h - bh) * 0.5f);
                const ImVec2 pmax(pmin.x + bw, pmin.y + bh);
                dl->AddRectFilled(pmin, pmax, IM_COL32(65, 215, 105, 240), 4.0f);
                dl->AddText(ImVec2(pmin.x + 6.0f, pmin.y + 2.0f), IM_COL32(10, 24, 14, 255), bestBadge);
            }
        }

        if (m_hasPanelClip && bestIdx >= 0 && bestIdx < static_cast<int>(rows.size()) && !inViewport(rows[bestIdx])) {
            const auto& br = rows[bestIdx];
            const bool isAbove = (br.y + br.h * 0.5f) < m_panelClipY0;
            std::string priceStr;
            if (br.priced) {
                char buf[32];
                if (br.totalDiv >= 0.01f) std::snprintf(buf, sizeof(buf), "%.2f div", br.totalDiv);
                else if (br.totalChaos > 0.0f) std::snprintf(buf, sizeof(buf), "%.1f c", br.totalChaos);
                else std::snprintf(buf, sizeof(buf), "%.3f div", br.totalDiv);
                priceStr = buf;
            }
            const std::string text = priceStr.empty()
                ? (RowBadge(bestIdx) + "  " + br.label)
                : (RowBadge(bestIdx) + "  " + br.label + "  (" + priceStr + ")");
            const ImVec2 tsz = ImGui::CalcTextSize(text.c_str());
            const float padX = 10.0f;
            const float padY = 5.0f;
            const float triW = 9.0f;
            const float gap = 6.0f;
            const float pillW = padX * 2.0f + triW + gap + tsz.x;
            const float pillH = padY * 2.0f + lineH;
            const float px = (std::max)(m_panelClipX0, m_panelClipX1 - pillW);
            const float py = isAbove ? (m_panelClipY0 - pillH - 6.0f) : (m_panelClipY1 + 6.0f);
            const float clampedPy = std::clamp(py, 4.0f, (std::max)(4.0f, ImGui::GetIO().DisplaySize.y - pillH - 4.0f));
            const ImVec2 pmin(px, clampedPy);
            const ImVec2 pmax(px + pillW, clampedPy + pillH);
            dl->AddRectFilled(pmin, pmax, IM_COL32(16, 44, 24, 242), 6.0f);
            dl->AddRect(pmin, pmax, IM_COL32(80, 240, 120, 245), 6.0f, 0, 1.8f);
            const float cx = pmin.x + padX + triW * 0.5f;
            const float cy = pmin.y + pillH * 0.5f;
            const ImU32 arrowCol = IM_COL32(80, 245, 125, 255);
            if (isAbove) {
                dl->AddTriangleFilled(ImVec2(cx, cy - 4.0f), ImVec2(cx - 4.5f, cy + 3.5f), ImVec2(cx + 4.5f, cy + 3.5f), arrowCol);
            } else {
                dl->AddTriangleFilled(ImVec2(cx, cy + 4.0f), ImVec2(cx - 4.5f, cy - 3.5f), ImVec2(cx + 4.5f, cy - 3.5f), arrowCol);
            }
            dl->AddText(ImVec2(pmin.x + padX + triW + gap, pmin.y + padY), IM_COL32(120, 255, 150, 255), text.c_str());
        }
    }

    void WriteDebugLog(const ExpRouter::PlanResult& plan) {
        const std::string text = ExpRouter::FormatDebugLog(plan, m_settings) +
                                 ExpRouter::FormatPanelLog(plan, m_panelRewards);
        const std::filesystem::path logPath = DirectoryPath() / "config" / "route_debug.log";
        std::error_code ec;
        std::filesystem::create_directories(logPath.parent_path(), ec);
        std::ofstream out(logPath, std::ios::binary | std::ios::trunc);
        if (out.is_open()) {
            out << text;
        }
        char summary[256];
        std::snprintf(summary, sizeof(summary),
                      "ExpeditionPlanner: area=%s det=%d rs=%zu targets=%zu route=%zu mode=%s div=%.2f",
                      plan.areaName.c_str(),
                      plan.hasDetonator ? 1 : 0,
                      plan.runeshapes.size(),
                      plan.targets.size(),
                      plan.route.size(),
                      plan.targetingRuneshape ? "RS+Loot" : "LootOnly",
                      plan.totalRouteDiv);
        ctx()->Log.Info(summary);
    }

    void SetSleepingScan(bool enable) {
        if (enable == m_sleepingScanActive) return;
        m_sleepingScanActive = enable;
        ctx()->Overlay.SetEntityScanFlags(enable ? PluginSDK::EntityScan::IncludeSleeping : 0);
    }

    void SetWantsInput(bool enable) {
        if (enable == m_wantsInputActive) return;
        m_wantsInputActive = enable;
        ctx()->Overlay.SetWantsOverlayInput(enable);
    }

    static std::string FormatFloat(float v, int dec) {
        char buf[32];
        if (dec == 2) std::snprintf(buf, sizeof(buf), "%.2f", v);
        else if (dec == 1) std::snprintf(buf, sizeof(buf), "%.1f", v);
        else std::snprintf(buf, sizeof(buf), "%.0f", v);
        return buf;
    }

    static ImVec4 TierColor(ExpRouter::Tier t) {
        switch (t) {
            case ExpRouter::Tier::S:     return ImVec4(1.00f, 0.80f, 0.15f, 1.0f);
            case ExpRouter::Tier::A:     return ImVec4(0.85f, 0.35f, 1.00f, 1.0f);
            case ExpRouter::Tier::B:     return ImVec4(0.30f, 0.80f, 1.00f, 1.0f);
            default:                     return ImVec4(0.60f, 0.60f, 0.60f, 1.0f);
        }
    }

    static ImU32 TierColorU32(ExpRouter::Tier t, uint8_t alpha = 255) {
        const ImVec4 c = TierColor(t);
        return IM_COL32(
            static_cast<int>(c.x * 255.0f),
            static_cast<int>(c.y * 255.0f),
            static_cast<int>(c.z * 255.0f),
            alpha);
    }

    PlannerUi::WindowState m_panelState;
    RuneIcons m_icons;

    void DrawPlannerWindow(const ExpRouter::PlanResult& plan) {
        m_icons.BeginFrame(ctx()->D3DDevice);
        PlannerUi::Panel panel{m_panelState, m_settings, m_analyzer, plan, m_ninja,
                               [this](int id) { return m_icons.Get(id); }, m_showDiagEntities, m_logRequested,
                               m_sortedCombos};
        SetWantsInput(panel.Draw());
    }

    void DrawLargeMapOverlay(ImDrawList* dl, const PluginSDK::Snapshot& snap, const ExpRouter::PlanResult& plan) {
        const float playerZ = snap.Player.IsValid ? snap.Player.TerrainHeight : 0.0f;

        auto toMap = [&](float gx, float gy, float gz, ImVec2& out) -> bool {
            return ctx()->Render.GridToLargeMap(gx, gy, gz - playerZ, out.x, out.y);
        };

        float pxPerGrid = 1.0f;
        {
            ImVec2 p0, px, py;
            const float rx = snap.Player.IsValid ? snap.Player.GridPositionX : plan.startX;
            const float ry = snap.Player.IsValid ? snap.Player.GridPositionY : plan.startY;
            if (toMap(rx, ry, playerZ, p0) &&
                toMap(rx + 20.0f, ry, playerZ, px) &&
                toMap(rx, ry + 20.0f, playerZ, py)) {
                const float d1 = std::hypot(px.x - p0.x, px.y - p0.y) / 20.0f;
                const float d2 = std::hypot(py.x - p0.x, py.y - p0.y) / 20.0f;
                pxPerGrid = 0.5f * (d1 + d2);
            }
        }

        if (m_settings.DrawTargetMarkers) {
            for (const auto& tp : plan.targets) {
                if (tp.weight <= 0.0f) continue;
                ImVec2 pos;
                if (!toMap(tp.gridX, tp.gridY, tp.terrainZ, pos)) continue;

                ImU32 col = IM_COL32(180, 180, 180, 180);
                float r = 4.5f;
                switch (tp.kind) {
                    case ExpRouter::TargetKind::KaruiChest:
                        col = IM_COL32(0, 255, 215, 250);
                        r = 7.0f;
                        break;
                    case ExpRouter::TargetKind::RareCurrencyChest:
                        col = IM_COL32(255, 215, 0, 240);
                        r = 6.5f;
                        break;
                    case ExpRouter::TargetKind::WaystoneChest:
                        col = IM_COL32(255, 95, 45, 245);
                        r = 6.5f;
                        break;
                    case ExpRouter::TargetKind::Strongbox:
                        col = IM_COL32(255, 65, 65, 240);
                        r = 6.5f;
                        break;
                    case ExpRouter::TargetKind::CurrencyChest:
                        col = IM_COL32(235, 175, 50, 220);
                        r = 5.5f;
                        break;
                    case ExpRouter::TargetKind::Relic:
                        col = IM_COL32(185, 110, 255, 210);
                        r = 5.0f;
                        break;
                    case ExpRouter::TargetKind::OtherTarget:
                        col = IM_COL32(90, 200, 255, 210);
                        r = 5.0f;
                        break;
                    default:
                        break;
                }
                dl->AddCircleFilled(pos, r, col);
                if (tp.inRoute) {
                    dl->AddCircle(pos, r + 2.5f, IM_COL32(80, 255, 110, 255), 0, 1.8f);
                }
            }
        }

        if (m_settings.DrawRuneshapeLabels) {
            for (const auto& rs : plan.runeshapes) {
                if (!rs.hasCoords || rs.completed) continue;
                ImVec2 pos;
                if (!toMap(rs.gridX, rs.gridY, rs.terrainZ, pos)) continue;

                const ImU32 tcol = TierColorU32(rs.tier);
                if (!plan.stacking && rs.tier == ExpRouter::Tier::Trash && !rs.inRoute) {
                    dl->AddCircle(pos, 5.5f, TierColorU32(rs.tier, 140), 0, 1.5f);
                    continue;
                }
                dl->AddCircle(pos, 9.0f, tcol, 0, 2.2f);

                char buf[96];
                if (rs.finale) {
                    std::snprintf(buf, sizeof(buf), "[END %d] %s", rs.holeCount, rs.bestName.c_str());
                } else if (plan.stacking) {
                    const auto& runes = !rs.rewards.empty() && !rs.rewards.front().propagatingRunes.empty()
                        ? rs.rewards.front().propagatingRunes : rs.anchorName;
                    if (rs.order > 0 && rs.rarityBonus > 0)
                        std::snprintf(buf, sizeof(buf), "[#%d +%.0f%%] %s", rs.order, rs.rarityBonus, runes.c_str());
                    else if (rs.order > 0)
                        std::snprintf(buf, sizeof(buf), "[#%d] %s", rs.order, runes.c_str());
                    else
                        std::snprintf(buf, sizeof(buf), "[+%d] %s", rs.propagationCount, runes.c_str());
                } else if (rs.bestDiv >= 0.01f) {
                    std::snprintf(buf, sizeof(buf), "[%s] %.2fd %s",
                                  ExpRouter::TierName(rs.tier), rs.bestDiv, rs.bestName.c_str());
                } else {
                    std::snprintf(buf, sizeof(buf), "[%s] %.0fc",
                                  ExpRouter::TierName(rs.tier), rs.bestChaos);
                }
                const ImVec2 tsz = ImGui::CalcTextSize(buf);
                const ImVec2 boxMin(pos.x + 11.0f, pos.y - tsz.y * 0.5f - 2.0f);
                const ImVec2 boxMax(boxMin.x + tsz.x + 8.0f, boxMin.y + tsz.y + 4.0f);
                dl->AddRectFilled(boxMin, boxMax, IM_COL32(15, 15, 20, 210), 3.0f);
                dl->AddRect(boxMin, boxMax, rs.inRoute ? IM_COL32(80, 255, 110, 255) : tcol, 3.0f, 0, 1.2f);
                dl->AddText(ImVec2(boxMin.x + 4.0f, boxMin.y + 2.0f), tcol, buf);
            }
        }

        if (!plan.route.empty()) {
            const float lineStartX = plan.placedBombs.empty() ? plan.startX : plan.placedBombs.back().gridX;
            const float lineStartY = plan.placedBombs.empty() ? plan.startY : plan.placedBombs.back().gridY;
            const float lineStartZ = plan.placedBombs.empty() ? plan.startZ : plan.placedBombs.back().terrainZ;
            ImVec2 prevPos;
            bool hasPrev = toMap(lineStartX, lineStartY, lineStartZ, prevPos);
            if (hasPrev) {
                dl->AddCircleFilled(prevPos, 5.0f, IM_COL32(255, 255, 255, 255));
                dl->AddCircle(prevPos, 6.5f, IM_COL32(0, 0, 0, 255), 0, 1.5f);
            }

            const float screenBlastR = plan.effective.blastR * pxPerGrid;
            for (const auto& node : plan.route) {
                ImVec2 curPos;
                if (!toMap(node.gridX, node.gridY, node.terrainZ, curPos)) {
                    hasPrev = false;
                    continue;
                }

                if (hasPrev) {
                    dl->AddLine(prevPos, curPos, IM_COL32(245, 195, 55, 240), 2.5f);
                }

                if (m_settings.DrawBlastRadii && screenBlastR > 4.0f) {
                    dl->AddCircle(curPos, screenBlastR, IM_COL32(245, 200, 60, 75), 32, 1.1f);
                }

                const ImU32 fillCol = (node.index == 1)
                    ? IM_COL32(60, 210, 95, 255)
                    : (node.hitsValuableRuneshape ? IM_COL32(255, 190, 35, 255) : IM_COL32(230, 70, 70, 255));
                dl->AddCircleFilled(curPos, 10.0f, fillCol);
                dl->AddCircle(curPos, 10.0f, IM_COL32(255, 255, 255, 255), 0, 1.5f);

                char numBuf[8];
                std::snprintf(numBuf, sizeof(numBuf), "%d", node.index);
                const ImVec2 nsz = ImGui::CalcTextSize(numBuf);
                dl->AddText(ImVec2(curPos.x - nsz.x * 0.5f, curPos.y - nsz.y * 0.5f),
                            IM_COL32(255, 255, 255, 255), numBuf);

                prevPos = curPos;
                hasPrev = true;
            }
        }
    }

    void DrawWorldOverlay(ImDrawList* dl, const ExpRouter::PlanResult& plan) {
        if (plan.route.empty()) return;
        const float conv = ctx()->Terrain.GetWorldToGridConvertor();
        if (conv <= 0.0f) return;

        auto groundZAt = [&](float gx, float gy, float fallbackZ) -> float {
            const float hz = ctx()->Terrain.GetTerrainHeight(
                static_cast<int>(std::lround(gx)),
                static_cast<int>(std::lround(gy)));
            return (hz != 0.0f) ? hz : fallbackZ;
        };

        auto drawGroundCircle = [&](float gx, float gy, float gz, float radiusGrid, ImU32 fillCol, ImU32 strokeCol) {
            constexpr int kSegs = 28;
            ImVec2 pts[kSegs];
            int validCount = 0;
            for (int i = 0; i < kSegs; ++i) {
                const float ang = (6.2831853f * static_cast<float>(i)) / static_cast<float>(kSegs);
                const float cgx = gx + std::cos(ang) * radiusGrid;
                const float cgy = gy + std::sin(ang) * radiusGrid;
                const float cgz = groundZAt(cgx, cgy, gz);
                ImVec2 sp;
                if (ctx()->Render.WorldToScreen(cgx * conv, cgy * conv, cgz, sp.x, sp.y)) {
                    pts[validCount++] = sp;
                }
            }
            if (validCount >= 3) {
                if ((fillCol >> 24) > 0) {
                    dl->AddConvexPolyFilled(pts, validCount, fillCol);
                }
                dl->AddPolyline(pts, validCount, strokeCol, ImDrawFlags_Closed, 1.8f);
            }
        };

        auto drawPlacementDebug = [&]() {
            if (!m_settings.ShowPlacementDebug) return;
            const auto& wv = m_walkable;
            for (size_t i = 0; i < plan.placedBombs.size(); ++i) {
                const auto& pb = plan.placedBombs[i];
                const float z = groundZAt(pb.gridX, pb.gridY, pb.terrainZ);
                ImVec2 sp;
                if (!ctx()->Render.WorldToScreen(pb.gridX * conv, pb.gridY * conv, z, sp.x, sp.y)) continue;
                const float dStart = ExpRouter::Dist2D(plan.startX, plan.startY, pb.gridX, pb.gridY);
                const float dPrev  = (i == 0) ? dStart : ExpRouter::Dist2D(plan.placedBombs[i - 1].gridX, plan.placedBombs[i - 1].gridY, pb.gridX, pb.gridY);
                dl->AddCircle(sp, 9.0f, IM_COL32(80, 200, 255, 255), 0, 2.0f);
                char buf[96];
                std::snprintf(buf, sizeof(buf), "B%zu (%.0f,%.0f) dDet=%.0f dPrev=%.0f",
                              i + 1, pb.gridX, pb.gridY, dStart, dPrev);
                PluginUi::TextOutlined(dl, ImVec2(sp.x + 12.0f, sp.y - 8.0f),
                                       IM_COL32(120, 225, 255, 255), buf);
            }
            if (plan.hasIndicator) {
                const auto& ind = plan.indicator;
                const float z = groundZAt(ind.gridX, ind.gridY, ind.terrainZ);
                ImVec2 sp;
                if (ctx()->Render.WorldToScreen(ind.gridX * conv, ind.gridY * conv, z, sp.x, sp.y)) {
                    const float dStart = ExpRouter::Dist2D(plan.startX, plan.startY, ind.gridX, ind.gridY);
                    const float dPrev  = plan.placedBombs.empty()
                        ? dStart
                        : ExpRouter::Dist2D(plan.placedBombs.back().gridX, plan.placedBombs.back().gridY, ind.gridX, ind.gridY);
                    const bool safe = !plan.indicatorFail &&
                        wv.IsSafePlacement(static_cast<int>(std::lround(ind.gridX)),
                                           static_cast<int>(std::lround(ind.gridY)));
                    const ImU32 col = safe ? IM_COL32(120, 255, 140, 255) : IM_COL32(255, 95, 95, 255);
                    dl->AddCircle(sp, 11.0f, col, 0, 2.0f);
                    char buf[128];
                    std::snprintf(buf, sizeof(buf), "Cursor (%.0f,%.0f) dDet=%.0f dPrev=%.0f %s",
                                  ind.gridX, ind.gridY, dStart, dPrev,
                                  plan.indicatorFail ? "GAME:FAIL" : (safe ? "GAME:OK" : "WALL"));
                    PluginUi::TextOutlined(dl, ImVec2(sp.x + 14.0f, sp.y + 8.0f), col, buf);
                }
            }
        };

        drawPlacementDebug();

        if (m_settings.StepByStepGround) {
            if (plan.route.empty()) return;

            const auto& node = plan.route[0];
            float fromX = plan.startX, fromY = plan.startY, fromZ = plan.startZ;
            if (!plan.placedBombs.empty()) {
                const auto& lastBomb = plan.placedBombs.back();
                fromX = lastBomb.gridX;
                fromY = lastBomb.gridY;
                fromZ = lastBomb.terrainZ;
            }

            const float nodeZ = groundZAt(node.gridX, node.gridY, node.terrainZ);
            const float fromZActual = groundZAt(fromX, fromY, fromZ);
            ImVec2 fromScreen, curScreen;
            const bool okFrom = ctx()->Render.WorldToScreen(fromX * conv, fromY * conv, fromZActual, fromScreen.x, fromScreen.y);
            const bool okCur  = ctx()->Render.WorldToScreen(node.gridX * conv, node.gridY * conv, nodeZ, curScreen.x, curScreen.y);

            // Draw exact blast radius for the single next placement + center ring
            drawGroundCircle(node.gridX, node.gridY, nodeZ,
                             plan.effective.blastR, IM_COL32(70, 235, 110, 22), IM_COL32(70, 235, 110, 200));
            drawGroundCircle(node.gridX, node.gridY, nodeZ,
                             7.0f, IM_COL32(70, 235, 110, 80), IM_COL32(255, 255, 255, 240));

            const auto sz = ctx()->Game.GetScreenSize();
            const bool onScreen = okCur && curScreen.x >= 20.0f && curScreen.x <= sz.Width - 20.0f &&
                                  curScreen.y >= 20.0f && curScreen.y <= sz.Height - 20.0f;

            // Always draw a terrain-following guide line from the previous point / placed bomb toward the next step
            // (split into segments so the line stays visible leading off-screen even when the target is outside view).
            {
                constexpr int kLineSegs = 8;
                ImVec2 prevSeg{};
                bool hasPrevSeg = false;
                for (int s = 0; s <= kLineSegs; ++s) {
                    const float t = static_cast<float>(s) / static_cast<float>(kLineSegs);
                    const float sx = fromX + (node.gridX - fromX) * t;
                    const float sy = fromY + (node.gridY - fromY) * t;
                    const float szSeg = groundZAt(sx, sy, nodeZ);
                    ImVec2 sp;
                    if (ctx()->Render.WorldToScreen(sx * conv, sy * conv, szSeg, sp.x, sp.y)) {
                        if (hasPrevSeg) {
                            dl->AddLine(prevSeg, sp, IM_COL32(70, 235, 110, 225), 3.0f);
                        }
                        prevSeg = sp;
                        hasPrevSeg = true;
                    } else {
                        hasPrevSeg = false;
                    }
                }
            }

            if (onScreen) {
                dl->AddCircleFilled(curScreen, 14.0f, IM_COL32(45, 195, 85, 245));
                dl->AddCircle(curScreen, 14.0f, IM_COL32(255, 255, 255, 255), 0, 2.2f);
                char numBuf[8];
                std::snprintf(numBuf, sizeof(numBuf), "%d", node.index);
                const ImVec2 nsz = ImGui::CalcTextSize(numBuf);
                dl->AddText(ImVec2(curScreen.x - nsz.x * 0.5f, curScreen.y - nsz.y * 0.5f),
                            IM_COL32(255, 255, 255, 255), numBuf);
            } else {
                // Target is off-screen: draw directional arrow around screen center toward next step
                // (use isometric screen projection when WorldToScreen fails)
                const float cx = sz.Width * 0.5f;
                const float cy = sz.Height * 0.5f;
                const float dGx = node.gridX - fromX;
                const float dGy = node.gridY - fromY;
                float dx = okCur ? (curScreen.x - cx) : (dGx - dGy);
                float dy = okCur ? (curScreen.y - cy) : -(dGx + dGy);
                const float len = std::hypot(dx, dy);
                if (len > 1e-3f) {
                    dx /= len;
                    dy /= len;
                    const float ringR = (std::min)(sz.Width, sz.Height) * 0.22f;
                    const ImVec2 tip(cx + dx * (ringR + 14.0f), cy + dy * (ringR + 14.0f));
                    const ImVec2 baseL(cx + dx * ringR - dy * 8.0f, cy + dy * ringR + dx * 8.0f);
                    const ImVec2 baseR(cx + dx * ringR + dy * 8.0f, cy + dy * ringR - dx * 8.0f);
                    dl->AddTriangleFilled(tip, baseL, baseR, IM_COL32(70, 235, 110, 240));
                    char numBuf[16];
                    std::snprintf(numBuf, sizeof(numBuf), "#%d", node.index);
                    dl->AddText(ImVec2(tip.x + dx * 8.0f - 8.0f, tip.y + dy * 8.0f - 7.0f),
                                IM_COL32(70, 235, 110, 255), numBuf);
                }
            }
            return;
        }

        ImVec2 prevScreen;
        const auto from = plan.placedBombs.empty()
            ? ExpRouter::PlacedBomb{0, plan.startX, plan.startY, plan.startZ} : plan.placedBombs.back();
        const float startZ = groundZAt(from.gridX, from.gridY, from.terrainZ);
        bool hasPrev = ctx()->Render.WorldToScreen(from.gridX * conv, from.gridY * conv, startZ,
                                                   prevScreen.x, prevScreen.y);
        if (hasPrev) {
            dl->AddCircleFilled(prevScreen, 6.0f, IM_COL32(255, 255, 255, 230));
            dl->AddCircle(prevScreen, 7.5f, IM_COL32(0, 0, 0, 230), 0, 1.5f);
        }

        for (const auto& node : plan.route) {
            const float nodeZ = groundZAt(node.gridX, node.gridY, node.terrainZ);
            ImVec2 curScreen;
            const bool ok = ctx()->Render.WorldToScreen(node.gridX * conv, node.gridY * conv, nodeZ,
                                                        curScreen.x, curScreen.y);

            drawGroundCircle(node.gridX, node.gridY, nodeZ,
                             8.0f, IM_COL32(245, 200, 60, 45), IM_COL32(255, 255, 255, 200));

            if (ok) {
                if (hasPrev) {
                    dl->AddLine(prevScreen, curScreen, IM_COL32(245, 195, 55, 230), 2.8f);
                }
                const ImU32 fillCol = (node.index == 1)
                    ? IM_COL32(60, 210, 95, 245)
                    : (node.hitsValuableRuneshape ? IM_COL32(255, 190, 35, 245) : IM_COL32(230, 70, 70, 245));
                dl->AddCircleFilled(curScreen, 13.0f, fillCol);
                dl->AddCircle(curScreen, 13.0f, IM_COL32(255, 255, 255, 255), 0, 2.0f);

                char numBuf[8];
                std::snprintf(numBuf, sizeof(numBuf), "%d", node.index);
                const ImVec2 nsz = ImGui::CalcTextSize(numBuf);
                dl->AddText(ImVec2(curScreen.x - nsz.x * 0.5f, curScreen.y - nsz.y * 0.5f),
                            IM_COL32(255, 255, 255, 255), numBuf);
            }
            prevScreen = curScreen;
            hasPrev = ok;
        }
    }
};

extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin() {
    return new ExpeditionPlannerPlugin();
}

extern "C" PLUGIN_API void DestroyPlugin(PluginSDK::Plugin* p) {
    delete p;
}

POEFIXER_PLUGIN_INFO(
    "ExpeditionPlanner",
    "Expedition Planner",
    "1.3.5",
    "Aloq",
    "Priced Runeshape tiers via poe.ninja and custom explosive chain planner.")
