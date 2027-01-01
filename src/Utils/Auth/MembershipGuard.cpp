#include "Utils/Auth/MembershipGuard.h"

#include "Hook/Hooks_Package.h"
#include "OSTPlatform/include/Http.h"
#include "OSTPlatform/include/Thread.h"
#include "Utils/CloudRedirect/CloudRedirectHost.h"
#include "Utils/Config/LuaConfig.h"
#include "Utils/Logging/Log.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace MembershipGuard {
namespace {

constexpr const char* kAuthMeUrl = "https://notibackend-svve.onrender.com/auth/me";
constexpr DWORD kRemoteCheckIntervalMs = 15 * 60 * 1000;

std::mutex g_blockMutex;
std::unordered_set<std::string> g_blockedPaths;

std::mutex g_stateMutex;
std::string g_steamPath;
std::vector<std::string> g_watchDirs;
std::atomic<bool> g_running{false};
HANDLE g_stopEvent = nullptr;

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::wstring GetEnvW(const wchar_t* name) {
    DWORD len = GetEnvironmentVariableW(name, nullptr, 0);
    if (len == 0) return {};
    std::wstring buf(len, L'\0');
    DWORD got = GetEnvironmentVariableW(name, buf.data(), len);
    if (got == 0) return {};
    buf.resize(got);
    return buf;
}

fs::path GetLocalNotiDir() {
    std::wstring base = GetEnvW(L"LOCALAPPDATA");
    if (base.empty()) base = GetEnvW(L"USERPROFILE");
    if (base.empty()) return {};
    return fs::path(base) / L"NotiTools";
}

fs::path GetRoamingNotiDir() {
    std::wstring base = GetEnvW(L"APPDATA");
    if (base.empty()) base = GetEnvW(L"USERPROFILE");
    if (base.empty()) return {};
    return fs::path(base) / L"NotiTools";
}

std::string ReadSmallFile(const fs::path& p, size_t maxBytes = 2 * 1024 * 1024) {
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return {};
    auto sz = fs::file_size(p, ec);
    if (ec || sz > maxBytes) return {};
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::string data(static_cast<size_t>(sz), '\0');
    if (sz > 0) in.read(data.data(), static_cast<std::streamsize>(sz));
    return data;
}

bool WriteTextFileAtomic(const fs::path& p, std::string_view content) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += L".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!out.good()) return false;
    }
    if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

