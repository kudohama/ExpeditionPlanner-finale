#pragma once
// Poe.ninja PoE 2 price client using WinHTTP in a background worker thread.
// Falls back to ctx()->Prices (poe2scout) when an item is missing on poe.ninja.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "SimpleJson.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

class NinjaPricerClient {
public:
    struct PriceLookup {
        bool        found     = false;
        float       unitDiv   = 0.0f;
        float       unitChaos = 0.0f;
        bool        fromNinja = false;
    };

    struct StatusInfo {
        bool                     loading    = false;
        bool                     loaded     = false;
        std::string              league;
        std::vector<std::string> availableLeagues;
        float                    chaosPerDiv  = 0.0f;
        float                    exaltPerDiv  = 0.0f;
        int                      itemCount    = 0;
        int                      catsOk       = 0;
        int                      catsFailed   = 0;
        std::string              lastError;
    };

    ~NinjaPricerClient() {
        Stop();
    }

    void StartOrRefresh(const std::string& requestedLeague) {
        Stop();
        m_stopRequested.store(false);
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_loading = true;
            m_lastError.clear();
        }
        m_worker = std::thread([this, requestedLeague]() {
            WorkerMain(requestedLeague);
        });
    }

    void Stop() {
        m_stopRequested.store(true);
        if (m_worker.joinable()) {
            m_worker.join();
        }
    }

    uint64_t Revision() const { return m_revision.load(); }

    StatusInfo GetStatus() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        StatusInfo s;
        s.loading          = m_loading;
        s.loaded           = m_loaded;
        s.league           = m_activeLeague;
        s.availableLeagues = m_availableLeagues;
        s.chaosPerDiv      = m_chaosPerDiv;
        s.exaltPerDiv      = m_exaltPerDiv;
        s.itemCount        = static_cast<int>(m_pricesDiv.size());
        s.catsOk           = m_catsOk;
        s.catsFailed       = m_catsFailed;
        s.lastError        = m_lastError;
        return s;
    }

    PriceLookup Lookup(const std::string& name, const PluginSDK::Context* ctx) const {
        PriceLookup res;
        if (name.empty()) return res;

        const std::string key = NormalizeKey(name);
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_pricesDiv.find(key);
            if (it != m_pricesDiv.end() && it->second > 0.0f) {
                res.found     = true;
                res.unitDiv   = it->second;
                res.unitChaos = (m_chaosPerDiv > 0.0f) ? (it->second * m_chaosPerDiv) : 0.0f;
                res.fromNinja = true;
                return res;
            }
        }

        // Fallback to host poe2scout database (useful for unique items not in exchange API)
        if (ctx) {
            PluginSDK::PriceResult p = ctx->Prices.LookupPrice(name);
            if (!p.found && name.find("\xE2\x80\x99") != std::string::npos) {
                std::string ascii = name;
                for (size_t pos = 0; (pos = ascii.find("\xE2\x80\x99", pos)) != std::string::npos; ++pos) {
                    ascii.replace(pos, 3, "'");
                }
                p = ctx->Prices.LookupPrice(ascii);
            }
            if (p.found && p.chaos > 0.0f) {
                const PluginSDK::PriceRates rates = ctx->Prices.GetRates();
                res.found     = true;
                res.unitChaos = p.chaos;
                if (p.divine > 0.0f) {
                    res.unitDiv = p.divine;
                } else if (rates.divineInChaos > 0.0f) {
                    res.unitDiv = p.chaos / rates.divineInChaos;
                }
                res.fromNinja = false;
            }
        }
        return res;
    }

    float ChaosPerDiv(const PluginSDK::Context* ctx) const {
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_chaosPerDiv > 0.0f) return m_chaosPerDiv;
        }
        if (ctx) {
            const auto r = ctx->Prices.GetRates();
            if (r.divineInChaos > 0.0f) return r.divineInChaos;
        }
        return 0.0f;
    }

    float ExaltPerDiv(const PluginSDK::Context* ctx) const {
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_exaltPerDiv > 0.0f) return m_exaltPerDiv;
        }
        if (ctx) {
            const auto r = ctx->Prices.GetRates();
            if (r.divineInChaos > 0.0f && r.exaltedInChaos > 0.0f) {
                return r.divineInChaos / r.exaltedInChaos;
            }
        }
        return 0.0f;
    }

