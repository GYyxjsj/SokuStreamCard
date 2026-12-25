#include "window_hook.h"
#include "config.h"
#include "state.h"
#include "rating_client.h"
#include "card_renderer.h"
#include <algorithm>
#include <cmath>
#include <intrin.h>
#include <tlhelp32.h>

// ---------------------------------------------------------------------------
// IAT 写入
// ---------------------------------------------------------------------------
static bool PatchIat(HMODULE module, const char* dllName, const char* funcName, void* replacement, void** origOut) {
    if (!module || !dllName || !funcName || !replacement) return false;
    BYTE* base = reinterpret_cast<BYTE*>(module);
    IMAGE_DOS_HEADER* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS32* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return false;
    IMAGE_IMPORT_DESCRIPTOR* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name; ++desc) {
        const char* name = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(name, dllName) != 0) continue;
        IMAGE_THUNK_DATA32* orig = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        IMAGE_THUNK_DATA32* iat = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + desc->FirstThunk);
        for (int i = 0; orig[i].u1.AddressOfData; ++i) {
            if (IMAGE_SNAP_BY_ORDINAL32(orig[i].u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + orig[i].u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(ibn->Name), funcName) != 0) continue;
            DWORD oldProt = 0;
            if (!::VirtualProtect(&iat[i].u1.Function, sizeof(DWORD), PAGE_READWRITE, &oldProt)) return false;
            DWORD* slot = reinterpret_cast<DWORD*>(&iat[i].u1.Function);
            if (origOut) *origOut = reinterpret_cast<void*>(*slot);
            *slot = reinterpret_cast<DWORD>(replacement);
            DWORD dummy = 0;
            ::VirtualProtect(&iat[i].u1.Function, sizeof(DWORD), oldProt, &dummy);
            ::FlushInstructionCache(::GetCurrentProcess(), NULL, 0);
            LOGF("IAT patched: %s!%s at 0x%08lX", dllName, funcName, (unsigned long)(uintptr_t)slot);
            return true;
        }
    }
    return false;
}

static bool PatchVtableSlot(void*** vtblPtr, int index, void* replacement, void** origOut) {
    if (!vtblPtr || !*vtblPtr || !replacement) return false;
    void** vtbl = *vtblPtr;
    DWORD oldProt = 0;
    if (!::VirtualProtect(&vtbl[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    if (origOut) *origOut = vtbl[index];
    vtbl[index] = replacement;
    DWORD dummy = 0;
    ::VirtualProtect(&vtbl[index], sizeof(void*), oldProt, &dummy);
    ::FlushInstructionCache(::GetCurrentProcess(), &vtbl[index], sizeof(void*));
    return true;
}

// ---------------------------------------------------------------------------
// 窗口 API 钩子
// ---------------------------------------------------------------------------
typedef HWND (WINAPI *CreateWindowExAFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef BOOL (WINAPI *GetWindowInfoFn)(HWND, PWINDOWINFO);

static CreateWindowExAFn s_origCreateWindowExA = nullptr;
static GetWindowInfoFn s_origGetWindowInfo = nullptr;

static bool IsGameClassName(LPCSTR lpClassName) {
    if (!lpClassName) return false;
    return strstr(lpClassName, "th123") != nullptr || _stricmp(lpClassName, "th123") == 0;
}

static HWND WINAPI MyCreateWindowExA(DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName, DWORD dwStyle,
                                     int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu,
                                     HINSTANCE hInstance, LPVOID lpParam) {
    // 兼容类名不是 th123_110a 的启动器/版本：只处理顶层、默认小尺寸的主窗口
    const bool looksLikeMainWnd = IsGameClassName(lpClassName) ||
                                  (!hWndParent && (dwStyle & WS_OVERLAPPEDWINDOW) &&
                                   nWidth > 0 && nHeight > 0 && nWidth <= 800 && nHeight <= 600);
    if (g_cfg.borderlessFullscreen && looksLikeMainWnd) {
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        POINT origin = { 0, 0 };
        HMONITOR mon = ::MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
        if (mon && ::GetMonitorInfoW(mon, &mi)) {
            DWORD visible = dwStyle & WS_VISIBLE;
            dwStyle = WS_POPUP | visible;
            X = mi.rcMonitor.left;
            Y = mi.rcMonitor.top;
            nWidth = mi.rcMonitor.right - mi.rcMonitor.left;
            nHeight = mi.rcMonitor.bottom - mi.rcMonitor.top;
            LOGF("CreateWindowExA -> borderless %dx%d at (%d,%d)", nWidth, nHeight, X, Y);
        }
    }
    HWND hwnd = s_origCreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight,
                                 hWndParent, hMenu, hInstance, lpParam);
    if (g_cfg.borderlessFullscreen) {
        RECT wr = {0,0,0,0};
        if (hwnd) ::GetWindowRect(hwnd, &wr);
        LOGF("CreateWindowExA returned hwnd=0x%08lX rect=(%ld,%ld,%ld,%ld) style=0x%08lX", (unsigned long)(uintptr_t)hwnd, wr.left, wr.top, wr.right, wr.bottom, hwnd ? (unsigned long)::GetWindowLongW(hwnd, GWL_STYLE) : 0ul);
    }
    return hwnd;
}

static BOOL WINAPI MyGetWindowInfo(HWND hwnd, PWINDOWINFO pwi) {
    BOOL ret = s_origGetWindowInfo(hwnd, pwi);
    if (g_cfg.borderlessFullscreen && pwi) {
        // 游戏内部始终按 640x480 逻辑分辨率工作
        pwi->rcClient.left = 0;
        pwi->rcClient.top = 0;
        pwi->rcClient.right = 640;
        pwi->rcClient.bottom = 480;
    }
    return ret;
}

// ---------------------------------------------------------------------------
// D3D9 钩子 + 居中 4:3 合成
// ---------------------------------------------------------------------------
typedef HRESULT (STDMETHODCALLTYPE *CreateDeviceFn)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                    D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
typedef HRESULT (STDMETHODCALLTYPE *ResetFn)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
typedef HRESULT (STDMETHODCALLTYPE *PresentFn)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT (STDMETHODCALLTYPE *BeginSceneFn)(IDirect3DDevice9*);
typedef HRESULT (STDMETHODCALLTYPE *EndSceneFn)(IDirect3DDevice9*);
typedef HRESULT (STDMETHODCALLTYPE *SetRenderTargetFn)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
typedef HRESULT (STDMETHODCALLTYPE *SetDepthStencilFn)(IDirect3DDevice9*, IDirect3DSurface9*);
typedef HRESULT (STDMETHODCALLTYPE *SetViewportFn)(IDirect3DDevice9*, const D3DVIEWPORT9*);
typedef HRESULT (STDMETHODCALLTYPE *StretchRectFn)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE);
typedef HRESULT (STDMETHODCALLTYPE *SwapPresentFn)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);

static CreateDeviceFn s_origCreateDevice = nullptr;
static ResetFn s_origReset = nullptr;
static PresentFn s_origPresent = nullptr;
static BeginSceneFn s_origBeginScene = nullptr;
static EndSceneFn s_origEndScene = nullptr;
static SetRenderTargetFn s_origSetRenderTarget = nullptr;
static SetDepthStencilFn s_origSetDepthStencil = nullptr;
static SetViewportFn s_origSetViewport = nullptr;
static StretchRectFn s_origStretchRect = nullptr;
static SwapPresentFn s_origSwapPresent = nullptr;

static IDirect3DDevice9* s_dev = nullptr;
static IDirect3DSwapChain9* s_swapChain = nullptr;
static IDirect3DSurface9* s_backBuffer = nullptr;
static IDirect3DSurface9* s_gameRT = nullptr;
static IDirect3DSurface9* s_gameDepth = nullptr;
static UINT s_fullW = 0;
static UINT s_fullH = 0;

// 窗口模式下动态选择 4:3 游戏区 + 左右卡片栏的后缓冲/客户区像素尺寸（与显示器实际物理像素一致），
// 客户区与后缓冲 1:1，避免交换链/DWM 缩放发糊；中间游戏区尽量大，左右各留约 13% 宽度放卡片。
static UINT s_wideW = 0;
static UINT s_wideH = 0;
static const double kWideAspect = 2500.0 / 1488.0;
static HWND s_wideHwnd = nullptr;
static bool s_wideEnabled = false;
static bool s_inWindowAdjust = false;
static bool s_inFullscreen = false;
static bool s_savedWindowValid = false;
static LONG_PTR s_savedStyle = 0;
static LONG_PTR s_savedExStyle = 0;
static RECT s_savedRect = {0, 0, 0, 0};
static LONG_PTR s_lastNormalStyle = 0;
static LONG_PTR s_lastNormalExStyle = 0;
static RECT s_lastNormalRect = {0, 0, 0, 0};
static bool s_lastNormalValid = false;
static WNDPROC s_prevWndProc = nullptr;
static bool s_wndProcHooked = false;
static bool s_userResized = false;
static int s_dragStartClientW = 0;
static int s_dragStartClientH = 0;
static RECT s_dragStartRect = {};
static POINT s_dragStartCursor = {};
static bool s_dragStartValid = false;
static RECT s_restoreNormalRect = {};
static ULONGLONG s_restoreNormalUntil = 0;
static bool s_restoreNormalPending = false;
static ULONGLONG s_fsTopTick = 0;
static RECT s_savedUserRect = {};
static int s_savedUserClientW = 0;
static int s_savedUserClientH = 0;
static bool s_savedUserRectValid = false;
static bool s_restoreUserRectPending = false;
static ULONGLONG s_restoreUserRectUntil = 0;
static wchar_t s_winStatePathW[MAX_PATH] = L"";
static bool s_havePresentParams = false;
static D3DPRESENT_PARAMETERS s_lastPp;
static UINT s_pendingW = 0;
static UINT s_pendingH = 0;
static ULONGLONG s_pendingSince = 0;

static void ComputeWideClientSize(HWND hwnd) {
    int workW = 1920, workH = 1080;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = hwnd ? ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
    if (mon && ::GetMonitorInfoW(mon, &mi)) {
        workW = mi.rcWork.right - mi.rcWork.left;
        workH = mi.rcWork.bottom - mi.rcWork.top;
    }
    int ncW = 16, ncH = 39;
    if (hwnd) {
        RECT wr, cr;
        if (::GetWindowRect(hwnd, &wr) && ::GetClientRect(hwnd, &cr)) {
            ncW = (wr.right - wr.left) - (cr.right - cr.left);
            ncH = (wr.bottom - wr.top) - (cr.bottom - cr.top);
            if (ncW < 0) ncW = 0;
            if (ncH < 0) ncH = 0;
        }
    }
    const int maxCw = (std::max)(640, workW - ncW);
    const int maxCh = (std::max)(480, workH - ncH);
    const double sideRatio = 0.13;
    double contentW = (double)maxCh * 4.0 / 3.0;
    const double maxContentByWidth = (double)maxCw / (1.0 + 2.0 * sideRatio);
    if (contentW > maxContentByWidth) contentW = maxContentByWidth;
    if (contentW < 640.0) contentW = 640.0;
    double contentH = contentW * 3.0 / 4.0;
    if (contentH > (double)maxCh) {
        contentH = (double)maxCh;
        contentW = contentH * 4.0 / 3.0;
    }
    const int side = (int)(contentW * sideRatio + 0.5);
    int cw = (int)(contentW + 0.5) + side * 2;
    int ch = (int)(contentH + 0.5);
    if (cw > maxCw) cw = maxCw;
    if (ch > maxCh) ch = maxCh;
    s_wideW = (UINT)((std::max)(640, cw) & ~1);
    s_wideH = (UINT)((std::max)(480, ch) & ~1);
    LOGF("wide: monitor work=%dx%d frame=%dx%d -> target client %ux%u", workW, workH, ncW, ncH, s_wideW, s_wideH);
}

// 游戏自身 Alt+Enter 进入全屏时，转成覆盖显示器的无边框窗口（不改显示模式），
// 后缓冲仍按显示器物理分辨率做 4:3 游戏区 + 左右卡片栏；退出时恢复原窗口样式和宽窗口。
static void EnterBorderlessFullscreen(HWND hwnd, UINT* outW, UINT* outH) {
    if (outW) *outW = 0;
    if (outH) *outH = 0;
    if (!hwnd || !::IsWindow(hwnd)) return;
    if (!s_inFullscreen) {
        s_restoreNormalPending = false;
        const LONG_PTR curStyle = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
        if ((curStyle & WS_CAPTION) != WS_CAPTION && s_lastNormalValid) {
            // WindowResizer 已经先把窗口切成无边框全屏了；恢复时用之前记下的普通宽窗口状态
            s_savedStyle = s_lastNormalStyle;
            s_savedExStyle = s_lastNormalExStyle;
            s_savedRect = s_lastNormalRect;
        } else {
            s_savedStyle = curStyle;
            s_savedExStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            ::GetWindowRect(hwnd, &s_savedRect);
        }
        s_savedWindowValid = true;
        s_inFullscreen = true;
    }
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !::GetMonitorInfoW(mon, &mi)) return;
    const int x = mi.rcMonitor.left;
    const int y = mi.rcMonitor.top;
    const int w = mi.rcMonitor.right - mi.rcMonitor.left;
    const int h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    LONG_PTR st = s_savedStyle;
    st &= ~(LONG_PTR)(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
    st |= WS_POPUP | WS_VISIBLE;
    LONG_PTR ex = s_savedExStyle;
    ex &= ~(LONG_PTR)(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE);
    ::SetWindowLongPtrW(hwnd, GWL_STYLE, st);
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    ::SetWindowPos(hwnd, HWND_TOP, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ::SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    ::SetForegroundWindow(hwnd);
    ::SetFocus(hwnd);
    RECT cr;
    if (::GetClientRect(hwnd, &cr)) {
        if (outW) *outW = (UINT)(cr.right - cr.left);
        if (outH) *outH = (UINT)(cr.bottom - cr.top);
    }
    LOGF("fullscreen: borderless window %dx%d at %d,%d topmost=%d actualClient=%ux%u",
         w, h, x, y, (::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) ? 1 : 0,
         outW ? *outW : 0, outH ? *outH : 0);
}

static void ExitBorderlessFullscreen() {
    if (!s_inFullscreen) return;
    s_inFullscreen = false;
    HWND hwnd = s_wideHwnd;
    if (hwnd && ::IsWindow(hwnd) && s_savedWindowValid) {
        ::SetWindowLongPtrW(hwnd, GWL_STYLE, s_savedStyle);
        ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, s_savedExStyle);
        const int sw = s_savedRect.right - s_savedRect.left;
        const int sh = s_savedRect.bottom - s_savedRect.top;
        ::SetWindowPos(hwnd, HWND_NOTOPMOST, s_savedRect.left, s_savedRect.top, sw, sh, SWP_NOACTIVATE);
        ::SetWindowPos(hwnd, HWND_TOP, s_savedRect.left, s_savedRect.top, sw, sh,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    s_savedWindowValid = false;
}

static bool WindowClientCoversMonitor(HWND hwnd, MONITORINFO* outMi = nullptr) {
    if (!hwnd || !::IsWindow(hwnd)) return false;
    RECT cr;
    if (!::GetClientRect(hwnd, &cr)) return false;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !::GetMonitorInfoW(mon, &mi)) return false;
    if (outMi) *outMi = mi;
    const int mw = mi.rcMonitor.right - mi.rcMonitor.left;
    const int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return (cr.right - cr.left) >= mw - 2 && (cr.bottom - cr.top) >= mh - 2;
}

static bool WindowLooksFullscreen(HWND hwnd) {
    if (!hwnd || !::IsWindow(hwnd)) return false;
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION) return true;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !::GetMonitorInfoW(mon, &mi)) return false;
    RECT wr;
    if (!::GetWindowRect(hwnd, &wr)) return false;
    const int mw = mi.rcMonitor.right - mi.rcMonitor.left;
    const int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return (wr.right - wr.left) >= mw - 2 && (wr.bottom - wr.top) >= mh - 2;
}

