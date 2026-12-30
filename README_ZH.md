<div align="center">
  <img src="docs/logo-512.png" width="160" alt="NotiEngine 标志">

  <h1>NotiEngine</h1>

  <p>
    <strong>用于 NotiTools 的原生 Steam Hook 引擎</strong>
  </p>

  <p>
    <a href="README.md">English</a>
    &nbsp;|&nbsp;
    <a href="README_ES.md">Español</a>
    &nbsp;|&nbsp;
    <a href="README_ZH.md">中文</a>
  </p>
</div>

## 功能特性

- 通过 `<Steam>/config/stplug-in` 中的 Lua 配置解锁游戏和 DLC。
- 修改 `.lua` 文件时自动热重载，无需重启 Steam。
- 通过 `notiengine.toml` 中的 `[[inject]]` 进行可选 DLL 注入。
- 支持 `setAppTicket`、`setETicket`、`setlegacycdkey`、`setStat` 以及 `-onlinefix` / `-realappid`。
- 从 `notimenoway0/NotiEngine-Patterns` 自动获取签名并缓存至 `<Steam>\notiengine\`。

## 配置

将 `notiengine.example.toml` 重命名为 `notiengine.toml` 并放置在 `steam.exe` 同级目录。

## 构建

```powershell
build.bat
```

输出（`build/Release/` 与 `build/Debug/`）：`NotiEngine.dll`、`xinput1_4.dll`、`dwmapi.dll`。
