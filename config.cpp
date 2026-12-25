#include "config.h"

Config g_cfg;

static wchar_t s_cfgPathW[MAX_PATH];
static wchar_t s_cfgDirW[MAX_PATH] = L"";

const wchar_t* Config_GetDirW() {
    return s_cfgDirW;
}

void Config_Load(HMODULE hMyModule) {
    // 默认值（与 spec.md 第 3 节一致）
    g_cfg.borderlessFullscreen = 0;
    g_cfg.minSideWidthPx = 140;
    g_cfg.showInSelect = 1;
    g_cfg.showInReplay = 1;
    g_cfg.cardOpacity = 230;
    g_cfg.showSkillLevels = 1;
    g_cfg.showRating = 1;
    wcscpy_s(g_cfg.faceName, L"Microsoft YaHei");
    g_cfg.fontScale = 1.0f;
    g_cfg.ratingEnabled = 1;
    g_cfg.apiTimeoutMs = 8000;
    g_cfg.cacheSeconds = 180;

    s_cfgPathW[0] = 0;
    s_cfgDirW[0] = 0;
    if (!hMyModule) return;
    if (::GetModuleFileNameW(hMyModule, s_cfgPathW, MAX_PATH) == 0) {
        s_cfgPathW[0] = 0;
        return;
    }
    ::PathRemoveFileSpecW(s_cfgPathW);
    wcscpy_s(s_cfgDirW, s_cfgPathW);
    ::PathAppendW(s_cfgPathW, L"SokuStreamCard.ini");

    LPCWSTR path = s_cfgPathW;
    g_cfg.borderlessFullscreen = ::GetPrivateProfileIntW(L"Display", L"BorderlessFullscreen", g_cfg.borderlessFullscreen, path) != 0 ? 1 : 0;
    g_cfg.minSideWidthPx = ::GetPrivateProfileIntW(L"Display", L"MinSideWidthPx", g_cfg.minSideWidthPx, path);
    g_cfg.showInSelect = ::GetPrivateProfileIntW(L"Display", L"ShowInSelect", g_cfg.showInSelect, path) != 0 ? 1 : 0;
    g_cfg.showInReplay = ::GetPrivateProfileIntW(L"Display", L"ShowInReplay", g_cfg.showInReplay, path) != 0 ? 1 : 0;
    g_cfg.cardOpacity = ::GetPrivateProfileIntW(L"Display", L"CardOpacity", g_cfg.cardOpacity, path);

    g_cfg.showSkillLevels = ::GetPrivateProfileIntW(L"Card", L"ShowSkillLevels", g_cfg.showSkillLevels, path) != 0 ? 1 : 0;
    g_cfg.showRating = ::GetPrivateProfileIntW(L"Card", L"ShowRating", g_cfg.showRating, path) != 0 ? 1 : 0;

    wchar_t face[128] = L"";
    ::GetPrivateProfileStringW(L"Font", L"FaceName", g_cfg.faceName, face, _countof(face), path);
    if (face[0]) wcscpy_s(g_cfg.faceName, face);

    wchar_t scaleBuf[32] = L"";
    ::GetPrivateProfileStringW(L"Font", L"Scale", L"1.0", scaleBuf, _countof(scaleBuf), path);
    wchar_t* endp = nullptr;
    double scale = wcstod(scaleBuf, &endp);
    if (endp != scaleBuf && scale >= 0.1 && scale <= 10.0) g_cfg.fontScale = (float)scale;

    g_cfg.ratingEnabled = ::GetPrivateProfileIntW(L"Rating", L"Enabled", g_cfg.ratingEnabled, path) != 0 ? 1 : 0;
    g_cfg.apiTimeoutMs = ::GetPrivateProfileIntW(L"Rating", L"ApiTimeoutMs", g_cfg.apiTimeoutMs, path);
    g_cfg.cacheSeconds = ::GetPrivateProfileIntW(L"Rating", L"CacheSeconds", g_cfg.cacheSeconds, path);

    if (g_cfg.minSideWidthPx < 0) g_cfg.minSideWidthPx = 0;
    if (g_cfg.cardOpacity < 0) g_cfg.cardOpacity = 0;
    if (g_cfg.cardOpacity > 255) g_cfg.cardOpacity = 255;
    if (g_cfg.apiTimeoutMs < 500) g_cfg.apiTimeoutMs = 500;
    if (g_cfg.apiTimeoutMs > 60000) g_cfg.apiTimeoutMs = 60000;
    if (g_cfg.cacheSeconds < 180) g_cfg.cacheSeconds = 180;

    LOGF("config: borderless=%d minSide=%d select=%d replay=%d opacity=%d skill=%d rating=%d face=%ls scale=%.2f ratingEnabled=%d timeout=%d cache=%d",
         g_cfg.borderlessFullscreen, g_cfg.minSideWidthPx, g_cfg.showInSelect, g_cfg.showInReplay,
         g_cfg.cardOpacity, g_cfg.showSkillLevels, g_cfg.showRating, g_cfg.faceName, g_cfg.fontScale,
         g_cfg.ratingEnabled, g_cfg.apiTimeoutMs, g_cfg.cacheSeconds);
}