static void RememberNormalWindow(HWND hwnd) {
    if (!hwnd || !::IsWindow(hwnd) || s_inFullscreen) return;
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION || ::IsZoomed(hwnd)) return;
    RECT wr;
    if (!::GetWindowRect(hwnd, &wr)) return;
    s_lastNormalStyle = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
    s_lastNormalExStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    s_lastNormalRect = wr;
    s_lastNormalValid = true;
}

// 从全屏退出后，WindowResizer 有时会在 Reset 完成后把窗口重新改成错误的小尺寸；
// 在短时间内把窗口恢复为退出前的普通宽窗口位置和大小，一旦用户开始拖拽就立即放弃。
static void ApplyPendingWindowRestore() {
    if (!s_restoreNormalPending) return;
    const ULONGLONG now = ::GetTickCount64();
    if (now > s_restoreNormalUntil) {
        s_restoreNormalPending = false;
        return;
    }
    if (s_inFullscreen || s_inWindowAdjust || s_dragStartValid) return;
    HWND h = s_wideHwnd;
    if (!h || !::IsWindow(h) || ::IsIconic(h) || ::IsZoomed(h)) return;
    const LONG style = ::GetWindowLongW(h, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION || (style & WS_POPUP) != 0) return;
    RECT wr;
    if (!::GetWindowRect(h, &wr)) return;
    const int tw = s_restoreNormalRect.right - s_restoreNormalRect.left;
    const int th = s_restoreNormalRect.bottom - s_restoreNormalRect.top;
    if (tw < 320 || th < 240) { s_restoreNormalPending = false; return; }
    if (abs(wr.left - s_restoreNormalRect.left) <= 2 && abs(wr.top - s_restoreNormalRect.top) <= 2 &&
        abs((wr.right - wr.left) - tw) <= 2 && abs((wr.bottom - wr.top) - th) <= 2) {
        return; // 已经是退出前尺寸，继续保持监听直到窗口稳定
    }
    s_inWindowAdjust = true;
    ::SetWindowPos(h, HWND_TOP, s_restoreNormalRect.left, s_restoreNormalRect.top, tw, th,
                   SWP_NOZORDER | SWP_NOACTIVATE);
    s_inWindowAdjust = false;
    LOGF("fullscreen exit: restore normal window to (%ld,%ld) %dx%d", s_restoreNormalRect.left, s_restoreNormalRect.top, tw, th);
}

// 全屏且窗口处于前台时，周期性把自己提到 topmost 最上层，避免任务栏盖住底部卡片/画面。
static void KeepFullscreenOnTop() {
    if (!s_inFullscreen || !s_wideHwnd || !::IsWindow(s_wideHwnd)) return;
    if (::GetForegroundWindow() != s_wideHwnd) return;
    const ULONGLONG now = ::GetTickCount64();
    if (now - s_fsTopTick < 250) return;
    s_fsTopTick = now;
    ::SetWindowPos(s_wideHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void EnsureWinStatePath() {
    if (s_winStatePathW[0]) return;
    HMODULE hm = nullptr;
    if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(&EnsureWinStatePath), &hm) && hm) {
        if (::GetModuleFileNameW(hm, s_winStatePathW, MAX_PATH) > 0) {
            ::PathRemoveFileSpecW(s_winStatePathW);
            ::PathAppendW(s_winStatePathW, L"SokuStreamCard.ini");
        }
    }
}

static void LoadSavedWindowRect() {
    EnsureWinStatePath();
    if (!s_winStatePathW[0]) return;
    wchar_t wbuf[32] = L"", hbuf[32] = L"", xbuf[32] = L"", ybuf[32] = L"";
    ::GetPrivateProfileStringW(L"Window", L"Width", L"", wbuf, _countof(wbuf), s_winStatePathW);
    ::GetPrivateProfileStringW(L"Window", L"Height", L"", hbuf, _countof(hbuf), s_winStatePathW);
    ::GetPrivateProfileStringW(L"Window", L"X", L"", xbuf, _countof(xbuf), s_winStatePathW);
    ::GetPrivateProfileStringW(L"Window", L"Y", L"", ybuf, _countof(ybuf), s_winStatePathW);
    wchar_t cwbuf[32] = L"", chbuf[32] = L"";
    ::GetPrivateProfileStringW(L"Window", L"ClientWidth", L"", cwbuf, _countof(cwbuf), s_winStatePathW);
    ::GetPrivateProfileStringW(L"Window", L"ClientHeight", L"", chbuf, _countof(chbuf), s_winStatePathW);
    if (!wbuf[0] || !hbuf[0] || !xbuf[0] || !ybuf[0]) return;
    int w = _wtoi(wbuf), h = _wtoi(hbuf), x = _wtoi(xbuf), y = _wtoi(ybuf);
    if (w < 640 || h < 360) return;
    // 位置尺寸按当前显示器工作区做一次安全修正，避免换分辨率后窗口跑到屏幕外
    RECT desired = { x, y, x + w, y + h };
    HMONITOR mon = ::MonitorFromRect(&desired, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (mon && ::GetMonitorInfoW(mon, &mi)) {
        const int workW = mi.rcWork.right - mi.rcWork.left;
        const int workH = mi.rcWork.bottom - mi.rcWork.top;
        if (w > workW) { w = workW; h = (int)((double)w / kWideAspect + 0.5); }
        if (h > workH) { h = workH; w = (int)((double)h * kWideAspect + 0.5); }
        if (w < 640) { w = (std::min)(640, workW); h = (int)((double)w / kWideAspect + 0.5); }
        if (x > mi.rcWork.right - w) x = mi.rcWork.right - w;
        if (y > mi.rcWork.bottom - h) y = mi.rcWork.bottom - h;
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
    }
    s_savedUserRect = { x, y, x + w, y + h };
    const int scw = _wtoi(cwbuf), sch = _wtoi(chbuf);
    if (scw >= 320 && sch >= 240) {
        const double car = (double)scw / (double)sch;
        if (car >= kWideAspect * 0.95 && car <= kWideAspect * 1.05) {
            s_savedUserClientW = scw;
            s_savedUserClientH = sch;
        }
    }
    s_savedUserRectValid = true;
    s_restoreUserRectPending = true;
    s_restoreUserRectUntil = ::GetTickCount64() + 15000;
    LOGF("window: loaded saved normal rect (%d,%d) %dx%d", x, y, w, h);
}

static void SaveSavedWindowRect(HWND h) {
    if (!h || !::IsWindow(h) || s_inFullscreen || s_inWindowAdjust || ::IsIconic(h) || ::IsZoomed(h)) return;
    const LONG style = ::GetWindowLongW(h, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION || (style & WS_POPUP) != 0) return;
    RECT wr, cr;
    if (!::GetWindowRect(h, &wr) || !::GetClientRect(h, &cr)) return;
    const int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
    const int w = wr.right - wr.left, hh = wr.bottom - wr.top;
    if (cw < 320 || ch < 240 || w < 640 || hh < 360) return;
    const double ar = (double)cw / (double)ch;
    if (ar < kWideAspect * 0.95 || ar > kWideAspect * 1.05) return; // 不保存 4:3/异常状态
    EnsureWinStatePath();
    if (!s_winStatePathW[0]) return;
    wchar_t buf[32];
    swprintf_s(buf, L"%d", (int)wr.left); ::WritePrivateProfileStringW(L"Window", L"X", buf, s_winStatePathW);
    swprintf_s(buf, L"%d", (int)wr.top); ::WritePrivateProfileStringW(L"Window", L"Y", buf, s_winStatePathW);
    swprintf_s(buf, L"%d", w); ::WritePrivateProfileStringW(L"Window", L"Width", buf, s_winStatePathW);
    swprintf_s(buf, L"%d", hh); ::WritePrivateProfileStringW(L"Window", L"Height", buf, s_winStatePathW);
    swprintf_s(buf, L"%d", cw); ::WritePrivateProfileStringW(L"Window", L"ClientWidth", buf, s_winStatePathW);
    swprintf_s(buf, L"%d", ch); ::WritePrivateProfileStringW(L"Window", L"ClientHeight", buf, s_winStatePathW);
    ::WritePrivateProfileStringW(nullptr, nullptr, nullptr, s_winStatePathW); // 立即刷盘，避免异常退出丢记录
    s_savedUserRect = wr;
    s_savedUserClientW = cw;
    s_savedUserClientH = ch;
    s_savedUserRectValid = true;
    s_restoreUserRectPending = false;
    LOGF("window: saved normal rect (%ld,%ld) %dx%d", wr.left, wr.top, w, hh);
}

// 游戏启动后 WindowResizer 会把它记住的 4:3 尺寸/位置套回来；这里在启动后的短时间内
// 重新应用玩家上次关闭游戏时留下的宽屏位置和大小，用户一动窗口就停止接管。
static void ApplySavedWindowRect() {
    if (!s_restoreUserRectPending || !s_savedUserRectValid) return;
    if (::GetTickCount64() > s_restoreUserRectUntil) {
        s_restoreUserRectPending = false;
        return;
    }
    if (s_inFullscreen || s_inWindowAdjust || s_dragStartValid) return;
    HWND h = s_wideHwnd;
    if (!h || !::IsWindow(h) || ::IsIconic(h) || ::IsZoomed(h)) return;
    const LONG style = ::GetWindowLongW(h, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION || (style & WS_POPUP) != 0) return;
    RECT wr;
    if (!::GetWindowRect(h, &wr)) return;
    const int tw = s_savedUserRect.right - s_savedUserRect.left;
    const int th = s_savedUserRect.bottom - s_savedUserRect.top;
    if (abs(wr.left - s_savedUserRect.left) <= 2 && abs(wr.top - s_savedUserRect.top) <= 2 &&
        abs((wr.right - wr.left) - tw) <= 2 && abs((wr.bottom - wr.top) - th) <= 2) {
        return;
    }
    s_inWindowAdjust = true;
    ::SetWindowPos(h, HWND_TOP, s_savedUserRect.left, s_savedUserRect.top, tw, th,
                   SWP_NOZORDER | SWP_NOACTIVATE);
    s_inWindowAdjust = false;
    LOGF("window: restore saved rect (%ld,%ld) %dx%d", s_savedUserRect.left, s_savedUserRect.top, tw, th);
}

static void SyncWindowFullscreenState(HWND hwnd) {
    if (!hwnd || !::IsWindow(hwnd) || ::IsIconic(hwnd) || s_inWindowAdjust) return;
    if (!s_inFullscreen) {
        // WindowResizer 用无边框窗口/全屏窗口切全屏时，把游戏窗口真正铺满整个显示器，
        // 这样 4:3 游戏区两侧就有空间放卡片，而不是只留一个 4:3 小窗。
        if (WindowLooksFullscreen(hwnd) && !WindowClientCoversMonitor(hwnd)) {
            UINT w = 0, h = 0;
            EnterBorderlessFullscreen(hwnd, &w, &h);
            LOGF("fullscreen: expand WindowResizer fullscreen window to monitor cover");
        }
    } else {
        if (!WindowClientCoversMonitor(hwnd)) {
            ExitBorderlessFullscreen();
            LOGF("fullscreen: leave monitor cover, restore windowed");
        }
    }
}

static bool s_d3dActive = false;
static bool s_inComposition = false;
static bool s_composeSceneOpen = false;
// Present 线程只置这个请求位；真正的合成挪到游戏线程的 MyBeginScene 里执行（设备只被一个线程访问，见 MyBeginScene 注释）
static volatile LONG s_composeRequested = 0;
static LONG CALLBACK CrashVeh(PEXCEPTION_POINTERS ep);

static void CrashDescribe(DWORD addr, wchar_t* name, size_t cap, DWORD* off) {
    name[0] = L'?'; name[1] = 0; *off = addr;
    if (!addr) return;
    HMODULE mod = nullptr;
    if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(static_cast<uintptr_t>(addr)), &mod) && mod) {
        if (::GetModuleFileNameW(mod, name, (DWORD)cap)) {
            *off = addr - static_cast<DWORD>(reinterpret_cast<uintptr_t>(mod));
        }
    }
}

static void CrashWrite(const char* text) {
    const wchar_t* dir = Config_GetDirW();
    if (!dir || !dir[0]) return;
    wchar_t path[MAX_PATH];
    swprintf_s(path, L"%s\\SokuStreamCard_crash.log", dir);
    HANDLE f = ::CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    ::SetFilePointer(f, 0, nullptr, FILE_END);
    DWORD written = 0;
    ::WriteFile(f, text, (DWORD)strlen(text), &written, nullptr);
    ::CloseHandle(f);
}

