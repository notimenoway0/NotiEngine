#pragma once

#include <string>
#include <vector>

namespace MembershipGuard {

    // Synchronous pre-load check before LuaConfig::ParseDirectory.
    // Purges NotiTools-tracked .lua/_key.vdf files when revoked or confirmed expired,
    // or marks them blocked in memory when membership_end passed while offline.
    void EnforceBeforeLoad(const std::string& steamInstallPath);

    // Checked by LuaConfig::ParseFile so blocked/revoked files cannot be loaded
    // even on live directory watcher events.
    bool ShouldSkipLuaFile(const std::string& filePath);

    // Background /Auth/Me verification while Steam runs; purges or blocks
    // NotiTools-tracked games live if membership was revoked/expired/switched PC.
    void StartRemoteCheckAsync(const std::string& steamInstallPath,
                               const std::vector<std::string>& watchDirs);

    void Stop();

} // namespace MembershipGuard
