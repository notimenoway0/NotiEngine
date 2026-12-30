#include "TokeerBridge.h"

#include "OSTPlatform/include/Dialog.h"
#include "OSTPlatform/include/Http.h"
#include "OSTPlatform/include/Numbers.h"
#include "OSTPlatform/include/SteamCredentialStore.h"
#include "Utils/Logging/Log.h"
#include "OSTPlatform/include/DynamicLibrary.h"

#include <windows.h>
#include <shellapi.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>

// Code-server base URL, baked in at build time. Empty by default so a public tree ships
// no deployment's backend; point a build at yours with:
//   cmake -B build -DOST_TOKEER_URL="https://luastools.xyz"
#ifndef OST_TOKEER_URL
#define OST_TOKEER_URL "https://luastools.xyz"
#endif

namespace TokeerBridge {

namespace {

    constexpr const char* kUriScheme = "bst";

    int HexNibble(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    std::optional<std::vector<uint8_t>> HexToBytes(std::string_view hex) {
        if (hex.empty() || (hex.size() % 2) != 0) return std::nullopt;
        std::vector<uint8_t> out;
        out.reserve(hex.size() / 2);
        for (size_t i = 0; i < hex.size(); i += 2) {
            const int hi = HexNibble(hex[i]);
            const int lo = HexNibble(hex[i + 1]);
            if (hi < 0 || lo < 0) return std::nullopt;
            out.push_back(static_cast<uint8_t>((hi << 4) | lo));
        }
        return out;
    }

    // Minimal "key":"value" string extraction from the server's flat JSON reply.
    bool JsonString(std::string_view body, std::string_view key, std::string& out) {
        const std::string needle = "\"" + std::string(key) + "\"";
        size_t k = body.find(needle);
        if (k == std::string_view::npos) return false;
        size_t colon = body.find(':', k + needle.size());
        if (colon == std::string_view::npos) return false;
        size_t q1 = body.find('"', colon + 1);
        if (q1 == std::string_view::npos) return false;
        size_t delim = body.find_first_of(",}", colon + 1);
        if (delim != std::string_view::npos && q1 > delim) return false;  // value was null/number
        size_t q2 = body.find('"', q1 + 1);
        if (q2 == std::string_view::npos) return false;
        out = std::string(body.substr(q1 + 1, q2 - q1 - 1));
        return true;
    }

    bool JsonTrue(std::string_view body, std::string_view key) {
        const std::string needle = "\"" + std::string(key) + "\"";
        size_t k = body.find(needle);
        if (k == std::string_view::npos) return false;
        size_t colon = body.find(':', k + needle.size());
        if (colon == std::string_view::npos) return false;
        return body.find("true", colon + 1) == body.find_first_not_of(" \t", colon + 1);
    }

    std::string TokeerBaseUrl() {
        std::string url = OST_TOKEER_URL;
        while (!url.empty() && url.back() == '/') url.pop_back();
        return url;
    }

    void Warn(const std::string& title, const std::string& msg) {
        OSTPlatform::Dialog::ShowWarning(title, msg);
    }

    // This DLL lives in the Steam root, so its own directory is the Steam dir.
    // (The rundll32 URI context never runs InitializeSteamComponents, so the
    // SteamInstallPath global is not set here — resolve from the module.)
    std::filesystem::path SteamDirFromSelf() {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&SteamDirFromSelf), &self);
        if (!self) return {};
        return OSTPlatform::DynamicLibrary::GetModuleDirectory(
            reinterpret_cast<OSTPlatform::DynamicLibrary::ModuleHandle>(self));
    }

    // Delete a game's cached achievement schema so Steam re-fetches the current
    // one (picking up newly-added achievements and the sets/groups layout). arg
    // is an appid, or "all". The next stat request / achievement-page view pulls
    // a fresh copy; user unlock state (UserGameStats_*, a separate file) is never
    // touched.
    void RefreshAchievements(const std::string& arg) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path statsDir = SteamDirFromSelf() / "appcache" / "stats";
        if (statsDir.empty() || !fs::exists(statsDir, ec)) {
            Warn("NotiEngine", "Could not locate Steam's stats cache.");
            return;
        }

        size_t removed = 0;
        if (arg == "all") {
            for (fs::directory_iterator it(statsDir, ec), end; it != end && !ec; it.increment(ec)) {
                const std::string name = it->path().filename().string();
                if (name.rfind("UserGameStatsSchema_", 0) == 0 &&
                    it->path().extension() == ".bin" && fs::remove(it->path(), ec))
                    ++removed;
            }
        } else {
            // Strict numeric AppID check prevents path traversal via crafted URIs.
            const auto parsedId = OSTPlatform::Numbers::ParseUInt32(arg);
            if (!parsedId || *parsedId == 0) {
                LOG_WARN("TokeerBridge: rejected non-numeric appid '{}'", arg);
                return;
            }
            const fs::path f = statsDir / ("UserGameStatsSchema_" + std::to_string(*parsedId) + ".bin");
            if (fs::remove(f, ec)) ++removed;
        }

        LOG_INFO("TokeerBridge: RefreshAchievements('{}') removed {} schema file(s)", arg, removed);
        OSTPlatform::Dialog::ShowInfo(
            "Achievements Refreshed",
            std::to_string(removed) + " achievement schema(s) cleared.\n\n"
            "Restart Steam, then open the game's achievement page to pull the "
            "latest (including sets/groups). A running Steam keeps the old schema "
            "in memory until restarted. Your unlocks are untouched.");
    }

} // namespace

void Redeem(const std::string& code) {
    (void)code;
    LOG_WARN("TokeerBridge: third-party code redemption is disabled in NotiEngine");
}

void HandleUri(const std::string& rawUrl) {
    (void)rawUrl;
    LOG_WARN("TokeerBridge: external URI handling is disabled in NotiEngine");
}

void RegisterUriScheme(const std::string& dllPath) {
    (void)dllPath;
    RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\Classes\\bst\\shell\\open\\command");
    RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\Classes\\bst\\shell\\open");
    RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\Classes\\bst\\shell");
    RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\Classes\\bst");
}

} // namespace TokeerBridge