static LONG CALLBACK CrashVeh(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    EXCEPTION_RECORD* er = ep->ExceptionRecord;
    if (er->ExceptionCode == 0x406D1388) return EXCEPTION_CONTINUE_SEARCH; // thread name
    char line[1024];
    wchar_t mod[MAX_PATH]; DWORD off = 0;
    CrashDescribe(static_cast<DWORD>(reinterpret_cast<uintptr_t>(er->ExceptionAddress)), mod, MAX_PATH, &off);
    int n = snprintf(line, sizeof(line), "[crash] code=0x%08lX flags=0x%lX addr=%p %ls+0x%lX\r\n",
                     (unsigned long)er->ExceptionCode, (unsigned long)er->ExceptionFlags,
                     er->ExceptionAddress, mod, (unsigned long)off);
    CrashWrite(line);
#ifdef _M_IX86
    CONTEXT* ctx = ep->ContextRecord;
    n = snprintf(line, sizeof(line), "[crash] eip=%08lX esp=%08lX ebp=%08lX eax=%08lX\r\n",
                 (unsigned long)ctx->Eip, (unsigned long)ctx->Esp,
                 (unsigned long)ctx->Ebp, (unsigned long)ctx->Eax);
    CrashWrite(line);
    const DWORD* sp = reinterpret_cast<const DWORD*>(ctx->Esp);
    for (int i = 0; i < 24; ++i) {
        DWORD v = 0;
        if (IsReadablePtr(sp + i, 4)) v = sp[i];
        DWORD moff = 0;
        CrashDescribe(v, mod, MAX_PATH, &moff);
        n = snprintf(line, sizeof(line), "[crash] stack[%02d] %08lX %ls+0x%lX\r\n", i, (unsigned long)v, mod, (unsigned long)moff);
        CrashWrite(line);
    }
#endif
    return EXCEPTION_CONTINUE_SEARCH;
}
// 游戏显式切到离屏 RenderTarget（符卡/特效）时为 true；此时 BeginScene 不强行切回 s_gameRT
static bool s_gameUsesOffscreenRT = false;
static volatile LONG s_dbgBeginCount = 0;
static volatile LONG s_dbgSetRtCount = 0;
static volatile LONG s_dbgOffscreenCount = 0;
static volatile LONG s_dbgMainRtCount = 0;
static volatile LONG s_dbgComposePresentCount = 0;
static volatile LONG s_dbgComposeSrcOtherCount = 0;
static volatile LONG s_dbgVtableRepairCount = 0;
static void* s_dbgVt41 = nullptr;
static volatile DWORD s_dbgBeginTid = 0;      // 最近一次 MyBeginScene 所在线程
static volatile DWORD s_dbgComposeTid = 0;    // 最近一次 ComposeFrame 所在线程
static void* s_dbgLastBeginCaller = nullptr;  // 最近一次 MyBeginScene 的返回地址
static void* s_dbgLastSwapPresentCaller = nullptr;
static IDirect3DSurface9* s_dbgLastOtherRT = nullptr;
static IDirect3DSurface9* s_dbgLastComposeCurRT = nullptr;
static volatile LONG s_dbgEndCount = 0;
static volatile DWORD s_dbgEndTid = 0;
static void* s_dbgLastEndCaller = nullptr;
static void* s_dbgLastEndRT = nullptr;
static DWORD s_dbgLastEndVpW = 0;
static DWORD s_dbgLastEndVpH = 0;
static LONG s_dbgEndLogs = 0;
static volatile ULONGLONG s_lastPresentTick = 0;
static HANDLE s_stallThread = nullptr;
static volatile bool s_stallStop = false;
static volatile bool s_gameInactive = false;
static void StallCheck();
static bool IsTransientForeground(HWND fg);
static bool ForceGameForeground(HWND h);

struct KeyRingEv { DWORD tick; DWORD vk; DWORD scan; DWORD flags; bool down; };
static KeyRingEv s_keyRing[24];
static volatile LONG s_keyRingPos = 0;
static PVOID s_crashVeh = nullptr;
static void RecordKeyEvent(DWORD vk, DWORD scan, DWORD flags, bool down) {
    const LONG i = ::InterlockedIncrement(&s_keyRingPos) - 1;
    KeyRingEv& e = s_keyRing[i % 24];
    e.tick = ::GetTickCount();
    e.vk = vk;
    e.scan = scan;
    e.flags = flags;
    e.down = down;
}
static void LogKeyRing(const char* why) {
    const LONG cur = s_keyRingPos;
    char buf[640];
    int pos = 0;
    const LONG start = cur > 14 ? cur - 14 : 0;
    for (LONG i = start; i < cur && pos < (int)sizeof(buf) - 48; ++i) {
        const KeyRingEv& e = s_keyRing[i % 24];
        pos += snprintf(buf + pos, sizeof(buf) - pos, "%s(vk=%02lX sc=%02lX fl=%lX) ",
                        e.down ? "D" : "U", (unsigned long)e.vk, (unsigned long)e.scan, (unsigned long)e.flags);
    }
    buf[pos] = 0;
    LOGF("keys before %s: %s", why, buf);
}
static const UINT_PTR kStallTimerId = 0x5CC1;

static void ReleaseDeviceResources() {
    s_gameUsesOffscreenRT = false;
    if (s_gameRT) { s_gameRT->Release(); s_gameRT = nullptr; }
    if (s_gameDepth) { s_gameDepth->Release(); s_gameDepth = nullptr; }
    if (s_backBuffer) { s_backBuffer->Release(); s_backBuffer = nullptr; }
    CardRenderer_OnDeviceReset();
}

static bool CreateDeviceResources() {
    ReleaseDeviceResources();
    if (!s_dev) return false;
    if (FAILED(s_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &s_backBuffer)) || !s_backBuffer) {
        LOGF("device: GetBackBuffer failed");
        return false;
    }
    D3DSURFACE_DESC bd;
    memset(&bd, 0, sizeof(bd));
    if (FAILED(s_backBuffer->GetDesc(&bd))) {
        LOGF("device: backbuffer GetDesc failed");
        return false;
    }
    if (bd.Width >= 320 && bd.Height >= 240) {
        s_fullW = bd.Width;
        s_fullH = bd.Height;
    }
    HRESULT hr = s_dev->CreateRenderTarget(640, 480, bd.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &s_gameRT, nullptr);
    if (FAILED(hr) || !s_gameRT) {
        LOGF("device: CreateRenderTarget failed hr=0x%08lX", (unsigned long)hr);
        return false;
    }
    // 可选深度模板（游戏 2D 绘制基本不用，但 Clear 可能带上 ZBUFFER 标志）
    hr = s_dev->CreateDepthStencilSurface(640, 480, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_gameDepth, nullptr);
    if (FAILED(hr)) s_gameDepth = nullptr;

    if (s_origSetRenderTarget) s_origSetRenderTarget(s_dev, 0, s_gameRT);
    if (s_origSetDepthStencil) s_origSetDepthStencil(s_dev, s_gameDepth);
    if (s_origSetViewport) {
        D3DVIEWPORT9 vp = { 0, 0, 640, 480, 0.0f, 1.0f };
        s_origSetViewport(s_dev, &vp);
    }
    LOGF("device: composition resources ready backbuffer=%ux%u format=%d", s_fullW, s_fullH, (int)bd.Format);
    return true;
}

// 便于日志/兼容判断：某个地址是否属于指定模块
static bool AddressInModuleNamed(void* addr, const wchar_t* baseName) {
    if (!addr || !baseName) return false;
    HMODULE mod = nullptr;
    if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(addr), &mod) || !mod) {
        return false;
    }
    wchar_t path[MAX_PATH];
    path[0] = 0;
    if (!::GetModuleFileNameW(mod, path, MAX_PATH)) return false;
    const wchar_t* slash = wcsrchr(path, L'\\');
    const wchar_t* file = slash ? slash + 1 : path;
    return _wcsicmp(file, baseName) == 0;
}

// 把地址描述成 "module.dll+0x1234"（找不到模块时写裸地址），用于日志定位替换者
static void DescribeAddr(const void* addr, char* out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = 0;
    if (!addr) { snprintf(out, cap, "null"); return; }
    HMODULE mod = nullptr;
    if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(addr), &mod) && mod) {
        wchar_t path[MAX_PATH];
        path[0] = 0;
        if (::GetModuleFileNameW(mod, path, MAX_PATH)) {
            const wchar_t* slash = wcsrchr(path, L'\\');
            const wchar_t* file = slash ? slash + 1 : path;
            char narrow[MAX_PATH * 2];
            narrow[0] = 0;
            WideCharToMultiByte(CP_UTF8, 0, file, -1, narrow, (int)sizeof(narrow), nullptr, nullptr);
            snprintf(out, cap, "%s+0x%lX", narrow, (unsigned long)((uintptr_t)addr - (uintptr_t)mod));
            return;
        }
    }
    snprintf(out, cap, "%p", addr);
}

// 取原始函数指针（只读）
static void* GetVtableSlot(IDirect3DDevice9* dev, int index) {
    void** vtbl = *reinterpret_cast<void***>(dev);
    return vtbl ? vtbl[index] : nullptr;
}

static HRESULT STDMETHODCALLTYPE MyReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp);
static HRESULT STDMETHODCALLTYPE MyPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND hwndOverride, const RGNDATA* dirty);
static HRESULT STDMETHODCALLTYPE MyBeginScene(IDirect3DDevice9* dev);
static HRESULT STDMETHODCALLTYPE MyEndScene(IDirect3DDevice9* dev);
static HRESULT STDMETHODCALLTYPE MySetRenderTarget(IDirect3DDevice9* dev, DWORD index, IDirect3DSurface9* rt);
static HRESULT STDMETHODCALLTYPE MySwapPresent(IDirect3DSwapChain9* sc, const RECT* src, const RECT* dst, HWND hwndOverride, const RGNDATA* dirty, DWORD flags);
static void SafeComposeFrame(IDirect3DDevice9* dev);

static void SetWideWindowClient(HWND hwnd, int wantCw, int wantCh, bool centerAroundOld) {
    if (!hwnd || s_inWindowAdjust || !::IsWindow(hwnd) || ::IsIconic(hwnd) || ::IsZoomed(hwnd)) return;
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION || (style & WS_POPUP) != 0) return;
    RECT cr, wr;
    if (!::GetClientRect(hwnd, &cr) || !::GetWindowRect(hwnd, &wr)) return;
    const int cw = cr.right - cr.left;
    const int ch = cr.bottom - cr.top;
    if (cw < 320 || ch < 240) return;
    if (cw == wantCw && ch == wantCh) return;
    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;
    const int ncW = winW - cw;
    const int ncH = winH - ch;
    const int wantWinW = wantCw + ncW;
    const int wantWinH = wantCh + ncH;
    int x = centerAroundOld ? (wr.left - (wantWinW - winW) / 2) : wr.left;
    int y = centerAroundOld ? (wr.top - (wantWinH - winH) / 2) : wr.top;

    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (mon && ::GetMonitorInfoW(mon, &mi)) {
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (x + wantWinW > mi.rcWork.right) x = mi.rcWork.right - wantWinW;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
        if (y + wantWinH > mi.rcWork.bottom) y = mi.rcWork.bottom - wantWinH;
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
    }

    s_inWindowAdjust = true;
    ::SetWindowPos(hwnd, HWND_TOP, x, y, wantWinW, wantWinH, SWP_NOZORDER | SWP_NOACTIVATE);
    s_inWindowAdjust = false;
    LOGF("wide window: client %dx%d -> %dx%d outer=%dx%d at %d,%d", cw, ch, wantCw, wantCh, wantWinW, wantWinH, x, y);
}

static void ForceWideWindow(HWND hwnd) {
    // 首次启动时把默认 640x480 窗口直接扩到规划好的宽屏尺寸
    if (s_savedUserRectValid && hwnd && ::IsWindow(hwnd)) {
        const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
        if ((style & WS_CAPTION) == WS_CAPTION && (style & WS_POPUP) == 0 && !s_inWindowAdjust) {
            const int w = s_savedUserRect.right - s_savedUserRect.left;
            const int h = s_savedUserRect.bottom - s_savedUserRect.top;
            if (w >= 640 && h >= 360) {
                s_inWindowAdjust = true;
                ::SetWindowPos(hwnd, HWND_TOP, s_savedUserRect.left, s_savedUserRect.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
                s_inWindowAdjust = false;
                return;
            }
        }
    }
    if (s_wideW >= 640 && s_wideH >= 480) {
        SetWideWindowClient(hwnd, (int)s_wideW, (int)s_wideH, true);
    }
}

static void EnsureWideWindow(HWND hwnd) {
    if (!s_wideEnabled || !hwnd || s_inWindowAdjust || !::IsWindow(hwnd) || ::IsIconic(hwnd) || ::IsZoomed(hwnd)) return;
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    // 只处理有标题栏的普通窗口；全屏/无边框窗口不碰
    if ((style & WS_CAPTION) != WS_CAPTION || (style & WS_POPUP) != 0) return;
    RECT cr;
    if (!::GetClientRect(hwnd, &cr)) return;
    const int cw = cr.right - cr.left;
    const int ch = cr.bottom - cr.top;
    if (cw < 320 || ch < 240) return;
    double aspect = kWideAspect;
    // 已经保持宽屏比例：接受 WindowResizer 记住/用户拖好的大小和位置，不再强制改尺寸
    const double curAspect = (double)cw / (double)ch;
    if (curAspect >= aspect * 0.985 && curAspect <= aspect * 1.015) return;
    // WindowResizer 会把窗口恢复/限制成 4:3：保留它的高度，把左右加宽到宽屏比例，位置尽量沿用
    int wantCw = (int)((double)ch * aspect + 0.5);
    SetWideWindowClient(hwnd, wantCw, ch, false);
}

static HWND s_blackBarsWnd = nullptr;
static ULONGLONG s_blackBarsCheck = 0;

static BOOL CALLBACK FindBlackBarsProc(HWND h, LPARAM lp) {
    DWORD pid = 0;
    ::GetWindowThreadProcessId(h, &pid);
    if (pid != (DWORD)lp) return TRUE;
    wchar_t cls[64];
    if (::GetClassNameW(h, cls, 64) && wcsstr(cls, L"BlackBars")) {
        s_blackBarsWnd = h;
        return FALSE;
    }
    return TRUE;
}

static void SuppressWindowResizerBars() {
    // WindowResizer 的黑边窗口在全屏时会盖住左右卡片；保留它的配置和吸附/音量等功能，
    // 但由我们的 D3D 合成负责黑区，只要它出现就隐藏它。
    if (s_blackBarsWnd && ::IsWindow(s_blackBarsWnd)) {
        if (::IsWindowVisible(s_blackBarsWnd)) ::ShowWindow(s_blackBarsWnd, SW_HIDE);
        return;
    }
    s_blackBarsWnd = nullptr;
    const ULONGLONG now = ::GetTickCount64();
    if (now - s_blackBarsCheck < 500) return;
    s_blackBarsCheck = now;
    ::EnumWindows(&FindBlackBarsProc, (LPARAM)::GetCurrentProcessId());
    if (s_blackBarsWnd && ::IsWindowVisible(s_blackBarsWnd)) ::ShowWindow(s_blackBarsWnd, SW_HIDE);
}

static bool IsFullScreenWindow(HWND hwnd) {
    if (!hwnd || !::IsWindow(hwnd)) return false;
    if (::IsZoomed(hwnd)) return true;
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION) return true; // 无边框/全屏窗口
    RECT wr;
    if (!::GetWindowRect(hwnd, &wr)) return false;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !::GetMonitorInfoW(mon, &mi)) return false;
    const int ww = wr.right - wr.left;
    const int wh = wr.bottom - wr.top;
    const int mw = mi.rcMonitor.right - mi.rcMonitor.left;
    const int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return (ww >= mw - 2 && wh >= mh - 2);
}