private:
    static std::string NormalizeKey(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (c == '\r' || c == '\n') continue;
            if (c == 0xE2 && i + 2 < s.size() &&
                static_cast<unsigned char>(s[i + 1]) == 0x80 &&
                static_cast<unsigned char>(s[i + 2]) == 0x99) {
                out.push_back('\'');
                i += 2;
                continue;
            }
            out.push_back(static_cast<char>(std::tolower(c)));
        }
        while (!out.empty() && out.front() == ' ') out.erase(out.begin());
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    }

    static std::wstring ToWide(const std::string& s) {
        if (s.empty()) return {};
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
        return w;
    }

    static std::string UrlEncode(const std::string& s) {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(s.size() * 2);
        for (unsigned char c : s) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out.push_back(static_cast<char>(c));
            } else if (c == ' ') {
                out += "%20";
            } else {
                out.push_back('%');
                out.push_back(kHex[(c >> 4) & 0xF]);
                out.push_back(kHex[c & 0xF]);
            }
        }
        return out;
    }

    bool HttpGet(const std::wstring& path, std::string& outBody, std::string& outErr) const {
        if (m_stopRequested.load()) return false;

        HINTERNET hSession = WinHttpOpen(
            L"ExpeditionPlanner/1.0",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
        if (!hSession) {
            outErr = "WinHttpOpen failed";
            return false;
        }

        WinHttpSetTimeouts(hSession, 5000, 8000, 8000, 15000);

        HINTERNET hConnect = WinHttpConnect(hSession, L"poe.ninja", INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!hConnect) {
            WinHttpCloseHandle(hSession);
            outErr = "WinHttpConnect failed";
            return false;
        }

        HINTERNET hRequest = WinHttpOpenRequest(
            hConnect,
            L"GET",
            path.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE);
        if (!hRequest) {
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            outErr = "WinHttpOpenRequest failed";
            return false;
        }

        bool ok = false;
        if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusCode = 0;
            DWORD statusSize = sizeof(statusCode);
            WinHttpQueryHeaders(
                hRequest,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &statusCode,
                &statusSize,
                WINHTTP_NO_HEADER_INDEX);

            if (statusCode == 200) {
                outBody.clear();
                DWORD avail = 0;
                while (!m_stopRequested.load() && WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                    const size_t prev = outBody.size();
                    outBody.resize(prev + avail);
                    DWORD read = 0;
                    if (!WinHttpReadData(hRequest, outBody.data() + prev, avail, &read)) {
                        outErr = "WinHttpReadData failed";
                        break;
                    }
                    outBody.resize(prev + read);
                }
                ok = !m_stopRequested.load();
            } else {
                outErr = "HTTP " + std::to_string(statusCode);
            }
        } else {
            outErr = "HTTP request failed (" + std::to_string(GetLastError()) + ")";
        }

        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return ok;
    }

    void WorkerMain(const std::string& requestedLeague) {
        std::vector<std::string> leagues;
        std::string activeLeague = requestedLeague;
        std::string err;

        // 1. Fetch index-state to discover active PoE 2 leagues
        std::string indexBody;
        if (HttpGet(L"/poe2/api/data/index-state", indexBody, err)) {
            ExpJson::Value root;
            if (ExpJson::Parse(indexBody, root)) {
                if (const auto* arr = root.Get("economyLeagues")) {
                    for (const auto& item : arr->AsArray()) {
                        if (const auto* n = item.Get("name")) {
                            const std::string& lname = n->AsString();
                            if (!lname.empty()) leagues.push_back(lname);
                        }
                    }
                }
            }
        }

        if (activeLeague.empty() || activeLeague == "Auto") {
            if (!leagues.empty()) activeLeague = leagues[0];
            else activeLeague = "Conquerors of Wraeclast";
        }

        // 2. Fetch all relevant PoE 2 exchange categories
        static constexpr const char* kCategories[] = {
            "Currency",
            "Fragments",
            "Runes",
            "Essences",
            "SoulCores",
            "Idols",
            "Ritual",
            "Expedition",
            "Delirium",
            "Breach",
            "Abyss",
            "UncutGems",
            "LineageSupportGems",
            "Verisium",
        };

        std::unordered_map<std::string, float> newPrices;
        float chaosPerDiv = 0.0f;
        float exaltPerDiv = 0.0f;
        int catsOk = 0;
        int catsFailed = 0;
        std::string lastErr = err;

        const std::string encodedLeague = UrlEncode(activeLeague);
        for (const char* cat : kCategories) {
            if (m_stopRequested.load()) return;

            std::string body;
            std::string catErr;
            const std::string path =
                "/poe2/api/economy/exchange/current/overview?league=" + encodedLeague + "&type=" + cat;
            if (!HttpGet(ToWide(path), body, catErr)) {
                ++catsFailed;
                if (!catErr.empty()) lastErr = catErr;
                continue;
            }

            ExpJson::Value root;
            if (!ExpJson::Parse(body, root)) {
                ++catsFailed;
                lastErr = std::string("JSON parse failed for ") + cat;
                continue;
            }

            if (const auto* core = root.Get("core")) {
                if (const auto* rates = core->Get("rates")) {
                    if (const auto* c = rates->Get("chaos")) {
                        if (c->AsFloat() > 0.0f) chaosPerDiv = c->AsFloat();
                    }
                    if (const auto* ex = rates->Get("exalted")) {
                        if (ex->AsFloat() > 0.0f) exaltPerDiv = ex->AsFloat();
                    }
                }
            }

            // Build id -> normalized name map from items[]
            std::unordered_map<std::string, std::string> idToName;
            if (const auto* items = root.Get("items")) {
                for (const auto& it : items->AsArray()) {
                    const auto* idVal   = it.Get("id");
                    const auto* nameVal = it.Get("name");
                    if (idVal && nameVal && !idVal->AsString().empty() && !nameVal->AsString().empty()) {
                        idToName[idVal->AsString()] = NormalizeKey(nameVal->AsString());
                    }
                }
            }

            if (const auto* lines = root.Get("lines")) {
                for (const auto& ln : lines->AsArray()) {
                    const auto* idVal  = ln.Get("id");
                    const auto* priVal = ln.Get("primaryValue");
                    if (!idVal || !priVal) continue;
                    const float divVal = priVal->AsFloat();
                    if (divVal <= 0.0f) continue;
                    auto it = idToName.find(idVal->AsString());
                    if (it != idToName.end()) {
                        newPrices[it->second] = divVal;
                    }
                }
            }
            ++catsOk;
        }

        // Ensure Divine Orb itself is always 1.0 div
        newPrices["divine orb"] = 1.0f;
        if (chaosPerDiv > 0.0f) newPrices["chaos orb"] = 1.0f / chaosPerDiv;
        if (exaltPerDiv > 0.0f) newPrices["exalted orb"] = 1.0f / exaltPerDiv;

        std::lock_guard<std::mutex> lk(m_mutex);
        if (!leagues.empty()) m_availableLeagues = std::move(leagues);
        m_activeLeague = activeLeague;
        if (!newPrices.empty()) {
            m_pricesDiv   = std::move(newPrices);
            m_chaosPerDiv = chaosPerDiv;
            m_exaltPerDiv = exaltPerDiv;
            m_loaded      = true;
            ++m_revision;
        }
        m_catsOk     = catsOk;
        m_catsFailed = catsFailed;
        m_loading    = false;
        m_lastError  = (catsOk > 0) ? std::string() : lastErr;
    }

    std::atomic<uint64_t> m_revision{0};
    mutable std::mutex                     m_mutex;
    std::thread                            m_worker;
    std::atomic<bool>                      m_stopRequested{ false };
    bool                                   m_loading = false;
    bool                                   m_loaded  = false;
    std::string                            m_activeLeague;
    std::vector<std::string>               m_availableLeagues;
    std::unordered_map<std::string, float> m_pricesDiv;
    float                                  m_chaosPerDiv = 0.0f;
    float                                  m_exaltPerDiv = 0.0f;
    int                                    m_catsOk      = 0;
    int                                    m_catsFailed  = 0;
    std::string                            m_lastError;
};
