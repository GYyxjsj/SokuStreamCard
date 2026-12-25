#include "common.h"
#include "config.h"
#include "state.h"
#include "rating_client.h"
#include "window_hook.h"

#ifdef MOD_DEBUG
wchar_t g_logPathW[MAX_PATH];

void LogInitW(HMODULE hModule) {
    g_logPathW[0] = 0;
    if (!hModule) return;
    if (::GetModuleFileNameW(hModule, g_logPathW, MAX_PATH) == 0) {
        g_logPathW[0] = 0;
        return;
    }
    ::PathRemoveFileSpecW(g_logPathW);
    ::PathAppendW(g_logPathW, L"SokuStreamCard.log");
}

void LogRaw(const char* fmt, ...) {
    if (!g_logPathW[0]) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_logPathW, L"a") != 0 || !f) return;
    SYSTEMTIME st;
    ::GetLocalTime(&st);
    fprintf(f, "[%04u-%02u-%02u %02u:%02u:%02u.%03u][%llu] ",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            (unsigned long long)::GetTickCount64());
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}
#endif

// ---------------------------------------------------------------------------
// 场景/对战虚表渲染钩子（只做保底：真正绘制在 D3D9 Present 钩子里完成）
// ---------------------------------------------------------------------------
static DWORD s_origBMRender = 0;
static DWORD s_origSelSVRender = 0;
static DWORD s_origSelCLRender = 0;

static int __fastcall OnBattleManagerRender(void* This) {
    LOG_ONCE(bm_render_called, "hook: CBattleManager::Render called");
    return Ccall(This, s_origBMRender, int, ())();
}

static int __fastcall OnSelectSVRender(void* This) {
    LOG_ONCE(sel_sv_render_called, "hook: CSelectSV::Render called");
    return Ccall(This, s_origSelSVRender, int, ())();
}

static int __fastcall OnSelectCLRender(void* This) {
    LOG_ONCE(sel_cl_render_called, "hook: CSelectCL::Render called");
    return Ccall(This, s_origSelCLRender, int, ())();
}

static bool InstallRenderHooks() {
    DWORD old = 0;
    if (!::VirtualProtect((PVOID)rdata_Offset, rdata_Size, PAGE_EXECUTE_WRITECOPY, &old)) {
        LOGF("hook: VirtualProtect rdata failed err=%lu", ::GetLastError());
        return false;
    }
    s_origBMRender = TamperDword(vtbl_CBattleManager + 0x38, union_cast<DWORD>(&OnBattleManagerRender));
    s_origSelSVRender = TamperDword(vtbl_CSelectSV + 0x08, union_cast<DWORD>(&OnSelectSVRender));
    s_origSelCLRender = TamperDword(vtbl_CSelectCL + 0x08, union_cast<DWORD>(&OnSelectCLRender));
    DWORD dummy = 0;
    ::VirtualProtect((PVOID)rdata_Offset, rdata_Size, old, &dummy);
    ::FlushInstructionCache(::GetCurrentProcess(), NULL, 0);
    LOGF("hook: render hooks installed BM=0x%08lX SV=0x%08lX CL=0x%08lX", (unsigned long)s_origBMRender, (unsigned long)s_origSelSVRender, (unsigned long)s_origSelCLRender);
    return true;
}

// ---------------------------------------------------------------------------
// 导出契约
// ---------------------------------------------------------------------------
extern "C" __declspec(dllexport) bool CheckVersion(const BYTE hash[16]) {
    return ::memcmp(TARGET_HASH, hash, sizeof(TARGET_HASH)) == 0;
}

extern "C" __declspec(dllexport) bool Initialize(HMODULE hMyModule, HMODULE /*hParentModule*/) {
#ifdef MOD_DEBUG
    LogInitW(hMyModule);
#endif
    LOGF("==== SokuStreamCard Initialize ====");
    Config_Load(hMyModule);
    Rating_Init();
    WindowHook_Install();
    // 不再替换 CSelectSV/CSelectCL/CBattleManager 的虚表 Render：卡片绘制已经全部在 D3D9 Present 完成，
    // 这些 vtable hook 对联机选人/对战没有作用，反而可能因联机场景类差异导致闪退。
    LOGF("==== Initialize done ====");
    return true;
}

extern "C" int APIENTRY DllMain(HMODULE, DWORD, LPVOID) {
    return TRUE;
}