static LRESULT CALLBACK SccWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE || msg == WM_DESTROY || msg == WM_ENDSESSION) {
        LOGF("window: %s received wp=%llu lp=%lld", msg == WM_CLOSE ? "WM_CLOSE" : (msg == WM_DESTROY ? "WM_DESTROY" : "WM_ENDSESSION"),
             (unsigned long long)wp, (long long)lp);
    }
    if (msg == WM_TIMER && wp == kStallTimerId) {
        StallCheck();
        return 0;
    }
    if (msg == WM_ACTIVATE || msg == WM_ACTIVATEAPP) {
        const bool inactive = (msg == WM_ACTIVATEAPP) ? (wp == 0) : ((wp & 0xFFFF) == WA_INACTIVE);
        if (inactive) LogKeyRing(msg == WM_ACTIVATEAPP ? "WM_ACTIVATEAPP=0" : "WM_ACTIVATE_INACTIVE");
        if (msg == WM_ACTIVATEAPP) s_gameInactive = (wp == 0);
        HWND fg = ::GetForegroundWindow();
        wchar_t title[128] = L"";
        if (fg) ::GetWindowTextW(fg, title, 128);
        LOGF("window: %s wp=%llu fg=%p title='%ls'", msg == WM_ACTIVATE ? "WM_ACTIVATE" : "WM_ACTIVATEAPP",
             (unsigned long long)wp, (void*)fg, title);
    }
    if (msg == WM_ENTERSIZEMOVE) {
        s_userResized = true;
        s_restoreNormalPending = false;
        s_restoreUserRectPending = false;
        RECT startCr, startWr;
        POINT pt;
        s_dragStartClientW = 0;
        s_dragStartClientH = 0;
        if (::GetClientRect(hwnd, &startCr)) {
            s_dragStartClientW = startCr.right - startCr.left;
            s_dragStartClientH = startCr.bottom - startCr.top;
        }
        if (::GetWindowRect(hwnd, &startWr)) s_dragStartRect = startWr;
        if (::GetCursorPos(&pt)) s_dragStartCursor = pt;
        s_dragStartValid = true;
    } else if (msg == WM_EXITSIZEMOVE) {
        s_dragStartClientW = 0;
        s_dragStartClientH = 0;
        s_dragStartValid = false;
        SaveSavedWindowRect(hwnd);
    } else if (msg == WM_SIZING && !s_inFullscreen && lp) {
        // 拖拽缩放：不信任 WindowResizer/系统给出的旧比例提议 RECT（它可能仍基于 4:3 起始尺寸），
        // 直接用本次拖拽起始窗口矩形 + 当前光标位移计算目标尺寸，保持宽屏比例。
        RECT wr, cr;
        if (::GetWindowRect(hwnd, &wr) && ::GetClientRect(hwnd, &cr)) {
            const int ncW = (wr.right - wr.left) - (cr.right - cr.left);
            const int ncH = (wr.bottom - wr.top) - (cr.bottom - cr.top);
            const double aspect = kWideAspect;
            RECT* r = reinterpret_cast<RECT*>(lp);
            POINT pt;
            if (!::GetCursorPos(&pt)) pt = s_dragStartCursor;
            if (!s_dragStartValid) {
                s_dragStartRect = wr;
                s_dragStartCursor = pt;
                s_dragStartValid = true;
            }
            const int startOuterW = s_dragStartRect.right - s_dragStartRect.left;
            const int startOuterH = s_dragStartRect.bottom - s_dragStartRect.top;
            const int baseClientW = startOuterW - ncW;
            const int baseClientH = startOuterH - ncH;
            const int dx = pt.x - s_dragStartCursor.x;
            const int dy = pt.y - s_dragStartCursor.y;
            int clientW = baseClientW;
            int clientH = baseClientH;
            switch (wp) {
            case WMSZ_TOP: clientH -= dy; break;
            case WMSZ_BOTTOM: clientH += dy; break;
            case WMSZ_LEFT: clientW -= dx; break;
            case WMSZ_RIGHT: clientW += dx; break;
            case WMSZ_TOPLEFT: clientW -= dx; clientH -= dy; break;
            case WMSZ_TOPRIGHT: clientW += dx; clientH -= dy; break;
            case WMSZ_BOTTOMLEFT: clientW -= dx; clientH += dy; break;
            case WMSZ_BOTTOMRIGHT: clientW += dx; clientH += dy; break;
            default: break;
            }
            const int minW = 320, minH = 240;
            const bool isCorner = (wp >= WMSZ_TOPLEFT && wp <= WMSZ_BOTTOMRIGHT);
            const bool horizontalEdge = (wp == WMSZ_LEFT || wp == WMSZ_RIGHT);
            const bool verticalEdge = (wp == WMSZ_TOP || wp == WMSZ_BOTTOM);
            if (verticalEdge) {
                if (clientH < minH) clientH = minH;
                clientW = (int)((double)clientH * aspect + 0.5);
                if (clientW < minW) { clientW = minW; clientH = (int)((double)clientW / aspect + 0.5); }
            } else if (horizontalEdge) {
                if (clientW < minW) clientW = minW;
                clientH = (int)((double)clientW / aspect + 0.5);
                if (clientH < minH) { clientH = minH; clientW = (int)((double)clientH * aspect + 0.5); }
            } else if (isCorner) {
                const double dw = std::fabs((double)clientW - (double)baseClientW) / (double)(std::max)(1, baseClientW);
                const double dh = std::fabs((double)clientH - (double)baseClientH) / (double)(std::max)(1, baseClientH);
                if (dw >= dh) {
                    if (clientW < minW) clientW = minW;
                    clientH = (int)((double)clientW / aspect + 0.5);
                    if (clientH < minH) { clientH = minH; clientW = (int)((double)clientH * aspect + 0.5); }
                } else {
                    if (clientH < minH) clientH = minH;
                    clientW = (int)((double)clientH * aspect + 0.5);
                    if (clientW < minW) { clientW = minW; clientH = (int)((double)clientW / aspect + 0.5); }
                }
            } else {
                clientW = baseClientW;
                clientH = baseClientH;
            }
            if (abs(dx) <= 0 && abs(dy) <= 0) {
                // 只是点了一下边框/角落，没有实际移动，保持原窗口不动
                *r = wr;
                return TRUE;
            }
            const int ow = clientW + ncW, oh = clientH + ncH;
            const bool leftEdge = (wp == WMSZ_LEFT || wp == WMSZ_TOPLEFT || wp == WMSZ_BOTTOMLEFT);
            const bool topEdge = (wp == WMSZ_TOP || wp == WMSZ_TOPLEFT || wp == WMSZ_TOPRIGHT);
            RECT out;
            if (leftEdge) { out.left = s_dragStartRect.right - ow; out.right = s_dragStartRect.right; }
            else { out.left = s_dragStartRect.left; out.right = s_dragStartRect.left + ow; }
            if (topEdge) { out.top = s_dragStartRect.bottom - oh; out.bottom = s_dragStartRect.bottom; }
            else { out.top = s_dragStartRect.top; out.bottom = s_dragStartRect.top + oh; }
            LOGF("sizing wp=%u pt=%ld,%ld d=%d,%d base=%dx%d -> client=%dx%d out=(%ld,%ld,%ld,%ld)",
                 (unsigned)wp, pt.x, pt.y, dx, dy, baseClientW, baseClientH,
                 clientW, clientH, out.left, out.top, out.right, out.bottom);
            *r = out;
            return TRUE;
        }
    }
    if (s_prevWndProc) return ::CallWindowProcW(s_prevWndProc, hwnd, msg, wp, lp);
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

static void HookWindowProc(HWND hwnd) {
    if (s_wndProcHooked || !hwnd || !::IsWindow(hwnd)) return;
    s_prevWndProc = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&SccWndProc)));
    if (s_prevWndProc) {
        s_wndProcHooked = true;
        const UINT_PTR tid = ::SetTimer(hwnd, kStallTimerId, 500, nullptr);
        LOGF("window: WndProc hooked for proportional drag resize; stall timer=%llu", (unsigned long long)tid);
    }
}

static void SyncBackbufferToClient(IDirect3DDevice9* dev) {
    if (!dev || !s_d3dActive || !s_wideHwnd || !::IsWindow(s_wideHwnd) || ::IsIconic(s_wideHwnd) || s_inWindowAdjust) return;
    RECT cr;
    if (!::GetClientRect(s_wideHwnd, &cr)) return;
    const int cw = cr.right - cr.left;
    const int ch = cr.bottom - cr.top;
    if (cw < 320 || ch < 240) return;
    if ((UINT)cw == s_fullW && (UINT)ch == s_fullH) {
        s_pendingW = 0; s_pendingH = 0;
        return;
    }
    const ULONGLONG now = ::GetTickCount64();
    if (s_pendingW != (UINT)cw || s_pendingH != (UINT)ch) {
        s_pendingW = (UINT)cw; s_pendingH = (UINT)ch; s_pendingSince = now;
        return;
    }
    if (now - s_pendingSince < 120) return;
    if (!s_havePresentParams || !s_origReset) return;
    D3DPRESENT_PARAMETERS local = s_lastPp;
    local.Windowed = TRUE;
    local.BackBufferWidth = (UINT)cw;
    local.BackBufferHeight = (UINT)ch;
    local.FullScreen_RefreshRateInHz = 0;
    s_d3dActive = false;
    ReleaseDeviceResources();
    HRESULT hr = s_origReset(dev, &local);
    if (SUCCEEDED(hr)) {
        s_lastPp = local;
        s_d3dActive = CreateDeviceResources();
        LOGF("sync: client %dx%d -> backbuffer %dx%d active=%d", cw, ch, cw, ch, s_d3dActive ? 1 : 0);
    } else {
        LOGF("sync: reset %dx%d failed hr=0x%08lX", cw, ch, (unsigned long)hr);
        s_d3dActive = CreateDeviceResources();
    }
    s_pendingW = 0; s_pendingH = 0;
}

