// dwmapi.dll HiJack Project - True Dynamic Wrapper
//
// Replaces the previous same-name PE forwarders. The old build exported every
// function as "/EXPORT:Func=DWMAPI.Func" — a forwarder to module name "DWMAPI",
// which is this proxy's OWN base name. Depending on loader order that forwarder
// resolves back to this module (circular), and newer SteamUI.dll builds statically
// import dwmapi!DwmSetWindowAttribute, so the circular forwarder makes SteamUI fail
// to bind at load time -> Steam "Failed to load steamui.dll".
//
// Fix (mirrors xinput1_4.cpp): load the real dwmapi from System32 by ABSOLUTE path
// at runtime and thunk through it. No forwarders, no same-name collision, and no
// extra files shipped — the genuine System32 dwmapi is used directly.
//
// Only the functions actually imported from the Steam directory are wrapped. A scan
// of every root Steam PE shows SteamUI.dll is the sole importer and needs only
// DwmSetWindowAttribute; the rest below are common dwmapi entry points exported as
// cheap insurance against a future SteamUI build adding a call.

#include <windows.h>
#include <string>
#include <cstring>

static HMODULE g_hRealDwm = nullptr;
static INIT_ONCE g_dwmInitOnce = INIT_ONCE_STATIC_INIT;

typedef HRESULT (WINAPI* DwmSetWindowAttribute_t)(HWND, DWORD, LPCVOID, DWORD);
typedef HRESULT (WINAPI* DwmGetWindowAttribute_t)(HWND, DWORD, PVOID, DWORD);
typedef HRESULT (WINAPI* DwmExtendFrameIntoClientArea_t)(HWND, const void*);
typedef HRESULT (WINAPI* DwmEnableBlurBehindWindow_t)(HWND, const void*);
typedef HRESULT (WINAPI* DwmIsCompositionEnabled_t)(BOOL*);
typedef HRESULT (WINAPI* DwmFlush_t)(void);
typedef HRESULT (WINAPI* DwmGetColorizationColor_t)(DWORD*, BOOL*);
typedef BOOL    (WINAPI* DwmDefWindowProc_t)(HWND, UINT, WPARAM, LPARAM, LRESULT*);
typedef HRESULT (WINAPI* DwmEnableComposition_t)(UINT);

static DwmSetWindowAttribute_t        o_DwmSetWindowAttribute        = nullptr;
static DwmGetWindowAttribute_t        o_DwmGetWindowAttribute        = nullptr;
static DwmExtendFrameIntoClientArea_t o_DwmExtendFrameIntoClientArea = nullptr;
static DwmEnableBlurBehindWindow_t    o_DwmEnableBlurBehindWindow    = nullptr;
static DwmIsCompositionEnabled_t      o_DwmIsCompositionEnabled      = nullptr;
static DwmFlush_t                     o_DwmFlush                     = nullptr;
static DwmGetColorizationColor_t      o_DwmGetColorizationColor      = nullptr;
static DwmDefWindowProc_t             o_DwmDefWindowProc             = nullptr;
static DwmEnableComposition_t         o_DwmEnableComposition         = nullptr;

// Bind to the genuine dwmapi in System32 (absolute path -> never resolves back to
// this proxy). The real dwmapi is normally already mapped, so this is a refcount bump.
static BOOL CALLBACK InitRealDwmApiCallback(PINIT_ONCE, PVOID, PVOID*)
{
    wchar_t sysDir[MAX_PATH];
    if (!GetSystemDirectoryW(sysDir, MAX_PATH)) return TRUE;
    std::wstring realPath = std::wstring(sysDir) + L"\\dwmapi.dll";

    HMODULE hMod = LoadLibraryW(realPath.c_str());
    if (!hMod) return TRUE;

    o_DwmSetWindowAttribute        = (DwmSetWindowAttribute_t)       GetProcAddress(hMod, "DwmSetWindowAttribute");
    o_DwmGetWindowAttribute        = (DwmGetWindowAttribute_t)       GetProcAddress(hMod, "DwmGetWindowAttribute");
    o_DwmExtendFrameIntoClientArea = (DwmExtendFrameIntoClientArea_t)GetProcAddress(hMod, "DwmExtendFrameIntoClientArea");
    o_DwmEnableBlurBehindWindow    = (DwmEnableBlurBehindWindow_t)   GetProcAddress(hMod, "DwmEnableBlurBehindWindow");
    o_DwmIsCompositionEnabled      = (DwmIsCompositionEnabled_t)     GetProcAddress(hMod, "DwmIsCompositionEnabled");
    o_DwmFlush                     = (DwmFlush_t)                    GetProcAddress(hMod, "DwmFlush");
    o_DwmGetColorizationColor      = (DwmGetColorizationColor_t)     GetProcAddress(hMod, "DwmGetColorizationColor");
    o_DwmDefWindowProc             = (DwmDefWindowProc_t)            GetProcAddress(hMod, "DwmDefWindowProc");
    o_DwmEnableComposition         = (DwmEnableComposition_t)        GetProcAddress(hMod, "DwmEnableComposition");
    g_hRealDwm = hMod;
    return TRUE;
}