std::string ToLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string NormalizePathKey(const fs::path& p) {
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(p, ec);
    if (ec || canon.empty()) canon = p.lexically_normal();
    std::string utf8 = WideToUtf8(canon.wstring());
    if (utf8.empty()) utf8 = canon.string();
    for (char& ch : utf8) {
        if (ch == '/') ch = '\\';
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return utf8;
}

std::string Trim(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

// ── Minimal strict JSON value/object helpers ───────────────────────────

void SkipWs(std::string_view s, size_t& pos) {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool ParseHex4(std::string_view s, size_t pos, uint32_t& out) {
    if (pos + 4 > s.size()) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = s[pos + i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + c - 'a');
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + c - 'A');
        else return false;
    }
    out = v;
    return true;
}

std::optional<std::string> ParseJsonString(std::string_view s, size_t& pos) {
    if (pos >= s.size() || s[pos] != '"') return std::nullopt;
    ++pos;
    std::string out;
    while (pos < s.size()) {
        char c = s[pos++];
        if (c == '"') return out;
        if (c == '\\') {
            if (pos >= s.size()) return std::nullopt;
            char e = s[pos++];
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                uint32_t cp = 0;
                if (!ParseHex4(s, pos, cp)) return std::nullopt;
                pos += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF && pos + 2 <= s.size() && s[pos] == '\\' && s[pos + 1] == 'u') {
                    uint32_t lo = 0;
                    if (ParseHex4(s, pos + 2, lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                        pos += 6;
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    }
                }
                AppendUtf8(out, cp);
                break;
            }
            default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return std::nullopt;
}

bool SkipJsonValue(std::string_view s, size_t& pos);

bool SkipComposite(std::string_view s, size_t& pos, char openCh, char closeCh) {
    if (pos >= s.size() || s[pos] != openCh) return false;
    ++pos;
    int depth = 1;
    while (pos < s.size() && depth > 0) {
        char c = s[pos];
        if (c == '"') {
            if (!ParseJsonString(s, pos)) return false;
            continue;
        }
        if (c == openCh) ++depth;
        else if (c == closeCh) --depth;
        ++pos;
    }
    return depth == 0;
}

bool SkipJsonValue(std::string_view s, size_t& pos) {
    SkipWs(s, pos);
    if (pos >= s.size()) return false;
    char c = s[pos];
    if (c == '"') return ParseJsonString(s, pos).has_value();
    if (c == '{') return SkipComposite(s, pos, '{', '}');
    if (c == '[') return SkipComposite(s, pos, '[', ']');
    while (pos < s.size()) {
        char ch = s[pos];
        if (ch == ',' || ch == '}' || ch == ']' || std::isspace(static_cast<unsigned char>(ch))) break;
        ++pos;
    }
    return true;
}

struct JsonScalar {
    enum Kind { Null, Bool, String, Number } kind = Null;
    bool boolVal = false;
    std::string strVal;
};

std::unordered_map<std::string, JsonScalar> ParseTopLevelScalars(std::string_view json) {
    std::unordered_map<std::string, JsonScalar> out;
    size_t pos = 0;
    SkipWs(json, pos);
    if (pos >= json.size() || json[pos] != '{') return out;
    ++pos;
    while (pos < json.size()) {
        SkipWs(json, pos);
        if (pos >= json.size() || json[pos] == '}') break;
        if (json[pos] == ',') { ++pos; continue; }
        auto key = ParseJsonString(json, pos);
        if (!key) break;
        SkipWs(json, pos);
        if (pos >= json.size() || json[pos] != ':') break;
        ++pos;
        SkipWs(json, pos);
        if (pos >= json.size()) break;
        char c = json[pos];
        if (c == '"') {
            auto v = ParseJsonString(json, pos);
            if (!v) break;
            out[*key] = JsonScalar{JsonScalar::String, false, *v};
        } else if (c == '{' || c == '[') {
            if (!SkipJsonValue(json, pos)) break;
        } else {
            size_t start = pos;
            while (pos < json.size()) {
                char ch = json[pos];
                if (ch == ',' || ch == '}' || std::isspace(static_cast<unsigned char>(ch))) break;
                ++pos;
            }
            std::string tok(json.substr(start, pos - start));
            if (tok == "true") out[*key] = JsonScalar{JsonScalar::Bool, true, {}};
            else if (tok == "false") out[*key] = JsonScalar{JsonScalar::Bool, false, {}};
            else if (tok == "null") out[*key] = JsonScalar{JsonScalar::Null, false, {}};
            else out[*key] = JsonScalar{JsonScalar::Number, false, tok};
        }
    }
    return out;
}

std::vector<std::string> ExtractReceiptsFilePaths(std::string_view json) {
    std::vector<std::string> paths;
    size_t pos = 0;
    SkipWs(json, pos);
    if (pos >= json.size() || json[pos] != '{') return paths;
    ++pos;
    while (pos < json.size()) {
        SkipWs(json, pos);
        if (pos >= json.size() || json[pos] == '}') break;
        if (json[pos] == ',') { ++pos; continue; }
        auto key = ParseJsonString(json, pos);
        if (!key) break;
        SkipWs(json, pos);
        if (pos >= json.size() || json[pos] != ':') break;
        ++pos;
        SkipWs(json, pos);
        if (*key == "files" && pos < json.size() && json[pos] == '{') {
            ++pos;
            while (pos < json.size()) {
                SkipWs(json, pos);
                if (pos >= json.size() || json[pos] == '}') break;
                if (json[pos] == ',') { ++pos; continue; }
                auto fileKey = ParseJsonString(json, pos);
                if (!fileKey) break;
                paths.push_back(*fileKey);
                SkipWs(json, pos);
                if (pos >= json.size() || json[pos] != ':') break;
                ++pos;
                if (!SkipJsonValue(json, pos)) break;
            }
            break;
        }
        if (!SkipJsonValue(json, pos)) break;
    }
    return paths;
}

// ── ISO-8601 UTC timestamp parsing ────────────────────────────────────

std::optional<std::time_t> ParseIsoUtcEpoch(std::string_view raw) {
    std::string s = Trim(raw);
    if (s.size() < 19) return std::nullopt;
    auto digits = [&](size_t off, size_t n) -> std::optional<int> {
        if (off + n > s.size()) return std::nullopt;
        int v = 0;
        for (size_t i = 0; i < n; ++i) {
            char c = s[off + i];
            if (c < '0' || c > '9') return std::nullopt;
            v = v * 10 + (c - '0');
        }
        return v;
    };
    auto yr = digits(0, 4);
    auto mo = digits(5, 2);
    auto da = digits(8, 2);
    auto hr = digits(11, 2);
    auto mn = digits(14, 2);
    auto sc = digits(17, 2);
    if (!yr || !mo || !da || !hr || !mn || !sc) return std::nullopt;
    if (s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ') || s[13] != ':' || s[16] != ':')
        return std::nullopt;

    size_t pos = 19;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
    }
    int tzOffsetSec = 0;
    if (pos < s.size()) {
        if (s[pos] == 'Z' || s[pos] == 'z') {
            tzOffsetSec = 0;
        } else if (s[pos] == '+' || s[pos] == '-') {
            int sign = (s[pos] == '+') ? 1 : -1;
            ++pos;
            auto tzh = digits(pos, 2);
            if (!tzh) return std::nullopt;
            pos += 2;
            int tzm = 0;
            if (pos < s.size() && s[pos] == ':') ++pos;
            if (pos + 2 <= s.size()) {
                auto parsedM = digits(pos, 2);
                if (!parsedM) return std::nullopt;
                tzm = *parsedM;
            }
            tzOffsetSec = sign * (*tzh * 3600 + tzm * 60);
        } else {
            return std::nullopt;
        }
    } else {
        return std::nullopt;  // require explicit tz (matches Python ends.tzinfo is not None)
    }

    std::tm tm{};
    tm.tm_year = *yr - 1900;
    tm.tm_mon  = *mo - 1;
    tm.tm_mday = *da;
    tm.tm_hour = *hr;
    tm.tm_min  = *mn;
    tm.tm_sec  = *sc;
    tm.tm_isdst = 0;
    std::time_t naive = _mkgmtime(&tm);
    if (naive == static_cast<std::time_t>(-1)) return std::nullopt;
    return naive - tzOffsetSec;
}

bool IsMembershipEndedLocally(const fs::path& localDir) {
    std::string raw = ReadSmallFile(localDir / L"membership_end", 256);
    if (raw.empty()) return false;
    auto ends = ParseIsoUtcEpoch(raw);
    if (!ends) return false;
    return std::time(nullptr) >= *ends;
}

void WriteMembershipEndFile(const fs::path& localDir, const std::optional<std::string>& endsAt) {
    std::error_code ec;
    fs::path p = localDir / L"membership_end";
    if (endsAt && !endsAt->empty()) {
        WriteTextFileAtomic(p, *endsAt);
    } else {
        fs::remove(p, ec);
    }
}

void TouchRevoked(const fs::path& localDir) {
    std::error_code ec;
    fs::create_directories(localDir, ec);
    std::ofstream f(localDir / L"revoked", std::ios::binary | std::ios::trunc);
}

void ClearRevoked(const fs::path& localDir) {
    std::error_code ec;
    fs::remove(localDir / L"revoked", ec);
}

bool HasRevokedMarker(const fs::path& localDir) {
    std::error_code ec;
    return fs::exists(localDir / L"revoked", ec);
}

bool IsReparsePoint(const fs::path& p) {
    DWORD attrs = GetFileAttributesW(p.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

bool HasAllowedLibraryParentAndExt(const fs::path& filePath, const fs::path& steamConfigDir) {
    std::string ext = ToLowerAscii(WideToUtf8(filePath.extension().wstring()));
    if (ext != ".lua" && ext != ".vdf") return false;

    std::error_code ec;
    fs::path parent = fs::weakly_canonical(filePath.parent_path(), ec);
    if (ec || parent.empty()) return false;

    for (const wchar_t* sub : {L"stplug-in", L"lua"}) {
        fs::path allowed = fs::weakly_canonical(steamConfigDir / sub, ec);
        if (ec || allowed.empty()) continue;
        if (NormalizePathKey(parent) == NormalizePathKey(allowed)) {
            return !IsReparsePoint(parent) && !IsReparsePoint(parent.parent_path());
        }
    }
    return false;
}

std::vector<fs::path> GetTrackedFilesForSteam(const fs::path& localDir, const std::string& steamInstallPath) {
    std::vector<fs::path> out;
    if (localDir.empty() || steamInstallPath.empty()) return out;
    std::string receiptsRaw = ReadSmallFile(localDir / L"receipts.json", 8 * 1024 * 1024);
    if (receiptsRaw.empty()) return out;

    fs::path steamConfigDir = fs::path(Utf8ToWide(steamInstallPath)) / L"config";
    std::unordered_set<std::string> seen;
    for (const std::string& rawPath : ExtractReceiptsFilePaths(receiptsRaw)) {
        if (rawPath.empty()) continue;
        fs::path fp(Utf8ToWide(rawPath));
        if (!HasAllowedLibraryParentAndExt(fp, steamConfigDir)) continue;
        std::string norm = NormalizePathKey(fp);
        if (seen.insert(norm).second) {
            out.push_back(fp);
        }
    }
    return out;
}

void SetBlockedLuaFiles(const std::vector<fs::path>& files) {
    std::lock_guard<std::mutex> lock(g_blockMutex);
    g_blockedPaths.clear();
    for (const auto& f : files) {
        std::string ext = ToLowerAscii(WideToUtf8(f.extension().wstring()));
        if (ext == ".lua") {
            g_blockedPaths.insert(NormalizePathKey(f));
        }
    }
}

bool ClearBlockedLuaFiles() {
    std::lock_guard<std::mutex> lock(g_blockMutex);
    bool wasNonEmpty = !g_blockedPaths.empty();
    g_blockedPaths.clear();
    return wasNonEmpty;
}

size_t PurgeTrackedFiles(const fs::path& localDir, const std::string& steamInstallPath, bool notifySteam) {
    auto tracked = GetTrackedFilesForSteam(localDir, steamInstallPath);
    if (tracked.empty()) return 0;

    fs::path backupDir = localDir / L"backups" / (L"engine_" + std::to_wstring(static_cast<long long>(std::time(nullptr))));
    size_t removed = 0;
    std::error_code ec;

    for (const auto& fp : tracked) {
        if (!fs::exists(fp, ec) || !fs::is_regular_file(fp, ec) || IsReparsePoint(fp)) continue;

        fs::create_directories(backupDir, ec);
        fs::path dstBackup = backupDir / (fp.parent_path().filename().wstring() + L"_" + fp.filename().wstring());
        fs::copy_file(fp, dstBackup, fs::copy_options::overwrite_existing, ec);

        if (fs::remove(fp, ec)) {
            ++removed;
            std::string ext = ToLowerAscii(WideToUtf8(fp.extension().wstring()));
            if (ext == ".lua") {
                std::lock_guard<std::mutex> lock(g_blockMutex);
                g_blockedPaths.insert(NormalizePathKey(fp));
            }
        }
    }

    if (removed > 0) {
        LOG_INFO("MembershipGuard: purged {} tracked files", removed);
        if (notifySteam) {
            LuaConfig::PruneBlockedOrMissing();
            Hooks_Package::NotifyLicenseChanged();
            CloudRedirectHost::SyncAppSet();
        }
    }
    return removed;
}

void UnloadTrackedInMemory(const std::vector<fs::path>& tracked) {
    SetBlockedLuaFiles(tracked);
    LuaConfig::PruneBlockedOrMissing();
    Hooks_Package::NotifyLicenseChanged();
    CloudRedirectHost::SyncAppSet();
}

bool IsValidDeviceId(std::string_view id) {
    if (id.size() < 32 || id.size() > 128) return false;
    for (unsigned char c : id) {
        if (!(std::isalnum(c) || c == '-' || c == '_')) return false;
    }
    return true;
}

bool ContainsAsciiInsensitive(std::string_view haystack, std::string_view needle) {
    return ToLowerAscii(haystack).find(ToLowerAscii(needle)) != std::string::npos;
}

enum class RemoteVerdict {
    Active,
    RevokedOrExpired,
    WrongDevice,
    Inconclusive,
};

struct RemoteOutcome {
    RemoteVerdict verdict = RemoteVerdict::Inconclusive;
    std::optional<std::string> membershipEndsAt;
};

RemoteOutcome QueryServerMembership(const fs::path& localDir, const fs::path& roamDir,
                                    uint32_t connectMs, uint32_t recvMs) {
    RemoteOutcome out;
    std::string sessRaw = ReadSmallFile(roamDir / L"session.json", 512 * 1024);
    if (sessRaw.empty()) return out;

    auto sess = ParseTopLevelScalars(sessRaw);
    auto tokIt = sess.find("access_token");
    if (tokIt == sess.end() || tokIt->second.kind != JsonScalar::String || tokIt->second.strVal.empty())
        return out;

    std::string deviceId = Trim(ReadSmallFile(localDir / L"device_id", 256));
    if (!IsValidDeviceId(deviceId)) {
        // Without X-Device-Id, device-bound accounts would get 403 and appear revoked.
        return out;
    }

    std::wstring hdrs = L"User-Agent: NotiTools/2.0\r\n";
    hdrs += L"Authorization: Bearer " + Utf8ToWide(tokIt->second.strVal) + L"\r\n";
    hdrs += L"X-Device-Id: " + Utf8ToWide(deviceId) + L"\r\n";

    auto r = OSTPlatform::Http::Execute(L"GET", kAuthMeUrl, nullptr, 0, hdrs.c_str(),
                                        connectMs, connectMs, recvMs, recvMs, 64 * 1024);
    if (!r.ok || r.status == 0) return out;

    if (r.status == 200) {
        auto info = ParseTopLevelScalars(r.body);
        auto endIt = info.find("membership_ends_at");
        if (endIt != info.end() && endIt->second.kind == JsonScalar::String && !endIt->second.strVal.empty()) {
            out.membershipEndsAt = endIt->second.strVal;
        }
        bool isAdm = info.count("is_admin") && info["is_admin"].boolVal;
        bool isBanned = info.count("is_banned") && info["is_banned"].boolVal;
        bool canAdd = info.count("can_add_games") && info["can_add_games"].boolVal;
        std::string tier = info.count("tier") ? ToLowerAscii(info["tier"].strVal) : "";

        if (isBanned || (!isAdm && !canAdd && tier == "free")) {
            out.verdict = RemoteVerdict::RevokedOrExpired;
        } else {
            out.verdict = RemoteVerdict::Active;
        }
        return out;
    }

    if (r.status == 403) {
        auto info = ParseTopLevelScalars(r.body);
        std::string detail = info.count("detail") ? info["detail"].strVal : r.body;
        if (ContainsAsciiInsensitive(detail, "cihaz") || ContainsAsciiInsensitive(detail, "bilgisayar")) {
            out.verdict = RemoteVerdict::WrongDevice;
        } else {
            out.verdict = RemoteVerdict::RevokedOrExpired;
        }
        return out;
    }

    // 401 (expired JWT / re-login) or 5xx: never purge blindly; local membership_end handles offline/expiry.
    return out;
}

bool HasAccessToken(const fs::path& roamDir) {
    std::string sessRaw = ReadSmallFile(roamDir / L"session.json", 512 * 1024);
    if (sessRaw.empty()) return false;
    auto sess = ParseTopLevelScalars(sessRaw);
    auto it = sess.find("access_token");
    return it != sess.end() && it->second.kind == JsonScalar::String && !it->second.strVal.empty();
}

void RunRemoteCheckOnce(const std::string& steamPath, const std::vector<std::string>& watchDirs) {
    fs::path localDir = GetLocalNotiDir();
    fs::path roamDir = GetRoamingNotiDir();
    if (localDir.empty() || steamPath.empty()) return;

    auto tracked = GetTrackedFilesForSteam(localDir, steamPath);
    if (tracked.empty()) return;

    if (!HasAccessToken(roamDir)) {
        if (HasRevokedMarker(localDir) || IsMembershipEndedLocally(localDir)) {
            TouchRevoked(localDir);
            PurgeTrackedFiles(localDir, steamPath, true);
        }
        return;
    }

    RemoteOutcome outcome = QueryServerMembership(localDir, roamDir, 5000, 10000);
    switch (outcome.verdict) {
    case RemoteVerdict::Active:
        ClearRevoked(localDir);
        WriteMembershipEndFile(localDir, outcome.membershipEndsAt);
        if (ClearBlockedLuaFiles() && !watchDirs.empty()) {
            LuaConfig::ReloadDirectories(watchDirs, false);
            Hooks_Package::NotifyLicenseChanged();
            CloudRedirectHost::SyncAppSet();
        }
        break;
    case RemoteVerdict::RevokedOrExpired:
        TouchRevoked(localDir);
        WriteMembershipEndFile(localDir, std::nullopt);
        PurgeTrackedFiles(localDir, steamPath, true);
        break;
    case RemoteVerdict::WrongDevice:
        UnloadTrackedInMemory(tracked);
        break;
    case RemoteVerdict::Inconclusive:
        if (HasRevokedMarker(localDir)) {
            PurgeTrackedFiles(localDir, steamPath, true);
        } else if (IsMembershipEndedLocally(localDir)) {
            UnloadTrackedInMemory(tracked);
        }
        break;
    }
}

} // namespace

void EnforceBeforeLoad(const std::string& steamInstallPath) {
    fs::path localDir = GetLocalNotiDir();
    fs::path roamDir = GetRoamingNotiDir();
    if (localDir.empty() || steamInstallPath.empty()) return;

    auto tracked = GetTrackedFilesForSteam(localDir, steamInstallPath);
    if (tracked.empty()) {
        ClearBlockedLuaFiles();
        return;
    }

    if (HasRevokedMarker(localDir)) {
        PurgeTrackedFiles(localDir, steamInstallPath, false);
        return;
    }

    if (IsMembershipEndedLocally(localDir)) {
        if (!HasAccessToken(roamDir)) {
            TouchRevoked(localDir);
            PurgeTrackedFiles(localDir, steamInstallPath, false);
            return;
        }
        // Ended locally while session exists: quick check in case user renewed via Discord.
        RemoteOutcome outcome = QueryServerMembership(localDir, roamDir, 3000, 4000);
        if (outcome.verdict == RemoteVerdict::Active) {
            ClearRevoked(localDir);
            WriteMembershipEndFile(localDir, outcome.membershipEndsAt);
            ClearBlockedLuaFiles();
            return;
        }
        if (outcome.verdict == RemoteVerdict::RevokedOrExpired) {
            TouchRevoked(localDir);
            WriteMembershipEndFile(localDir, std::nullopt);
            PurgeTrackedFiles(localDir, steamInstallPath, false);
            return;
        }
        // Offline or wrong device while locally expired: prevent loading tracked games in Steam.
        SetBlockedLuaFiles(tracked);
        return;
    }

    ClearBlockedLuaFiles();
}

bool ShouldSkipLuaFile(const std::string& filePath) {
    if (filePath.empty()) return false;
    std::string key = NormalizePathKey(fs::path(Utf8ToWide(filePath)));
    std::lock_guard<std::mutex> lock(g_blockMutex);
    return g_blockedPaths.contains(key);
}

void StartRemoteCheckAsync(const std::string& steamInstallPath,
                           const std::vector<std::string>& watchDirs) {
    if (g_running.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_steamPath = steamInstallPath;
        g_watchDirs = watchDirs;
        if (!g_stopEvent) {
            g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        } else {
            ResetEvent(g_stopEvent);
        }
    }

    OSTPlatform::Thread::StartDetached([]() -> uint32_t {
        while (g_running.load()) {
            std::string sp;
            std::vector<std::string> dirs;
            HANDLE stopEv = nullptr;
            {
                std::lock_guard<std::mutex> lock(g_stateMutex);
                sp = g_steamPath;
                dirs = g_watchDirs;
                stopEv = g_stopEvent;
            }
            RunRemoteCheckOnce(sp, dirs);
            if (!g_running.load() || !stopEv) break;
            if (WaitForSingleObject(stopEv, kRemoteCheckIntervalMs) == WAIT_OBJECT_0) break;
        }
        return 0;
    });
}

void Stop() {
    g_running.store(false);
    std::lock_guard<std::mutex> lock(g_stateMutex);
    if (g_stopEvent) {
        SetEvent(g_stopEvent);
    }
}

} // namespace MembershipGuard