static HRESULT WINAPI MyCreateDevice(IDirect3D9* self, UINT adapter, D3DDEVTYPE deviceType, HWND hFocusWindow,
                                     DWORD behaviorFlags, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** ppDev) {
    D3DPRESENT_PARAMETERS local;
    D3DPRESENT_PARAMETERS* usePp = pp;
    s_wideHwnd = hFocusWindow;
    if (pp && pp->Windowed) {
        // 保留窗口边框/标题栏/位置，只把后缓冲设为 4:3 游戏区 + 左右卡片栏，
        // 并让客户区保持同尺寸（物理像素 1:1），避免 DWM/交换链缩放发糊
        ComputeWideClientSize(hFocusWindow);
        local = *pp;
        local.Windowed = TRUE;
        UINT bw = s_wideW, bh = s_wideH;
        ForceWideWindow(hFocusWindow);
        if (s_savedUserRectValid && s_savedUserClientW >= 320 && s_savedUserClientH >= 240) {
            bw = (UINT)s_savedUserClientW;
            bh = (UINT)s_savedUserClientH;
        } else if (hFocusWindow && ::IsWindow(hFocusWindow)) {
            RECT cr;
            if (::GetClientRect(hFocusWindow, &cr)) {
                const int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
                if (cw >= 320 && ch >= 240) {
                    const double ar = (double)cw / (double)ch;
                    if (ar >= kWideAspect * 0.985 && ar <= kWideAspect * 1.015) { bw = (UINT)cw; bh = (UINT)ch; }
                }
            }
        }
        local.BackBufferWidth = bw;
        local.BackBufferHeight = bh;
        local.FullScreen_RefreshRateInHz = 0;
        usePp = &local;
        s_wideEnabled = true;
        s_inFullscreen = false;
        LOGF("CreateDevice: windowed wide backbuffer %ux%u", bw, bh);
    } else {
        s_wideEnabled = false;
        UINT fw = 0, fh = 0;
        EnterBorderlessFullscreen(hFocusWindow, &fw, &fh);
        if (fw >= 640 && fh >= 480 && pp) {
            local = *pp;
            local.Windowed = TRUE;
            local.BackBufferWidth = fw;
            local.BackBufferHeight = fh;
            local.FullScreen_RefreshRateInHz = 0;
            usePp = &local;
            LOGF("CreateDevice: fullscreen borderless backbuffer %ux%u", fw, fh);
        }
    }
    HRESULT hr = s_origCreateDevice(self, adapter, deviceType, hFocusWindow, behaviorFlags, usePp, ppDev);
    if (FAILED(hr) || !ppDev || !*ppDev) {
        LOGF("CreateDevice: original failed hr=0x%08lX", (unsigned long)hr);
        return hr;
    }

    s_dev = *ppDev;
    if (pp) {
        s_fullW = pp->BackBufferWidth;
        s_fullH = pp->BackBufferHeight;
    }

    // 先保存原始函数指针（在覆盖 vtable 之前）
    s_origReset = reinterpret_cast<ResetFn>(GetVtableSlot(s_dev, 16));
    s_origPresent = reinterpret_cast<PresentFn>(GetVtableSlot(s_dev, 17));
    s_origStretchRect = reinterpret_cast<StretchRectFn>(GetVtableSlot(s_dev, 34));
    s_origSetRenderTarget = reinterpret_cast<SetRenderTargetFn>(GetVtableSlot(s_dev, 37));
    s_origSetDepthStencil = reinterpret_cast<SetDepthStencilFn>(GetVtableSlot(s_dev, 39));
    s_origBeginScene = reinterpret_cast<BeginSceneFn>(GetVtableSlot(s_dev, 41));
    s_origEndScene = reinterpret_cast<EndSceneFn>(GetVtableSlot(s_dev, 42));
    s_origSetViewport = reinterpret_cast<SetViewportFn>(GetVtableSlot(s_dev, 47));

    if (!s_origPresent || !s_origBeginScene || !s_origSetRenderTarget || !s_origStretchRect) {
        LOGF("CreateDevice: missing device vtable entries");
        return hr;
    }

    // 先取 swapchain 并检查 DisplayManager 是否已经接管了 Present。
    // DisplayManager 的缩放管线依赖它自己的 SetRenderTarget/BeginScene/swapchain Present 钩子，
    // 与我们的离屏 RT + 居中合成会互相覆盖（卡牌会被画进 640x480 的捕获 RT 再被放大）。
    // 若检测到它处于激活状态，本次就完全不改设备虚表，让 DisplayManager 正常完成全屏/4:3 缩放，
    // 避免出现画面错乱（此组合下不显示卡片，README 中说明两者取其一）。
    bool dmActive = false;
    if (SUCCEEDED(s_dev->GetSwapChain(0, &s_swapChain)) && s_swapChain) {
        void*** scVtblPtr = reinterpret_cast<void***>(s_swapChain);
        s_origSwapPresent = reinterpret_cast<SwapPresentFn>((*scVtblPtr)[3]);
        dmActive = AddressInModuleNamed(reinterpret_cast<void*>(s_origSwapPresent), L"DisplayManager.dll");
    } else {
        s_origSwapPresent = nullptr;
    }
    if (dmActive) {
        LOGF("CreateDevice: DisplayManager active (swapchain Present hook in DisplayManager.dll) - standing down D3D composition to avoid conflict; disable DisplayManager to show cards");
        if (s_swapChain) { s_swapChain->Release(); s_swapChain = nullptr; }
        s_origSwapPresent = nullptr;
        s_dev = nullptr;
        s_d3dActive = false;
        return hr;
    }

    // 覆盖设备虚表
    void*** vtblPtr = reinterpret_cast<void***>(s_dev);
    BOOL p16 = PatchVtableSlot(vtblPtr, 16, reinterpret_cast<void*>(&MyReset), nullptr);
    BOOL p17 = PatchVtableSlot(vtblPtr, 17, reinterpret_cast<void*>(&MyPresent), nullptr);
    BOOL p37 = PatchVtableSlot(vtblPtr, 37, reinterpret_cast<void*>(&MySetRenderTarget), nullptr);
    BOOL p41 = PatchVtableSlot(vtblPtr, 41, reinterpret_cast<void*>(&MyBeginScene), nullptr);
    // 抢先占住 slot 42（EndScene）：让 PracticeEx/SokuLib 的 inline hook 落在我们的转发函数上，
    // 而不是 d3d9 的 EndScene 原函数（否则我们合成时的 s_origEndScene 调用也会被它 hook 到 → 残影）。详见 MyEndScene。
    BOOL p42 = PatchVtableSlot(vtblPtr, 42, reinterpret_cast<void*>(&MyEndScene), nullptr);
    void** vt = *reinterpret_cast<void***>(s_dev);
    LOGF("device: vtable patches Reset=%d Present=%d SetRT=%d Begin=%d End=%d now[17]=0x%08lX want=0x%08lX", p16, p17, p37, p41, p42, (unsigned long)(uintptr_t)vt[17], (unsigned long)(uintptr_t)&MyPresent);

    // 游戏通过 IDirect3DSwapChain9::Present 呈现（th123.exe 0x401078，slot 3）
    if (s_swapChain) {
        void*** scVtblPtr = reinterpret_cast<void***>(s_swapChain);
        BOOL psc = PatchVtableSlot(scVtblPtr, 3, reinterpret_cast<void*>(&MySwapPresent), nullptr);
        LOGF("device: swapchain Present patch=%d orig=0x%08lX", psc, (unsigned long)(uintptr_t)s_origSwapPresent);
    } else {
        LOGF("device: GetSwapChain failed");
    }

    s_d3dActive = CreateDeviceResources();
    if (s_d3dActive) {
        LOGF("CreateDevice: D3D9 composition hooks installed");
    }
    if (usePp) {
        s_lastPp = *usePp;
        s_havePresentParams = true;
    }
    HookWindowProc(hFocusWindow);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MySetRenderTarget(IDirect3DDevice9* dev, DWORD index, IDirect3DSurface9* rt) {
    LOG_ONCE(setrt_called, "hook: MySetRenderTarget called");
    if (index == 0) ::InterlockedIncrement(&s_dbgSetRtCount);
    // 只劫持游戏绘制主画面（交换链后台缓冲）时的 RenderTarget；
    // 符卡/特效自己创建的离屏 RenderTarget 必须原样放行，否则会把特效渲染塞进 640x480 捕获 RT。
    if (s_d3dActive && !s_inComposition && index == 0 && s_gameRT && rt != s_gameRT) {
        const bool isMainTarget = (rt == nullptr || rt == s_backBuffer);
        if (isMainTarget) {
            s_gameUsesOffscreenRT = false;
            ::InterlockedIncrement(&s_dbgMainRtCount);
            return s_origSetRenderTarget(dev, index, s_gameRT);
        }
        s_gameUsesOffscreenRT = true;
        s_dbgLastOtherRT = rt;
        const LONG oc = ::InterlockedIncrement(&s_dbgOffscreenCount);
        if (oc <= 8) {
            D3DSURFACE_DESC sd; memset(&sd, 0, sizeof(sd));
            if (rt && SUCCEEDED(rt->GetDesc(&sd))) {
                LOGF("hook: allow offscreen RT #%ld ptr=%p %ux%u fmt=%u", oc, (void*)rt, sd.Width, sd.Height, (unsigned)sd.Format);
            } else {
                LOGF("hook: allow offscreen RT #%ld ptr=%p (no desc)", oc, (void*)rt);
            }
        }
        return s_origSetRenderTarget(dev, index, rt);
    }
    return s_origSetRenderTarget(dev, index, rt);
}

static HRESULT STDMETHODCALLTYPE MyBeginScene(IDirect3DDevice9* dev) {
    LOG_ONCE(beginscene_called, "hook: MyBeginScene called");
    ::InterlockedIncrement(&s_dbgBeginCount);
    s_dbgBeginTid = ::GetCurrentThreadId();
    {
        void* caller = _ReturnAddress();
        if (caller != s_dbgLastBeginCaller) {
            s_dbgLastBeginCaller = caller;
            char desc[256];
            DescribeAddr(caller, desc, sizeof(desc));
            LOGF("begin: BeginScene caller changed -> %s tid=%lu", desc, (unsigned long)s_dbgBeginTid);
        }
    }
    // 合成改在游戏线程上做（由 Present 线程置请求位触发，在 BeginScene 之前执行）：
    // 之前合成跑在 SokuDirectXOptimizations 的 Present 线程，会和游戏线程（含 SokuLib/PracticeEx 在 EndScene 钩子里
    // 画的 ImGui 面板）并发操作同一个 D3D9 设备、互相改写当前 RenderTarget/视口 —— 面板因此被画到后缓冲左上角
    // 640x480 区域，屏幕上出现“叠起来”的第二份小面板。现在设备只由游戏线程访问，Present 线程只调 swapchain Present。
    if (s_d3dActive && s_dev && ::InterlockedExchange(&s_composeRequested, 0) != 0) {
        SafeComposeFrame(dev);
    }
    // 游戏走符卡/特效离屏 RT 时不碰它的 RT/Viewport；
    // 其余情况下（尤其游戏某帧只调 BeginScene 没重设 RT）强制回到 640x480 捕获 RT，
    // 否则主画面会直接画到后台缓冲，被 ComposeFrame 的旧 s_gameRT 覆盖，表现为画面冻结。
    if (s_d3dActive && s_gameRT && !s_gameUsesOffscreenRT) {
        s_origSetRenderTarget(dev, 0, s_gameRT);
        if (s_gameDepth && s_origSetDepthStencil) s_origSetDepthStencil(dev, s_gameDepth);
        if (s_origSetViewport) {
            D3DVIEWPORT9 vp = { 0, 0, 640, 480, 0.0f, 1.0f };
            s_origSetViewport(dev, &vp);
        }
    }
    return s_origBeginScene(dev);
}

// EndScene 钩子（设备 vtable slot 42）。
// 根因记录：PracticeEx/SokuLib 安装 ImGui 的 EndScene 钩子时，不是改 vtable，而是
// 从 vtable 里读出当前 slot 42 的函数地址，再对该函数做 inline hook（改函数开头 5 字节 jmp）。
// 以前我们不占 slot 42，它读到的是 d3d9 的 EndScene 原函数；于是我们在合成时
// （RT=后缓冲、视口 640x480 的卡片绘制段）调用 s_origEndScene(dev) 也会触发它的 ImGui 绘制，
// 面板就被额外画进后缓冲左上角 → “叠起来”的小面板残影。
// 现在我们在设备创建时就把 slot 42 换成 MyEndScene（转调 d3d9 原版）：PracticeEx 安装时读到的是
// MyEndScene，inline hook 落在它身上；我们合成里调的是 d3d9 原版（不再被 hook），残影消失。
// 正常 pass 的 EndScene 链：游戏 → SokuLobbies → slot42( PracticeEx hook → MyEndScene → 原版 )。
static HRESULT STDMETHODCALLTYPE MyEndScene(IDirect3DDevice9* dev) {
    ::InterlockedIncrement(&s_dbgEndCount);
    s_dbgEndTid = ::GetCurrentThreadId();
#ifdef MOD_DEBUG
    IDirect3DSurface9* rt = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt))) rt = nullptr;
    D3DVIEWPORT9 vp; memset(&vp, 0, sizeof(vp));
    dev->GetViewport(&vp);
    void* caller = _ReturnAddress();
    const bool noteworthy = (caller != s_dbgLastEndCaller) || (rt != s_dbgLastEndRT) ||
                            (vp.Width != s_dbgLastEndVpW) || (vp.Height != s_dbgLastEndVpH);
    if (noteworthy && s_dbgEndLogs < 80) {
        ++s_dbgEndLogs;
        char desc[256];
        DescribeAddr(caller, desc, sizeof(desc));
        LOGF("end: tid=%lu caller=%s rt=%p gameRT=%p back=%p vp=%ux%u count=%ld",
             (unsigned long)s_dbgEndTid, desc, (void*)rt, (void*)s_gameRT, (void*)s_backBuffer,
             (unsigned)vp.Width, (unsigned)vp.Height, (long)s_dbgEndCount);
    }
    if (noteworthy) {
        s_dbgLastEndCaller = caller;
        s_dbgLastEndRT = rt;
        s_dbgLastEndVpW = vp.Width;
        s_dbgLastEndVpH = vp.Height;
    }
    if (rt) rt->Release();
#endif
    return s_origEndScene(dev);
}

static HRESULT STDMETHODCALLTYPE MyReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    s_d3dActive = false;
    ReleaseDeviceResources();
    D3DPRESENT_PARAMETERS local;
    D3DPRESENT_PARAMETERS* usePp = pp;
    if (pp && pp->Windowed) {
        UINT restoreCw = 0, restoreCh = 0;
        if (s_inFullscreen) {
            const bool hadSaved = s_savedWindowValid;
            const RECT savedOuter = s_savedRect;
            ExitBorderlessFullscreen();
            if (hadSaved && s_wideHwnd && ::IsWindow(s_wideHwnd)) {
                s_restoreNormalRect = savedOuter;
                s_restoreNormalUntil = ::GetTickCount64() + 1500;
                s_restoreNormalPending = true;
                RECT cr;
                if (::GetClientRect(s_wideHwnd, &cr)) {
                    const int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
                    if (cw >= 320 && ch >= 240) { restoreCw = (UINT)cw; restoreCh = (UINT)ch; }
                }
            }
        }
        UINT bw = s_wideW, bh = s_wideH;
        if (restoreCw >= 320 && restoreCh >= 240) {
            bw = restoreCw; bh = restoreCh;
        } else if (s_userResized && s_wideHwnd && ::IsWindow(s_wideHwnd)) {
            RECT cr;
            if (::GetClientRect(s_wideHwnd, &cr)) {
                const int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
                if (cw >= 320 && ch >= 240) { bw = (UINT)cw; bh = (UINT)ch; }
            }
        } else {
            if (s_wideW == 0 || s_wideH == 0) ComputeWideClientSize(s_wideHwnd);
            bw = s_wideW; bh = s_wideH;
            if (s_wideHwnd) {
                RECT cr;
                if (::GetClientRect(s_wideHwnd, &cr) && (cr.right - cr.left) <= 700 && (cr.bottom - cr.top) <= 540) {
                    ForceWideWindow(s_wideHwnd);
                } else {
                    EnsureWideWindow(s_wideHwnd);
                }
            }
        }
        local = *pp;
        local.Windowed = TRUE;
        local.BackBufferWidth = bw;
        local.BackBufferHeight = bh;
        local.FullScreen_RefreshRateInHz = 0;
        usePp = &local;
        s_wideEnabled = true;
        LOGF("Reset: windowed wide backbuffer %ux%u", bw, bh);
    } else {
        s_wideEnabled = false;
        UINT fw = 0, fh = 0;
        EnterBorderlessFullscreen(s_wideHwnd, &fw, &fh);
        if (fw >= 640 && fh >= 480 && pp) {
            local = *pp;
            local.Windowed = TRUE;
            local.BackBufferWidth = fw;
            local.BackBufferHeight = fh;
            local.FullScreen_RefreshRateInHz = 0;
            usePp = &local;
            LOGF("Reset: fullscreen borderless backbuffer %ux%u", fw, fh);
        }
    }
    HRESULT hr = s_origReset(dev, usePp);
    if (SUCCEEDED(hr)) {
        if (usePp) { s_lastPp = *usePp; s_havePresentParams = true; }
        s_d3dActive = CreateDeviceResources();
        LOGF("Reset: hr=0x%08lX active=%d", (unsigned long)hr, s_d3dActive ? 1 : 0);
    }
    return hr;
}

