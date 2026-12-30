<div align="center">
  <img src="docs/logo-512.png" width="160" alt="NotiEngine logo">

  <h1>NotiEngine</h1>

  <p>
    <strong>Native Steam Hook Engine for NotiTools</strong>
  </p>

  <p>
    <img src="https://img.shields.io/badge/C%2B%2B-20%2B-2ea44f?logo=cplusplus&logoColor=white" alt="C++ 20+">
    <img src="https://img.shields.io/badge/CMake-3.20%2B-2ea44f?logo=cmake&logoColor=white" alt="CMake 3.20+">
    <img src="https://img.shields.io/badge/Windows-only-d73a49?logo=windows&logoColor=white" alt="Windows only">
  </p>

  <p>
    <a href="README.md">English</a>
    &nbsp;|&nbsp;
    <a href="README_ES.md">Español</a>
    &nbsp;|&nbsp;
    <a href="README_ZH.md">中文</a>
  </p>
</div>

## Features

### Core Unlocks
- Unlock unowned games and DLCs via Lua config (`<Steam>/config/stplug-in`).
- Auto-load depot decryption keys and access tokens from Lua config.
- Auto-fetch manifest request codes via `notiengine` / `steamrun`, or custom Lua `fetch_manifest_code` / `fetch_manifest_code_ex`.
- Pin specific manifests via `setManifestid`.

### Hot Reload
- Adding, modifying, deleting, or overwriting `.lua` files in any watched directory automatically triggers a reload without restarting Steam.

### Injection & Cloud
- Optional game-process DLL injection through `[[inject]]` entries in `notiengine.toml`.
- Optional Steam Cloud save redirection via `cloud_redirect.dll` (`[cloud]` in `notiengine.toml`).

### SteamStub & Ticket Support
- Local ConfigStore ticket fallback for SteamStub titles.
- Third-party retail CD key local response (`setlegacycdkey(appid, "KEY")`).
- Explicit ticket overrides via `setAppTicket(appid, "hex")` and `setETicket(appid, "hex")`.

### Stats & Online Fix
- Configure achievement SteamIDs via `setStat(appid, "steamid")`.
- Launch parameters `-onlinefix` and `-realappid` support.

## Configuration

Rename `notiengine.example.toml` to `notiengine.toml` and place it next to `steam.exe`.
If omitted, built-in hardened defaults are used automatically.

## Steam Version Compatibility

NotiEngine computes the SHA-256 of `steamclient64.dll` and `steamui.dll` on disk and fetches matching signature TOMLs from [`notimenoway0/NotiEngine-Patterns`](https://github.com/notimenoway0/NotiEngine-Patterns):

1. **jsDelivr CDN** — `https://cdn.jsdelivr.net/gh/notimenoway0/NotiEngine-Patterns@{channel}/{component}/{sha256}.toml`
2. **GitHub raw** — `https://raw.githubusercontent.com/notimenoway0/NotiEngine-Patterns/{channel}/{component}/{sha256}.toml`
3. **Local cache** — `<Steam>\notiengine\{channel}\{component}\{sha256}.toml`

## Debug Logging

Debug builds write per-module logs under `<Steam>/notiengine/`, controlled by `[log] level` in `notiengine.toml`.

## Build

```powershell
build.bat
```

Output (`build/Release/` and `build/Debug/`): `NotiEngine.dll`, `xinput1_4.dll`, `dwmapi.dll`.
