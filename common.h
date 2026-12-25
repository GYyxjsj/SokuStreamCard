#pragma once

#include <windows.h>
#include <d3d9.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>

#define SWRS_USES_HASH
#include "swrs.h"

// ---------------------------------------------------------------------------
// 日志：开发版（/DMOD_DEBUG）写入 SokuStreamCard.log；发行版宏为空
// ---------------------------------------------------------------------------
#ifdef MOD_DEBUG
extern wchar_t g_logPathW[MAX_PATH];
void LogInitW(HMODULE hModule);
void LogRaw(const char* fmt, ...);
#define LOGF(fmt, ...) LogRaw(fmt, ##__VA_ARGS__)
#else
#define LOGF(fmt, ...) ((void)0)
#endif

// 进度条/一次性日志用：保证某处只记录一次
#define LOG_ONCE(id, fmt, ...) do { \
    static bool s_logged_##id = false; \
    if (!s_logged_##id) { s_logged_##id = true; LOGF(fmt, ##__VA_ARGS__); } \
} while (0)

// ---------------------------------------------------------------------------
// 公共小工具
// ---------------------------------------------------------------------------
inline bool IsReadablePtr(const void* p, size_t len = 1) {
    if (!p) return false;
    return ::IsBadReadPtr(p, (UINT_PTR)len) == FALSE;
}

inline void CopyUtf8ToWide(const char* src, wchar_t* dst, int dstCap) {
    if (!dst || dstCap <= 0) return;
    dst[0] = 0;
    if (!src || !src[0]) return;
    int n = ::MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dstCap);
    if (n <= 0) {
        n = ::MultiByteToWideChar(CP_ACP, 0, src, -1, dst, dstCap);
    }
    if (n <= 0) dst[0] = 0;
    dst[dstCap - 1] = 0;
}