static int ComposeSehFilter(const char* where, EXCEPTION_POINTERS* ep) {
    DWORD code = 0;
    void* addr = nullptr;
    if (ep && ep->ExceptionRecord) {
        code = ep->ExceptionRecord->ExceptionCode;
        addr = ep->ExceptionRecord->ExceptionAddress;
    }
    static DWORD s_lastCode = 0;
    static ULONGLONG s_lastTick = 0;
    const ULONGLONG now = ::GetTickCount64();
    if (code != s_lastCode || now - s_lastTick > 500) {
        s_lastCode = code;
        s_lastTick = now;
        LOGF("SEH %s code=0x%08lX addr=%p", where ? where : "compose", (unsigned long)code, addr);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static bool SafeDrawCards(IDirect3DDevice9* dev, int fullW, int fullH, float clientToBackbuffer, const RECT* content,
                          const MatchSnapshot* ms, const RatingSnapshot* rs, const Config* cfg) {
    __try {
        CardRenderer_Draw(dev, fullW, fullH, *content, clientToBackbuffer, *ms, *rs, *cfg);
        return true;
    } __except (ComposeSehFilter("cards", GetExceptionInformation())) {
        return false;
    }
}

// 设备 vtable 自愈：开带耗材符卡 / 天气等时机会有东西把设备 vtable 的槽位写回 d3d9 原版函数
// （此前 slot 41 曾变回 D3D9.DLL+0x66540）。一旦 slot 41(BeginScene) 掉了，MyBeginScene 就收不到调用，
// 而合成现在挂在 MyBeginScene 里 → ComposeFrameImpl 里的自愈也永远跑不到 → 画面冻结（“开卡卡死”）。
// 所以把检查搬到不依赖 slot 41 的路径：swapchain Present（Tweak 渲染线程每帧都会调我们的钩子）和设备 Present。
// 纯内存比较/改写，不碰设备状态，任何线程都能调。
static void EnsureDeviceVtablePatched(const char* where) {
    if (!s_dev) return;
    void** vt = *reinterpret_cast<void***>(s_dev);
    if (!vt) return;
    struct SlotWant { int idx; void* want; const char* name; };
    const SlotWant slots[] = {
        {16, reinterpret_cast<void*>(&MyReset), "Reset"},
        {17, reinterpret_cast<void*>(&MyPresent), "Present"},
        {37, reinterpret_cast<void*>(&MySetRenderTarget), "SetRenderTarget"},
        {41, reinterpret_cast<void*>(&MyBeginScene), "BeginScene"},
        {42, reinterpret_cast<void*>(&MyEndScene), "EndScene"},
    };
    for (int i = 0; i < (int)(sizeof(slots) / sizeof(slots[0])); ++i) {
        if (vt[slots[i].idx] != slots[i].want) {
            const void* old = vt[slots[i].idx];
            PatchVtableSlot(&vt, slots[i].idx, slots[i].want, nullptr);
            const LONG rc = ::InterlockedIncrement(&s_dbgVtableRepairCount);
            if (rc <= 16) {
                char desc[256];
                DescribeAddr(old, desc, sizeof(desc));
                LOGF("vtable: slot %d(%s) replaced by %s, re-patched ours #%ld [%s]", slots[i].idx, slots[i].name, desc, rc,
                     where ? where : "?");
            }
        }
    }
}

static void ComposeFrameImpl(IDirect3DDevice9* dev) {
    if (!s_d3dActive || !dev || !s_backBuffer || !s_gameRT) return;
    s_inComposition = true;
    ::InterlockedIncrement(&s_dbgComposePresentCount);
    s_dbgComposeTid = ::GetCurrentThreadId();
    EnsureDeviceVtablePatched("compose");
    if (s_dev) {
        void** vt = *reinterpret_cast<void***>(s_dev);
        if (vt) s_dbgVt41 = vt[41];
    }

    // 先看游戏这一帧实际留在哪个 RenderTarget 上；卡牌 / 符卡可能把主画面切到别的 RT。
    IDirect3DSurface9* curRT = nullptr;
    if (SUCCEEDED(dev->GetRenderTarget(0, &curRT)) && !curRT) curRT = nullptr;
    s_dbgLastComposeCurRT = curRT;
    {
        static ULONGLONG s_lastBeginChange = 0;
        static LONG s_lastBeginSeen = -1;
        static bool s_haltLogged = false;
        const LONG bc = s_dbgBeginCount;
        const ULONGLONG nowTick = ::GetTickCount64();
        if (bc != s_lastBeginSeen) {
            s_lastBeginSeen = bc;
            s_lastBeginChange = nowTick;
            if (s_haltLogged) {
                s_haltLogged = false;
                LOGF("render-resume: BeginScene resumed after halt curRT=%p fg=%p", (void*)curRT, (void*)::GetForegroundWindow());
            }
        } else if (!s_haltLogged && nowTick - s_lastBeginChange > 800) {
            s_haltLogged = true;
            HWND fg = ::GetForegroundWindow();
            wchar_t cls[64] = L"", title[80] = L"";
            if (fg) { ::GetClassNameW(fg, cls, 64); ::GetWindowTextW(fg, title, 80); }
            LOGF("render-halt: no BeginScene for %llu ms fg=%p class='%ls' title='%ls' inactive=%d curRT=%p",
                 nowTick - s_lastBeginChange, (void*)fg, cls, title, s_gameInactive ? 1 : 0, (void*)curRT);
            LogKeyRing("render-halt");
        }
    }

    s_origSetRenderTarget(dev, 0, s_backBuffer);
    if (s_origSetDepthStencil) s_origSetDepthStencil(dev, nullptr);
    if (s_origSetViewport) {
        D3DVIEWPORT9 vp = { 0, 0, s_fullW, s_fullH, 0.0f, 1.0f };
        s_origSetViewport(dev, &vp);
    }

    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);

    // 4:3 居中；左右卡片放在窗口额外加宽出来的侧栏里，中间游戏画面不缩小。
    const MatchSnapshot& ms = State_Sample();
    RatingSnapshot rs;
    if (ms.visible && ms.left.nameUtf8[0] && ms.right.nameUtf8[0]) {
        Rating_PresentNamesEx(ms.left.nameUtf8, ms.left.nameAlt1Utf8, ms.left.nameAlt2Utf8,
                              ms.right.nameUtf8, ms.right.nameAlt1Utf8, ms.right.nameAlt2Utf8);
    }
    Rating_GetSnapshot(&rs);

    {
        static ULONGLONG s_hbTick = 0;
        const ULONGLONG now = ::GetTickCount64();
        if (now - s_hbTick >= 2000) {
            s_hbTick = now;
            int lRem = 0, rRem = 0, lUsed = 0, rUsed = 0, lHand = 0, rHand = 0;
            for (int i = 0; i < 20; ++i) {
                if (ms.left.deckState[i] == 1) ++lRem;
                if (ms.left.deckState[i] == 2) ++lHand;
                if (ms.left.deckState[i] == 3) ++lUsed;
                if (ms.right.deckState[i] == 1) ++rRem;
                if (ms.right.deckState[i] == 2) ++rHand;
                if (ms.right.deckState[i] == 3) ++rUsed;
            }
            LOGF("hb scene=%u vis=%d L[ch=%d mv=%d var=%d%d%d%d%d lv=%d,%d,%d,%d,%d deck=%d/%d/%d] R[ch=%d mv=%d var=%d%d%d%d%d lv=%d,%d,%d,%d,%d deck=%d/%d/%d] rating(ok=%d/%d pend=%d/%d)",
                 (unsigned)ms.sceneId, ms.visible ? 1 : 0,
                 ms.left.charId, ms.left.moveCount,
                 ms.left.skillVariant[0], ms.left.skillVariant[1], ms.left.skillVariant[2], ms.left.skillVariant[3], ms.left.skillVariant[4],
                 ms.left.slotLevel[0], ms.left.slotLevel[1], ms.left.slotLevel[2], ms.left.slotLevel[3], ms.left.slotLevel[4],
                 lHand, lRem, lUsed,
                 ms.right.charId, ms.right.moveCount,
                 ms.right.skillVariant[0], ms.right.skillVariant[1], ms.right.skillVariant[2], ms.right.skillVariant[3], ms.right.skillVariant[4],
                 ms.right.slotLevel[0], ms.right.slotLevel[1], ms.right.slotLevel[2], ms.right.slotLevel[3], ms.right.slotLevel[4],
                 rHand, rRem, rUsed,
                 rs.left.found ? 1 : 0, rs.right.found ? 1 : 0, rs.left.pending ? 1 : 0, rs.right.pending ? 1 : 0);
            static LONG pBeg = 0, pSet = 0, pMain = 0, pOff = 0, pComp = 0, pOther = 0, pEnd = 0;
            const LONG cBeg = s_dbgBeginCount, cSet = s_dbgSetRtCount, cMain = s_dbgMainRtCount;
            const LONG cOff = s_dbgOffscreenCount, cComp = s_dbgComposePresentCount, cOther = s_dbgComposeSrcOtherCount;
            const LONG cEnd = s_dbgEndCount;
            if (cBeg != pBeg || cSet != pSet || cMain != pMain || cOff != pOff || cComp != pComp || cOther != pOther || cEnd != pEnd) {
                LOGF("rtdbg: begin+%ld end+%ld set+%ld main+%ld off+%ld compose+%ld other+%ld curRT=%p gameRT=%p back=%p offFlag=%d vt41=%p want41=%p vtRepair=%ld tid beg=%lu comp=%lu end=%lu tcl=0x%08lX",
                     cBeg - pBeg, cEnd - pEnd, cSet - pSet, cMain - pMain, cOff - pOff, cComp - pComp, cOther - pOther,
                     (void*)curRT, (void*)s_gameRT, (void*)s_backBuffer, s_gameUsesOffscreenRT ? 1 : 0,
                     s_dbgVt41, reinterpret_cast<void*>(&MyBeginScene), s_dbgVtableRepairCount,
                     (unsigned long)s_dbgBeginTid, (unsigned long)s_dbgComposeTid, (unsigned long)s_dbgEndTid,
                     (unsigned long)dev->TestCooperativeLevel());
                pBeg = cBeg; pSet = cSet; pMain = cMain; pOff = cOff; pComp = cComp; pOther = cOther; pEnd = cEnd;
            }
#ifdef MOD_DEBUG
            {
                // 探针：游戏 g_pd3dDev(0x8A0E30) 与我们的 s_dev 是否同一对象；若不在一层（被 Tweak 代理），看它的 vtable 槽。
                void* w = nullptr;
                __try { w = *reinterpret_cast<void**>(0x008A0E30); } __except (EXCEPTION_EXECUTE_HANDLER) { w = nullptr; }
                void* w16 = nullptr, *w37 = nullptr, *w41 = nullptr, *w42 = nullptr, *wvt = nullptr;
                if (w) {
                    __try {
                        wvt = *reinterpret_cast<void**>(w);
                        if (wvt) {
                            void** p = reinterpret_cast<void**>(wvt);
                            w16 = p[16]; w37 = p[37]; w41 = p[41]; w42 = p[42];
                        }
                    } __except (EXCEPTION_EXECUTE_HANDLER) { wvt = nullptr; }
                }
                LOGF("devprobe: g_pd3dDev=%p s_dev=%p same=%d Wvt=%p w16=%p w37=%p w41=%p w42=%p | real16=%p real37=%p real41=%p real42=%p",
                     w, (void*)s_dev, (w == (void*)s_dev) ? 1 : 0, wvt, w16, w37, w41, w42,
                     (void*)GetVtableSlot(s_dev, 16), (void*)GetVtableSlot(s_dev, 37),
                     (void*)GetVtableSlot(s_dev, 41), (void*)GetVtableSlot(s_dev, 42));
            }
#endif
        }
    }

    // 先按窗口实际客户区算出屏幕上 4:3 居中后的游戏区，再映射回后台缓冲坐标。
    // 这样窗口拖拽改大小、或 WindowResizer 把窗口拉成全屏时，即使后缓冲尺寸没变，
    // 交换链的非等比拉伸也会被抵消，画面保持正确 4:3 比例。
    int winW = (int)s_fullW;
    int winH = (int)s_fullH;
    if (s_wideHwnd && ::IsWindow(s_wideHwnd)) {
        RECT cr;
        if (::GetClientRect(s_wideHwnd, &cr)) {
            const int cw0 = cr.right - cr.left;
            const int ch0 = cr.bottom - cr.top;
            if (cw0 >= 320 && ch0 >= 240) { winW = cw0; winH = ch0; }
        }
    }
    float scale = (float)winW / 640.0f;
    float scaleY = (float)winH / 480.0f;
    if (scaleY < scale) scale = scaleY;
    const float screenCw = 640.0f * scale;
    const float screenCh = 480.0f * scale;
    const float screenX = ((float)winW - screenCw) * 0.5f;
    const float screenY = ((float)winH - screenCh) * 0.5f;
    const float fx = (float)s_fullW / (float)winW;
    const float fy = (float)s_fullH / (float)winH;
    int bx = (int)(screenX * fx + 0.5f);
    int by = (int)(screenY * fy + 0.5f);
    int bw = (int)(screenCw * fx + 0.5f);
    int bh = (int)(screenCh * fy + 0.5f);
    if (bx < 0) bx = 0;
    if (by < 0) by = 0;
    if (bx + bw > (int)s_fullW) bw = (int)s_fullW - bx;
    if (by + bh > (int)s_fullH) bh = (int)s_fullH - by;
    RECT content = { bx, by, bx + bw, by + bh };
    RECT dstRect = content;
    LOG_ONCE(compose_geom, "compose: full=%ux%u client=%dx%d content=(%d,%d,%d,%d) cw=%d ch=%d scale=%.3f",
             s_fullW, s_fullH, winW, winH, content.left, content.top, content.right, content.bottom, bw, bh, scale);

    if (s_origStretchRect) {
        IDirect3DSurface9* srcRT = s_gameRT;
        bool srcOther = false;
        if (curRT && curRT != s_gameRT && curRT != s_backBuffer) {
            srcRT = curRT;
            srcOther = true;
            const LONG oc = ::InterlockedIncrement(&s_dbgComposeSrcOtherCount);
            if (oc <= 8) LOGF("compose: using game offscreen RT #%ld ptr=%p as present source", oc, (void*)curRT);
        }
        HRESULT hr = s_origStretchRect(dev, srcRT, nullptr, s_backBuffer, &dstRect, D3DTEXF_LINEAR);
        if (FAILED(hr) && srcOther) {
            LOGF("compose: StretchRect from offscreen RT failed hr=0x%08lX, fallback to s_gameRT", (unsigned long)hr);
            s_origStretchRect(dev, s_gameRT, nullptr, s_backBuffer, &dstRect, D3DTEXF_LINEAR);
        }
    }

    if (ms.visible) {
        if (SUCCEEDED(s_origBeginScene(dev))) {
            s_composeSceneOpen = true;
            SafeDrawCards(dev, (int)s_fullW, (int)s_fullH, fx, &content, &ms, &rs, &g_cfg);
            // 防御：万一以后有 mod 直接 inline hook 了 d3d9 的 EndScene 原函数（PracticeEx 就会这么干），
            // 它在 EndScene 里往“当前 RT”画 ImGui 时会画到后缓冲左上角（小面板残影）。
            // 所以在结束合成场景前先把 RT/视口切回 640x480 的 s_gameRT：即便被 hook，画出来的也是
            // gameRT 里的正常面板（下一帧 StretchRect 放大到 content 区），不会烙在后缓冲上。
            if (s_gameRT) s_origSetRenderTarget(dev, 0, s_gameRT);
            if (s_origSetViewport) {
                D3DVIEWPORT9 vp640 = { 0, 0, 640, 480, 0.0f, 1.0f };
                s_origSetViewport(dev, &vp640);
            }
            if (s_composeSceneOpen && s_origEndScene) { s_origEndScene(dev); s_composeSceneOpen = false; }
        }
    }

    // 关键：合成结束后把设备状态还原成“游戏期望的样子”——渲染目标回到 640x480 离屏 RT，深度与视口也还原。
    // 以前我们把设备留在 2408x1433 的 backbuffer 上：游戏线程在 Present 线程合成之后、下一帧 BeginScene 之前
    // 如果再调用 EndScene（PracticeEx/SokuLib 的 ImGui 面板就挂在这里），面板会被画进后缓冲左上角 640x480 的区域，
    // 屏幕上就出现一份“叠起来”的小面板残影；游戏自身的绘制也可能落到后缓冲上。
    // 还原后，游戏线程任何时刻渲染都仍然画进 s_gameRT，再被下一帧正常合成。
    if (s_gameRT) s_origSetRenderTarget(dev, 0, s_gameRT);
    if (s_gameDepth && s_origSetDepthStencil) s_origSetDepthStencil(dev, s_gameDepth);
    if (s_origSetViewport) {
        D3DVIEWPORT9 vp640 = { 0, 0, 640, 480, 0.0f, 1.0f };
        s_origSetViewport(dev, &vp640);
    }

    if (curRT) { curRT->Release(); curRT = nullptr; }
    s_inComposition = false;
    s_gameUsesOffscreenRT = false;
}

static void SafeComposeFrame(IDirect3DDevice9* dev) {
    __try {
        ComposeFrameImpl(dev);
    } __except (ComposeSehFilter("compose", GetExceptionInformation())) {
        s_inComposition = false;
    }
    // 任何路径离开时必须把未配对的 BeginScene 结束掉，否则下一帧设备会卡在已开始场景里导致画面冻结
    if (s_composeSceneOpen) {
        if (dev && s_origEndScene) s_origEndScene(dev);
        s_composeSceneOpen = false;
    }
}

static bool IsTransientForeground(HWND fg) {
    if (!fg || !::IsWindow(fg)) return true;
    if (!::IsWindowVisible(fg)) return true;
    wchar_t cls[128] = L"", title[160] = L"";
    ::GetClassNameW(fg, cls, 128);
    ::GetWindowTextW(fg, title, 160);
    if (_wcsicmp(cls, L"ForegroundStaging") == 0) return true;
    if (wcsstr(cls, L"XamlExplorer") != nullptr) return true;
    if (wcsstr(title, L"swarm-ui") != nullptr) return true;
    if (_wcsicmp(cls, L"Shell_TrayWnd") == 0 || _wcsicmp(cls, L"Progman") == 0) return true;
    return false;
}

static bool ForceGameForeground(HWND h) {
    if (!h || !::IsWindow(h)) return false;
    if (::GetForegroundWindow() == h) return true;
    HWND fg = ::GetForegroundWindow();
    const DWORD fgTid = fg ? ::GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD gameTid = ::GetWindowThreadProcessId(h, nullptr);
    const DWORD curTid = ::GetCurrentThreadId();
    if (fgTid && fgTid != curTid) ::AttachThreadInput(curTid, fgTid, TRUE);
    if (gameTid && gameTid != curTid) ::AttachThreadInput(curTid, gameTid, TRUE);
    ::ShowWindow(h, SW_RESTORE);
    ::SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    ::BringWindowToTop(h);
    ::SetForegroundWindow(h);
    ::SetActiveWindow(h);
    ::SetFocus(h);
    if (gameTid && gameTid != curTid) ::AttachThreadInput(curTid, gameTid, FALSE);
    if (fgTid && fgTid != curTid) ::AttachThreadInput(curTid, fgTid, FALSE);
    return ::GetForegroundWindow() == h;
}

static void StallCheck() {
    HWND h = s_wideHwnd;
    if (!h || !::IsWindow(h) || ::IsIconic(h) || !::IsWindowVisible(h)) return;
    const ULONGLONG last = s_lastPresentTick;
    if (!last) return;
    const ULONGLONG now = ::GetTickCount64();
    const unsigned scene = (unsigned)g_sceneIdNew;
    const bool battle = (scene == 5 || scene == 13 || scene == 14 || scene == 15);
    if (!battle) return;
    HWND fg = ::GetForegroundWindow();
    if (now - last <= 1500) return;
    if (fg == h) {
        static ULONGLONG s_lastReact = 0;
        if (now - s_lastReact >= 1500) {
            s_lastReact = now;
            LOGF("stall: battle scene=%u no Present %llu ms, game is foreground -> reactivate", scene, now - last);
            ::ShowWindow(h, SW_RESTORE);
            ::SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ::SetForegroundWindow(h);
            ::PostMessageW(h, WM_ACTIVATE, WA_ACTIVE, 0);
            ::PostMessageW(h, WM_ACTIVATEAPP, TRUE, 0);
        }
    } else {
        static ULONGLONG s_lastStallLog = 0;
        if (now - s_lastStallLog > 2000) {
            s_lastStallLog = now;
            LOGF("stall: battle scene=%u no Present %llu ms, foreground=%p game=%p", scene, now - last, (void*)fg, (void*)h);
        }
    }
}

static DWORD WINAPI StallWatchProc(LPVOID) {
    LOGF("stall: watchdog thread started");
    while (!s_stallStop) {
        ::Sleep(500);
        StallCheck();
    }
    LOGF("stall: watchdog thread stopped");
    return 0;
}

// 窗口维护（记录普通窗口矩形、纠正 WindowResizer 的 4:3 窗口等）不必每帧执行：
// 最多 5 次/秒（200ms），其余帧直接返回，避免每帧十几个 Win32 窗口 API 调用。
static void MaintainWindowThrottled() {
    static ULONGLONG s_lastWinMaintTick = 0;
    const ULONGLONG nowTick = ::GetTickCount64();
    if (nowTick - s_lastWinMaintTick < 200) return;
    s_lastWinMaintTick = nowTick;
    if (s_wideHwnd && ::IsWindow(s_wideHwnd)) {
        RememberNormalWindow(s_wideHwnd);
        if (!s_inFullscreen && WindowLooksFullscreen(s_wideHwnd)) {
            // WindowResizer 的无边框全屏窗口只铺了 4:3 内容，把它保持原样式直接扩到整个显示器；
            // 不改它的样式/状态，Alt+Enter 退出全屏仍由 WindowResizer 自己恢复窗口。
            MONITORINFO mi;
            memset(&mi, 0, sizeof(mi));
            mi.cbSize = sizeof(mi);
            if (!WindowClientCoversMonitor(s_wideHwnd, &mi)) {
                const int x = mi.rcMonitor.left, y = mi.rcMonitor.top;
                const int w = mi.rcMonitor.right - x, h = mi.rcMonitor.bottom - y;
                s_inWindowAdjust = true;
                ::SetWindowPos(s_wideHwnd, HWND_TOP, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
                s_inWindowAdjust = false;
            }
        }
    }
    ApplySavedWindowRect();
    ApplyPendingWindowRestore();
    KeepFullscreenOnTop();
    if (s_wideEnabled && s_wideHwnd && !s_inFullscreen && !IsFullScreenWindow(s_wideHwnd)) {
        EnsureWideWindow(s_wideHwnd);
    }
}

static HRESULT STDMETHODCALLTYPE MyPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND hwndOverride, const RGNDATA* dirty) {
    s_lastPresentTick = ::GetTickCount64();
    LOG_ONCE(present_called, "hook: MyPresent called");
    MaintainWindowThrottled();
    if (s_d3dActive && s_dev) {
        // 不在 Present 线程碰设备：只置请求位，由游戏线程在 MyBeginScene 里完成合成
        EnsureDeviceVtablePatched("present");
        ::InterlockedExchange(&s_composeRequested, 1);
        return s_origPresent(dev, nullptr, nullptr, hwndOverride, dirty);
    }
    return s_origPresent(dev, src, dst, hwndOverride, dirty);
}

static HRESULT STDMETHODCALLTYPE MySwapPresent(IDirect3DSwapChain9* sc, const RECT* src, const RECT* dst, HWND hwndOverride, const RGNDATA* dirty, DWORD flags) {
    s_lastPresentTick = ::GetTickCount64();
    LOG_ONCE(swappresent_called, "hook: MySwapPresent called");
    {
        void* caller = _ReturnAddress();
        if (caller != s_dbgLastSwapPresentCaller) {
            s_dbgLastSwapPresentCaller = caller;
            char desc[256];
            DescribeAddr(caller, desc, sizeof(desc));
            LOGF("present: SwapChain::Present caller changed -> %s tid=%lu", desc, (unsigned long)::GetCurrentThreadId());
        }
    }
    MaintainWindowThrottled();
    if (s_d3dActive && s_dev) {
        // 不在 Present 线程碰设备：只置请求位，由游戏线程在 MyBeginScene 里完成合成（设备单线程访问）
        // 另外这里做一次 vtable 槽位自愈：Present 路径不依赖 slot 41，即使 BeginScene 钩子被写回原版也能救回来。
        EnsureDeviceVtablePatched("swap-present");
        ::InterlockedExchange(&s_composeRequested, 1);
        return s_origSwapPresent(sc, nullptr, nullptr, hwndOverride, dirty, flags);
    }
    return s_origSwapPresent(sc, src, dst, hwndOverride, dirty, flags);
}

// th123.exe 12.3 中 Direct3DCreate9 的唯一 thunk：0x81f6b8: jmp dword ptr [0x8572a0]
static const DWORD kAddrD3DCreate9Thunk = 0x0081F6B8;
static const DWORD kAddrD3DCreate9Iat = 0x008572A0;

typedef IDirect3D9* (WINAPI *Direct3DCreate9Fn)(UINT);
static Direct3DCreate9Fn s_origDirect3DCreate9 = nullptr;

// ---------------------------------------------------------------------------
// 无边框窗口守护线程 + Alt+Enter 切换（无边框全屏 <-> 4:3 窗口）
// ---------------------------------------------------------------------------
static HANDLE s_watchThread = nullptr;
static HANDLE s_kbHookThread = nullptr;
static HHOOK s_kbHook = nullptr;
static volatile DWORD s_kbHookThreadId = 0;
static volatile bool s_watchStop = false;
static volatile bool s_windowedByHotkey = false;
static volatile bool s_toggleRequested = false;
static volatile int s_resizePresetRequest = 0; // 1=大 2=中 3=小
static volatile bool s_swallowKeyUp = false;
static volatile DWORD s_swallowedVk = 0;
static volatile ULONGLONG s_swallowedTick = 0;
static volatile ULONGLONG s_lastToggleTick = 0;
static HWND s_windowedHwnd = nullptr;
static RECT s_windowedRect = { 0, 0, 0, 0 };
static LONG s_windowedStyle = 0;

static void RequestToggle() {
    ULONGLONG now = ::GetTickCount64();
    if (now - s_lastToggleTick < 250) return;
    s_lastToggleTick = now;
    s_toggleRequested = true;
}

static BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lParam) {
    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ::GetCurrentProcessId()) return TRUE;
    wchar_t cls[128] = { 0 };
    ::GetClassNameW(hwnd, cls, _countof(cls));
    if (wcsstr(cls, L"th123") || wcsstr(cls, L"TH123")) {
        *reinterpret_cast<HWND*>(lParam) = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND GetGameWindow() {
    static HWND s_hwnd = nullptr;
    if (!s_hwnd || !::IsWindow(s_hwnd)) {
        s_hwnd = ::FindWindowW(L"th123_110a", nullptr);
        if (!s_hwnd) {
            HWND candidate = nullptr;
            ::EnumWindows(EnumGameWindowProc, reinterpret_cast<LPARAM>(&candidate));
            s_hwnd = candidate;
        }
        if (!s_hwnd) return nullptr;
        LOGF("watch: found game window hwnd=0x%08lX", (unsigned long)(uintptr_t)s_hwnd);
    }
    return s_hwnd;
}

static bool IsBorderlessFullscreen(HWND hwnd) {
    if (!hwnd) return false;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !::GetMonitorInfoW(mon, &mi)) return false;
    RECT wr = { 0, 0, 0, 0 };
    ::GetWindowRect(hwnd, &wr);
    LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const LONG wantStyle = WS_POPUP | WS_VISIBLE;
    const int tol = 2;
    return style == wantStyle &&
           abs(wr.left - mi.rcMonitor.left) <= tol &&
           abs(wr.top - mi.rcMonitor.top) <= tol &&
           abs(wr.right - mi.rcMonitor.right) <= tol &&
           abs(wr.bottom - mi.rcMonitor.bottom) <= tol;
}