void LoadRealDwmApi()
{
    InitOnceExecuteOnce(&g_dwmInitOnce, InitRealDwmApiCallback, nullptr, nullptr);
}

extern "C" {

HRESULT WINAPI DwmSetWindowAttribute(HWND hwnd, DWORD attr, LPCVOID pv, DWORD cb) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmSetWindowAttribute ? o_DwmSetWindowAttribute(hwnd, attr, pv, cb) : E_FAIL;
}
HRESULT WINAPI DwmGetWindowAttribute(HWND hwnd, DWORD attr, PVOID pv, DWORD cb) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmGetWindowAttribute ? o_DwmGetWindowAttribute(hwnd, attr, pv, cb) : E_FAIL;
}
HRESULT WINAPI DwmExtendFrameIntoClientArea(HWND hwnd, const void* pMarInset) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmExtendFrameIntoClientArea ? o_DwmExtendFrameIntoClientArea(hwnd, pMarInset) : E_FAIL;
}
HRESULT WINAPI DwmEnableBlurBehindWindow(HWND hwnd, const void* pBlurBehind) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmEnableBlurBehindWindow ? o_DwmEnableBlurBehindWindow(hwnd, pBlurBehind) : E_FAIL;
}
HRESULT WINAPI DwmIsCompositionEnabled(BOOL* pfEnabled) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmIsCompositionEnabled ? o_DwmIsCompositionEnabled(pfEnabled) : E_FAIL;
}
HRESULT WINAPI DwmFlush(void) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmFlush ? o_DwmFlush() : E_FAIL;
}
HRESULT WINAPI DwmGetColorizationColor(DWORD* pcrColorization, BOOL* pfOpaqueBlend) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmGetColorizationColor ? o_DwmGetColorizationColor(pcrColorization, pfOpaqueBlend) : E_FAIL;
}
BOOL WINAPI DwmDefWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT* plResult) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmDefWindowProc ? o_DwmDefWindowProc(hwnd, msg, wParam, lParam, plResult) : FALSE;
}
HRESULT WINAPI DwmEnableComposition(UINT uCompositionAction) {
    if (!g_hRealDwm) LoadRealDwmApi();
    return o_DwmEnableComposition ? o_DwmEnableComposition(uCompositionAction) : E_FAIL;
}

} // extern "C"

// Only inject when the host process is steam.exe (case-insensitive). LoadLibraryA
// guarantees OpenSteamTool.dll's DllMain runs at most once per process, so multiple
// hijack DLLs can call this without extra synchronisation.
BOOL NotiEngineLoad(HMODULE hSelf)
{
    wchar_t exePath[MAX_PATH];
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH))
    {
        const wchar_t* exeName = wcsrchr(exePath, L'\\');
        exeName = exeName ? exeName + 1 : exePath;
        if (_wcsicmp(exeName, L"steam.exe") != 0)
            return TRUE;
    }

    wchar_t selfPath[MAX_PATH];
    if (!GetModuleFileNameW(hSelf, selfPath, MAX_PATH))
        return FALSE;
    wchar_t* slash = wcsrchr(selfPath, L'\\');
    if (!slash)
        return FALSE;
    *(slash + 1) = L'\0';
    std::wstring enginePath = std::wstring(selfPath) + L"NotiEngine.dll";
    return LoadLibraryW(enginePath.c_str()) != NULL;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD dwReason, PVOID pvReserved)
{
    switch (dwReason)
    {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        if (!NotiEngineLoad(hModule))
            return FALSE;
        break;
    case DLL_THREAD_ATTACH:
    case DLL_THREAD_DETACH:
    case DLL_PROCESS_DETACH:
        break;
    }
    return TRUE;
}
