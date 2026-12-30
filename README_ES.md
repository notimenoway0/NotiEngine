<div align="center">
  <img src="docs/logo-512.png" width="160" alt="Logo de NotiEngine">

  <h1>NotiEngine</h1>

  <p>
    <strong>Motor nativo de hooks de Steam para NotiTools</strong>
  </p>

  <p>
    <a href="README.md">English</a>
    &nbsp;|&nbsp;
    <a href="README_ES.md">Español</a>
    &nbsp;|&nbsp;
    <a href="README_ZH.md">中文</a>
  </p>
</div>

## Características

- Desbloqueo de juegos y DLCs mediante configuración Lua en `<Steam>/config/stplug-in`.
- Recarga automática en caliente al modificar archivos `.lua`.
- Inyección opcional de DLL mediante `[[inject]]` en `notiengine.toml`.
- Resolución local de claves y tickets (`setAppTicket`, `setETicket`, `setlegacycdkey`, `setStat`).
- Firmas dinámicas desde `notimenoway0/NotiEngine-Patterns` con caché local en `<Steam>\notiengine\`.

## Configuración

Renombra `notiengine.example.toml` a `notiengine.toml` junto a `steam.exe`.

## Compilación

```powershell
build.bat
```

Salida (`build/Release/` y `build/Debug/`): `NotiEngine.dll`, `xinput1_4.dll`, `dwmapi.dll`.