static void ApplyBorderlessFullscreen(HWND hwnd, bool logChange) {
    if (!hwnd) return;
    // 最小化/被别的全屏窗口遮挡时不要每 100ms 把游戏窗口强行还原到前台
    if (::IsIconic(hwnd)) return;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !::GetMonitorInfoW(mon, &mi)) return;
    RECT wr = { 0, 0, 0, 0 };
    ::GetWindowRect(hwnd, &wr);
    LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const LONG wantStyle = WS_POPUP | WS_VISIBLE;
    bool match = (style == wantStyle) &&
                 wr.left == mi.rcMonitor.left && wr.top == mi.rcMonitor.top &&
                 wr.right == mi.rcMonitor.right && wr.bottom == mi.rcMonitor.bottom;
    if (match) return;
    if (logChange) {
        LOG_ONCE(watch_resize_log, "watch: forcing borderless window to %ldx%ld (was style=0x%08lX rect=%ld,%ld,%ld,%ld)",
                 mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                 (unsigned long)style, wr.left, wr.top, wr.right, wr.bottom);
    }
    ::SetWindowLongW(hwnd, GWL_STYLE, wantStyle);
    ::SetWindowPos(hwnd, nullptr, mi.rcMonitor.left, mi.rcMonitor.top,
                   mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                   SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
}

static void ForceBorderlessWindow() {
    HWND hwnd = GetGameWindow();
    if (hwnd) ApplyBorderlessFullscreen(hwnd, true);
}

static void ApplyWindowedPreset(HWND hwnd, int preset) {
    if (!hwnd) return;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon || !::GetMonitorInfoW(mon, &mi)) return;
    const int workW = mi.rcWork.right - mi.rcWork.left;
    const int workH = mi.rcWork.bottom - mi.rcWork.top;
    const int monW = mi.rcMonitor.right - mi.rcMonitor.left;
    const int monH = mi.rcMonitor.bottom - mi.rcMonitor.top;
    if (monW <= 0 || monH <= 0) return;

    // 窗口客户区与全屏保持完全相同的宽高比（不是 4:3），这样黑区和两侧卡片不会被拉伸
    if (preset < 1 || preset > 3) preset = 2;
    const double fraction = (preset == 1) ? 0.90 : (preset == 2 ? 0.68 : 0.48);
    const int maxW = (preset == 1) ? 1920 : (preset == 2 ? 1280 : 960);
    int clientW = (int)(workW * fraction + 0.5);
    if (clientW > maxW) clientW = maxW;
    if (clientW < 480) clientW = 480;
    int clientH = (int)((double)clientW * (double)monH / (double)monW + 0.5);

    LONG style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    RECT r = { 0, 0, clientW, clientH };
    ::AdjustWindowRectEx(&r, style, FALSE, 0);
    int winW = r.right - r.left;
    int winH = r.bottom - r.top;
    // 保证窗口不超出工作区
    while ((winW > workW - 16 || winH > workH - 16) && clientW > 480) {
        clientW -= 40;
        clientH = (int)((double)clientW * (double)monH / (double)monW + 0.5);
        r = { 0, 0, clientW, clientH };
        ::AdjustWindowRectEx(&r, style, FALSE, 0);
        winW = r.right - r.left;
        winH = r.bottom - r.top;
    }
    int x = mi.rcWork.left + (workW - winW) / 2;
    int y = mi.rcWork.top + (workH - winH) / 2;
    s_windowedHwnd = hwnd;
    s_windowedStyle = style;
    s_windowedRect.left = x;
    s_windowedRect.top = y;
    s_windowedRect.right = x + winW;
    s_windowedRect.bottom = y + winH;
    LOGF("window preset %d -> client %dx%d outer=%dx%d at (%d,%d)", preset, clientW, clientH, winW, winH, x, y);
    ::SetWindowLongW(hwnd, GWL_STYLE, style);
    ::SetWindowPos(hwnd, nullptr, x, y, winW, winH,
                   SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
}

static void EnforceWindowedMode(HWND hwnd) {
    if (!hwnd || ::IsIconic(hwnd) || s_windowedHwnd != hwnd) return;
    RECT wr = { 0, 0, 0, 0 };
    ::GetWindowRect(hwnd, &wr);
    LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const int wantW = s_windowedRect.right - s_windowedRect.left;
    const int wantH = s_windowedRect.bottom - s_windowedRect.top;
    const int curW = wr.right - wr.left;
    const int curH = wr.bottom - wr.top;
    if (style == s_windowedStyle && curW == wantW && curH == wantH) {
        // 允许用户拖动窗口：位置变了就更新目标位置，不强制拉回
        if (wr.left != s_windowedRect.left || wr.top != s_windowedRect.top) {
            s_windowedRect.left = wr.left;
            s_windowedRect.top = wr.top;
            s_windowedRect.right = wr.left + wantW;
            s_windowedRect.bottom = wr.top + wantH;
        }
        return;
    }
    ::SetWindowLongW(hwnd, GWL_STYLE, s_windowedStyle);
    ::SetWindowPos(hwnd, nullptr, s_windowedRect.left, s_windowedRect.top, wantW, wantH,
                   SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
}

static void ToggleFullscreenHotkey() {
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    if (IsBorderlessFullscreen(hwnd)) {
        s_windowedByHotkey = true;
        ApplyWindowedPreset(hwnd, 2);
    } else {
        s_windowedByHotkey = false;
        LOGF("Alt+Enter -> borderless fullscreen");
        if (::IsIconic(hwnd)) ::ShowWindow(hwnd, SW_RESTORE);
        ApplyBorderlessFullscreen(hwnd, false);
    }
}

static void RequestResizePreset(int preset) {
    if (preset < 1 || preset > 3) return;
    s_resizePresetRequest = preset;
}

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && lParam) {
        const KBDLLHOOKSTRUCT* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        const DWORD vk = k->vkCode;
        const bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        const bool up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        HWND game = GetGameWindow();
        HWND fg = ::GetForegroundWindow();
        DWORD fgPid = 0;
        if (fg) ::GetWindowThreadProcessId(fg, &fgPid);
        const bool gameFg = game && (fg == game || (fg && ::IsChild(game, fg)) || fgPid == ::GetCurrentProcessId());
        if (gameFg) RecordKeyEvent(vk, k->scanCode, k->flags, down);
        // 只记录按键，不做任何拦截/抢焦点。
        if (g_cfg.borderlessFullscreen && (vk == VK_RETURN || vk == '1' || vk == '2' || vk == '3')) {
            if (down && (k->flags & LLKHF_ALTDOWN)) {
                const ULONGLONG now = ::GetTickCount64();
                if (s_swallowedVk == vk && now - s_swallowedTick < 1500) return 1; // 长按重复不反复触发
                HWND game = GetGameWindow();
                HWND fg = ::GetForegroundWindow();
                DWORD fgPid = 0;
                if (fg) ::GetWindowThreadProcessId(fg, &fgPid);
                if (game && (fg == game || ::IsChild(game, fg) || fgPid == ::GetCurrentProcessId())) {
                    s_swallowedVk = vk;
                    s_swallowedTick = now;
                    if (vk == VK_RETURN) RequestToggle();
                    else if (vk == '1') RequestResizePreset(1);
                    else if (vk == '2') RequestResizePreset(2);
                    else if (vk == '3') RequestResizePreset(3);
                    return 1; // 吞掉 Alt 组合键，避免游戏再自己处理
                }
            } else if (up && s_swallowedVk == vk) {
                s_swallowedVk = 0;
                return 1;
            }
        }
    }
    return ::CallNextHookEx(s_kbHook, nCode, wParam, lParam);
}


static DWORD WINAPI WatchThreadProc(LPVOID) {
    while (!s_watchStop) {
        ::Sleep(100);
        if (s_watchStop) break;
        if (!g_cfg.borderlessFullscreen) continue;

        // 热键（Alt+Enter / Alt+1/2/3）只由低级键盘钩子处理，这里不做按键轮询
        if (s_toggleRequested) {
            s_toggleRequested = false;
            ToggleFullscreenHotkey();
        }
        if (s_resizePresetRequest) {
            const int preset = s_resizePresetRequest;
            s_resizePresetRequest = 0;
            HWND hwnd = GetGameWindow();
            if (hwnd) {
                s_windowedByHotkey = true;
                ApplyWindowedPreset(hwnd, preset);
            }
        }
        // 保持目标窗口形态：窗口模式下不被游戏/其他模块拉回全屏，全屏模式下保持无边框全屏
        HWND hwnd = GetGameWindow();
        if (s_windowedByHotkey) {
            if (hwnd) EnforceWindowedMode(hwnd);
        } else {
            if (hwnd) ApplyBorderlessFullscreen(hwnd, true);
        }
    }
    return 0;
}

static DWORD WINAPI KeyboardHookThreadProc(LPVOID) {
    s_kbHookThreadId = ::GetCurrentThreadId();
    HMODULE hMod = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&LowLevelKeyboardProc), &hMod);
    s_kbHook = ::SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hMod, 0);
    // 事件驱动热键兜底（不轮询）：低级钩子被拦截时仍能由系统发 WM_HOTKEY
    const UINT modAlt = MOD_ALT | 0x4000 /* MOD_NOREPEAT */;
    BOOL hk1 = FALSE, hk2 = FALSE, hk3 = FALSE, hk4 = FALSE;
    if (g_cfg.borderlessFullscreen) {
        hk1 = ::RegisterHotKey(nullptr, 1, modAlt, VK_RETURN);
        hk2 = ::RegisterHotKey(nullptr, 2, modAlt, '1');
        hk3 = ::RegisterHotKey(nullptr, 3, modAlt, '2');
        hk4 = ::RegisterHotKey(nullptr, 4, modAlt, '3');
    }
    LOGF("WindowHook: keyboard hook=%s hotkeys=%d%d%d%d",
         s_kbHook ? "ok" : "FAILED", hk1 ? 1 : 0, hk2 ? 1 : 0, hk3 ? 1 : 0, hk4 ? 1 : 0);
    MSG msg;
    while (!s_watchStop && ::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_HOTKEY && g_cfg.borderlessFullscreen) {
            const int id = (int)msg.wParam;
            if (id == 1) RequestToggle();
            else if (id >= 2 && id <= 4) RequestResizePreset(id - 1);
            continue;
        }
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    ::UnregisterHotKey(nullptr, 1);
    ::UnregisterHotKey(nullptr, 2);
    ::UnregisterHotKey(nullptr, 3);
    ::UnregisterHotKey(nullptr, 4);
    if (s_kbHook) {
        ::UnhookWindowsHookEx(s_kbHook);
        s_kbHook = nullptr;
    }
    s_kbHookThreadId = 0;
    return 0;
}

static IDirect3D9* WINAPI MyDirect3DCreate9(UINT sdkVersion) {
    Direct3DCreate9Fn orig = nullptr;
    // 动态读取 IAT 槽，保留其他 mod 之后对 Direct3DCreate9 的 Detours/IAT 钩子链
    orig = *reinterpret_cast<Direct3DCreate9Fn*>(kAddrD3DCreate9Iat);
    if (!orig || reinterpret_cast<void*>(orig) == reinterpret_cast<void*>(&MyDirect3DCreate9)) {
        orig = s_origDirect3DCreate9;
    }
    IDirect3D9* d3d = orig ? orig(sdkVersion) : nullptr;
    if (!d3d) return nullptr;
    void*** vtblPtr = reinterpret_cast<void***>(d3d);
    if (PatchVtableSlot(vtblPtr, 16, reinterpret_cast<void*>(&MyCreateDevice), reinterpret_cast<void**>(&s_origCreateDevice))) {
        LOGF("Direct3DCreate9: CreateDevice vtable hooked");
    } else {
        LOGF("Direct3DCreate9: failed to hook CreateDevice");
    }
    return d3d;
}

bool WindowHook_Install() {
    if (!s_crashVeh) {
        s_crashVeh = ::AddVectoredExceptionHandler(1, CrashVeh);
        LOGF("crash: VEH installed handle=%p", s_crashVeh);
    }
    // 让进程按显示器物理像素运行：否则 150% 缩放下 1664x960 的窗口会被 DWM 再放大 1.5 倍，
    // 画面和卡片都会发糊。这里只设置 DPI 感知，不接管窗口/全屏/热键。
    {
        HMODULE u32 = ::GetModuleHandleW(L"user32.dll");
        typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);
        auto fnCtx = u32 ? reinterpret_cast<SetProcessDpiAwarenessContextFn>(::GetProcAddress(u32, "SetProcessDpiAwarenessContext")) : nullptr;
        BOOL dpiOk = FALSE;
        if (fnCtx) {
            dpiOk = fnCtx(reinterpret_cast<HANDLE>(-4));
            LOGF("WindowHook: SetProcessDpiAwarenessContext(PMv2) -> %d (err=%lu)", dpiOk ? 1 : 0, dpiOk ? 0ul : ::GetLastError());
        }
        if (!dpiOk) {
            typedef BOOL (WINAPI *SetProcessDPIAwareFn)(void);
            auto fnOld = u32 ? reinterpret_cast<SetProcessDPIAwareFn>(::GetProcAddress(u32, "SetProcessDPIAware")) : nullptr;
            if (fnOld) {
                BOOL oldOk = fnOld();
                LOGF("WindowHook: SetProcessDPIAware -> %d (err=%lu)", oldOk ? 1 : 0, oldOk ? 0ul : ::GetLastError());
            }
        }
    }

    // DPI 感知设定后再读取保存的窗口矩形，否则 MonitorFromRect 返回的是 150% 缩放后的逻辑尺寸
    LoadSavedWindowRect();

    // 不再接管控件窗口/无边框全屏/热键；只安装 D3D9 合成钩子，让卡片按左右侧栏显示。
    HMODULE exe = ::GetModuleHandleW(nullptr);
    if (!exe) {
        LOGF("WindowHook: no main module");
        return false;
    }

    bool ok3 = false;
    const BYTE* thunk = reinterpret_cast<const BYTE*>(kAddrD3DCreate9Thunk);
    if (thunk[0] == 0xFF && thunk[1] == 0x25) {
        s_origDirect3DCreate9 = *reinterpret_cast<Direct3DCreate9Fn*>(kAddrD3DCreate9Iat);
        DWORD oldProt = 0;
        if (::VirtualProtect((PVOID)kAddrD3DCreate9Thunk, 8, PAGE_EXECUTE_WRITECOPY, &oldProt)) {
            TamperNearJmp(kAddrD3DCreate9Thunk, reinterpret_cast<DWORD>(&MyDirect3DCreate9));
            DWORD dummy = 0;
            ::VirtualProtect((PVOID)kAddrD3DCreate9Thunk, 8, oldProt, &dummy);
            ::FlushInstructionCache(::GetCurrentProcess(), NULL, 0);
            ok3 = true;
            LOGF("WindowHook: Direct3DCreate9 thunk patched at 0x%08lX", (unsigned long)kAddrD3DCreate9Thunk);
        }
    }
    if (!ok3) {
        ok3 = PatchIat(exe, "d3d9.dll", "Direct3DCreate9", reinterpret_cast<void*>(&MyDirect3DCreate9), reinterpret_cast<void**>(&s_origDirect3DCreate9));
    }
    LOGF("WindowHook: Direct3DCreate9=%d (windowful hooks disabled)", ok3);
    if (!s_kbHookThread) {
        s_watchStop = false;
        ::SetLastError(0);
        s_kbHookThread = ::CreateThread(nullptr, 0, KeyboardHookThreadProc, nullptr, 0, nullptr);
        LOGF("WindowHook: keyboard logger thread handle=%p err=%lu", (void*)s_kbHookThread, s_kbHookThread ? 0ul : ::GetLastError());
    }
    if (!s_stallThread) {
        s_stallStop = false;
        ::SetLastError(0);
        s_stallThread = ::CreateThread(nullptr, 0, StallWatchProc, nullptr, 0, nullptr);
        LOGF("stall: CreateThread handle=%p err=%lu", (void*)s_stallThread, s_stallThread ? 0ul : ::GetLastError());
    }
    return true;
}

void WindowHook_Shutdown() {
    if (s_wideHwnd && ::IsWindow(s_wideHwnd)) SaveSavedWindowRect(s_wideHwnd);
    s_stallStop = true;
    if (s_stallThread) {
        ::WaitForSingleObject(s_stallThread, 1500);
        ::CloseHandle(s_stallThread);
        s_stallThread = nullptr;
    }
    s_watchStop = true;
    if (s_kbHookThreadId) ::PostThreadMessageW(s_kbHookThreadId, WM_QUIT, 0, 0);
    if (s_watchThread) {
        ::WaitForSingleObject(s_watchThread, 1000);
        ::CloseHandle(s_watchThread);
        s_watchThread = nullptr;
    }
    if (s_kbHookThread) {
        ::WaitForSingleObject(s_kbHookThread, 1000);
        ::CloseHandle(s_kbHookThread);
        s_kbHookThread = nullptr;
    }
    s_d3dActive = false;
    ReleaseDeviceResources();
    if (s_swapChain) { s_swapChain->Release(); s_swapChain = nullptr; }
}