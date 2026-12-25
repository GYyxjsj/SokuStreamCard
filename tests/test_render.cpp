// tests/test_render.cpp — D3D9 卡片渲染黑盒测试：直接调用 CardRenderer_Draw（与 ComposeFrame 内相同调用），
// 把结果回读成 PNG 存到 tests\build\render_out\ 。用真实的 D3D9 设备 + 真实 assets 图片 + GDI 字体。
#include <windows.h>
#include <d3d9.h>
#include <gdiplus.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>

#include "config.h"
#include "state.h"
#include "rating_client.h"
#include "card_renderer.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "winhttp.lib")

static HWND g_hwnd = nullptr;
static IDirect3D9* g_d3d = nullptr;
static IDirect3DDevice9* g_dev = nullptr;
static int g_devW = 2408, g_devH = 1433;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

static bool InitD3D() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SSC_TestRender";
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"render", WS_OVERLAPPEDWINDOW, 0, 0, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_hwnd) { printf("CreateWindow failed\n"); return false; }
    g_d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!g_d3d) { printf("Direct3DCreate9 failed\n"); return false; }
    D3DPRESENT_PARAMETERS pp = {};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = g_hwnd;
    pp.BackBufferWidth = g_devW;
    pp.BackBufferHeight = g_devH;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    HRESULT hr = g_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &g_dev);
    if (FAILED(hr) || !g_dev) { printf("CreateDevice failed hr=0x%08lX\n", (unsigned long)hr); return false; }
    return true;
}

static RECT ComputeContent(int fullW, int fullH) {
    float scale = (float)fullW / 640.0f;
    float scaleY = (float)fullH / 480.0f;
    if (scaleY < scale) scale = scaleY;
    const float screenCw = 640.0f * scale;
    const float screenCh = 480.0f * scale;
    const float screenX = ((float)fullW - screenCw) * 0.5f;
    const float screenY = ((float)fullH - screenCh) * 0.5f;
    RECT r;
    r.left = (int)(screenX + 0.5f);
    r.top = (int)(screenY + 0.5f);
    r.right = r.left + (int)(screenCw + 0.5f);
    r.bottom = r.top + (int)(screenCh + 0.5f);
    if (r.right > fullW) r.right = fullW;
    if (r.bottom > fullH) r.bottom = fullH;
    return r;
}

static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<BYTE> buf(size);
    Gdiplus::ImageCodecInfo* pInfo = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(num, size, pInfo);
    for (UINT j = 0; j < num; ++j) {
        if (wcscmp(pInfo[j].MimeType, format) == 0) { *pClsid = pInfo[j].Clsid; return (int)j; }
    }
    return -1;
}

static bool SavePng(const wchar_t* path, const unsigned char* bgra, int w, int h) {
    // bgra: 行连续，字节序 B,G,R,A
    Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppRGB, const_cast<BYTE*>(bgra));
    if (bmp.GetLastStatus() != Gdiplus::Ok) return false;
    CLSID clsid;
    if (GetEncoderClsid(L"image/png", &clsid) < 0) return false;
    return bmp.Save(path, &clsid, nullptr) == Gdiplus::Ok;
}

struct RenderStats {
    int yellowPixelsLeft = 0;
    int yellowPixelsRight = 0;
    int nonBlackLeft = 0;
    int nonBlackRight = 0;
};

static bool RenderScenario(const char* outName, int fullW, int fullH,
                           const MatchSnapshot& ms, const RatingSnapshot& rs, const Config& cfg,
                           RenderStats* stats, const RECT* contentOverride = nullptr, float fx = 1.0f) {
    IDirect3DSurface9* back = nullptr;
    g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
    if (!back) { printf("GetBackBuffer failed\n"); return false; }
    D3DSURFACE_DESC bd = {};
    back->GetDesc(&bd);
    IDirect3DSurface9* rt = nullptr;
    IDirect3DSurface9* tempRt = nullptr;
    if ((int)bd.Width == fullW && (int)bd.Height == fullH) {
        rt = back;
    } else {
        back->Release();
        back = nullptr;
        HRESULT hr = g_dev->CreateRenderTarget(fullW, fullH, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &tempRt, nullptr);
        if (FAILED(hr) || !tempRt) { printf("CreateRenderTarget failed\n"); return false; }
        rt = tempRt;
    }
    g_dev->SetRenderTarget(0, rt);
    D3DVIEWPORT9 vp = { 0, 0, (DWORD)fullW, (DWORD)fullH, 0.0f, 1.0f };
    g_dev->SetViewport(&vp);
    g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    RECT content = contentOverride ? *contentOverride : ComputeContent(fullW, fullH);
    D3DRECT gameRc = { (LONG)content.left, (LONG)content.top, (LONG)content.right, (LONG)content.bottom };
    g_dev->Clear(1, &gameRc, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 36, 72, 96), 1.0f, 0);

    g_dev->BeginScene();
    CardRenderer_Draw(g_dev, fullW, fullH, content, fx, ms, rs, cfg);
    g_dev->EndScene();

    IDirect3DSurface9* sys = nullptr;
    HRESULT hr = g_dev->CreateOffscreenPlainSurface(fullW, fullH, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr);
    if (FAILED(hr) || !sys) { printf("CreateOffscreenPlainSurface failed hr=0x%08lX\n", (unsigned long)hr); return false; }
    hr = g_dev->GetRenderTargetData(rt, sys);
    if (FAILED(hr)) { printf("GetRenderTargetData failed hr=0x%08lX\n", (unsigned long)hr); sys->Release(); return false; }
    D3DLOCKED_RECT lr = {};
    sys->LockRect(&lr, nullptr, D3DLOCK_READONLY);
    std::vector<unsigned char> buf((size_t)fullW * fullH * 4);
    for (int y = 0; y < fullH; ++y) {
        memcpy(buf.data() + (size_t)y * fullW * 4, (const unsigned char*)lr.pBits + (size_t)y * lr.Pitch, (size_t)fullW * 4);
    }
    sys->UnlockRect();
    sys->Release();

    // 像素统计：手牌黄框颜色 (R=255,G=236,B=76) / 非黑像素
    if (stats) {
        for (int y = 0; y < fullH; ++y) {
            const unsigned char* row = buf.data() + (size_t)y * fullW * 4;
            for (int x = 0; x < fullW; ++x) {
                const unsigned char b = row[x * 4 + 0], g = row[x * 4 + 1], r = row[x * 4 + 2];
                const bool yellow = (r == 255 && g == 236 && b == 76);
                const bool nonBlack = (r | g | b) != 0;
                if (x < content.left) { if (yellow) stats->yellowPixelsLeft++; if (nonBlack) stats->nonBlackLeft++; }
                else if (x >= content.right) { if (yellow) stats->yellowPixelsRight++; if (nonBlack) stats->nonBlackRight++; }
            }
        }
    }

    wchar_t path[512];
    swprintf_s(path, L"D:\\My_Documents\\dsh_workspace\\则mod\\tests\\build\\render_out\\%hs.png", outName);
    bool ok = SavePng(path, buf.data(), fullW, fullH);
    printf("  [%s] %s  %dx%d  yellow L=%d R=%d  nonBlack L=%d R=%d\n", ok ? "ok" : "FAIL", outName, fullW, fullH,
           stats ? stats->yellowPixelsLeft : -1, stats ? stats->yellowPixelsRight : -1,
           stats ? stats->nonBlackLeft : -1, stats ? stats->nonBlackRight : -1);

    g_dev->SetRenderTarget(0, nullptr);
    if (tempRt) tempRt->Release();
    if (back) back->Release();
    return ok;
}

// ---- 构造常用快照 ----
static MatchSnapshot BaseSnapshot() {
    MatchSnapshot s = {};
    s.visible = true;
    s.isSelect = false;
    s.isBattle = true;
    s.sceneId = 5;
    s.left.charId = 0; s.left.moveCount = 4;
    s.right.charId = 4; s.right.moveCount = 5;
    for (int i = 0; i < 5; ++i) { s.left.slotLevel[i] = -1; s.right.slotLevel[i] = -1; s.left.skillVariant[i] = 1; s.right.skillVariant[i] = 1; }
    return s;
}

static RatingSnapshot BaseRating() {
    RatingSnapshot r = {};
    r.left.found = true; r.left.rating = 1092.0; r.left.rd = 45.5; strcpy_s(r.left.displayName, "uuz");
    r.right.found = true; r.right.rating = 1048.0; r.right.rd = 60.0; strcpy_s(r.right.displayName, "liu");
    r.predictionValid = true;
    r.leftWin = 8.7; r.leftLose = 11.3; r.rightWin = 11.3; r.rightLose = 8.7;
    return r;
}

static void SetName(SideSnapshot& s, const wchar_t* n) {
    wcsncpy_s(s.name, n, _TRUNCATE);
    WideCharToMultiByte(CP_UTF8, 0, n, -1, s.nameUtf8, (int)sizeof(s.nameUtf8), nullptr, nullptr);
}

int main() {
    SetConsoleOutputCP(65001);
    CreateDirectoryW(L"D:\\My_Documents\\dsh_workspace\\则mod\\tests\\build\\render_out", nullptr);
    Gdiplus::GdiplusStartupInput gi; ULONG_PTR token = 0; Gdiplus::GdiplusStartup(&token, &gi, nullptr);

    Config_Load(GetModuleHandleW(nullptr)); // 设 Config_GetDirW = 测试 exe 目录（tests\build，里面有 assets junction）
    printf("config dir in use: %ls\n", Config_GetDirW());
    if (!InitD3D()) return 1;
    printf("d3d device ok: %dx%d\n", g_devW, g_devH);

    // ---- 01 默认对战 ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        s.left.slotLevel[0] = 2; s.left.slotLevel[1] = 1; s.left.slotLevel[3] = 3;
        s.left.skillVariant[0] = 1; s.left.skillVariant[1] = 2; s.left.skillVariant[2] = 3; s.left.skillVariant[3] = 1;
        s.right.slotLevel[0] = 1; s.right.slotLevel[1] = 2; s.right.slotLevel[2] = 3; s.right.slotLevel[3] = 4; s.right.slotLevel[4] = 1;
        s.right.skillVariant[0] = 3; s.right.skillVariant[1] = 1; s.right.skillVariant[2] = 2; s.right.skillVariant[3] = 3; s.right.skillVariant[4] = 1;
        const unsigned short lcopy[20] = {102,102,102,102,105,105,105,105,203,203,203,203,204,204,204,204,205,205,205,205};
        const unsigned short lorder[20] = {205,102,205,105,203, 102,105,102,105,203,204,203,204,102, 204,204,105,102,203,205};
        for (int i = 0; i < 20; ++i) s.left.deck[i] = lorder[i];
        for (int i = 0; i < 5; ++i) s.left.deckState[i] = 2;
        for (int i = 5; i < 19; ++i) s.left.deckState[i] = 1;
        s.left.deckState[19] = 3;
        const unsigned short rorder[20] = {0,1,2, 13,18,101,101,102,102,201,201,204,204,205, 207,207,207,208,209,210};
        for (int i = 0; i < 20; ++i) s.right.deck[i] = rorder[i];
        for (int i = 0; i < 3; ++i) s.right.deckState[i] = 2;
        for (int i = 3; i < 15; ++i) s.right.deckState[i] = 1;
        for (int i = 15; i < 20; ++i) s.right.deckState[i] = 3;
        RatingSnapshot r = BaseRating();
        RenderStats st; RenderScenario("01_battle_default", 2408, 1433, s, r, g_cfg, &st);
    }

    // ---- 02 长名字 / 无名字 / pending / N/A / 随机角色(无立绘) / Lv 未升级 ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"一二三四五六七八九十");
        s.right.name[0] = 0; s.right.nameUtf8[0] = 0;
        s.left.charId = 19; s.left.moveCount = 4;   // 诹访子
        s.right.charId = 20; s.right.moveCount = 4; // 随机（无立绘资源）
        RatingSnapshot r = {};
        r.left.pending = true;
        r.right.found = false; r.right.pending = false;
        r.predictionValid = false;
        RenderStats st; RenderScenario("02_longname_missing_rating", 2408, 1433, s, r, g_cfg, &st);
    }

    // ---- 03 关闭 rating 与技能区 ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        Config c = g_cfg; c.showRating = 0; c.showSkillLevels = 0; c.ratingEnabled = 0;
        RatingSnapshot r = BaseRating(); r.predictionValid = false;
        RenderStats st; RenderScenario("03_no_rating_no_skill", 2408, 1433, s, r, c, &st);
    }

    // ---- 04/05 字号缩放 ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        Config c = g_cfg; c.fontScale = 0.8f;
        RatingSnapshot r = BaseRating();
        RenderScenario("04_scale_0.8", 2408, 1433, s, r, c, nullptr);
        c.fontScale = 1.25f;
        RenderScenario("05_scale_1.25", 2408, 1433, s, r, c, nullptr);
    }

    // ---- 06/07 窄侧栏（1920x1080 → 左右 240；1840x1080 → 左右 200；1680x1080 → 左右 120 < MinSideWidthPx 140，不画卡片） ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        RatingSnapshot r = BaseRating();
        RenderStats st6, st7, st8;
        RenderScenario("06_1920x1080", 1920, 1080, s, r, g_cfg, &st6);
        RenderScenario("07_1840x1080_narrow", 1840, 1080, s, r, g_cfg, &st7);
        RenderScenario("08_1680x1080_too_narrow", 1680, 1080, s, r, g_cfg, &st8);
        printf("  expect 08: nonBlack L=%d R=%d both 0\n", st8.nonBlackLeft, st8.nonBlackRight);
    }

    // ---- 09 低不透明度 ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        Config c = g_cfg; c.cardOpacity = 90;
        RatingSnapshot r = BaseRating();
        RenderScenario("09_opacity_90", 2408, 1433, s, r, c, nullptr);
    }

    // ---- 10 卡组全部已消耗，无手牌 ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        for (int i = 0; i < 20; ++i) { s.left.deck[i] = (unsigned short)(100 + i); s.left.deckState[i] = 3; }
        for (int i = 0; i < 20; ++i) { s.right.deck[i] = (unsigned short)(i); s.right.deckState[i] = 3; }
        RatingSnapshot r = BaseRating();
        RenderScenario("10_deck_all_used", 2408, 1433, s, r, g_cfg, nullptr);
    }

    // ---- 11 超长名字（应缩小 + 截断为 …）----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"一二三四五六七八九十一二三四五六七八九十");
        SetName(s.right, L"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
        RatingSnapshot r = BaseRating();
        RenderScenario("11_very_long_names", 2408, 1433, s, r, g_cfg, nullptr);
    }

    // ---- 12 最多 8 张手牌全高亮 + 其余牌库 ----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        for (int i = 0; i < 20; ++i) { s.left.deck[i] = 102; }
        for (int i = 0; i < 8; ++i) s.left.deckState[i] = 2;
        for (int i = 8; i < 20; ++i) s.left.deckState[i] = 1;
        RatingSnapshot r = BaseRating();
        RenderScenario("12_eight_hand_cards", 2408, 1433, s, r, g_cfg, nullptr);
    }

    // ---- 13 全屏拉伸（客户区 2560x1600、后缓冲仍 1672x995：DWM 拉伸；content=(139,0,1532,995)、fx=0.653）----
    {
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        RatingSnapshot r = BaseRating();
        RECT content = { 139, 0, 1532, 995 };
        RenderStats st;
        RenderScenario("13_fullscreen_stretched", 1672, 995, s, r, g_cfg, &st, &content, 0.653f);
        printf("  expect 13: both sides drawn, nonBlack L=%d R=%d > 0\n", st.nonBlackLeft, st.nonBlackRight);
    }

    // ---- 性能基准：CardRenderer_Draw 每帧 CPU 开销 ----
    {
        auto bench = [](const char* label, const MatchSnapshot& s, const RatingSnapshot& r) {
            RECT content = ComputeContent(2408, 1433);
            g_dev->SetRenderTarget(0, nullptr); // 用后缓冲
            IDirect3DSurface9* back = nullptr;
            g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
            if (!back) return;
            g_dev->SetRenderTarget(0, back);
            for (int i = 0; i < 10; ++i) {
                g_dev->BeginScene();
                CardRenderer_Draw(g_dev, 2408, 1433, content, 1.0f, s, r, g_cfg);
                g_dev->EndScene();
            }
            LARGE_INTEGER f, t0, t1;
            QueryPerformanceFrequency(&f);
            const int N = 120;
            QueryPerformanceCounter(&t0);
            for (int i = 0; i < N; ++i) {
                g_dev->BeginScene();
                CardRenderer_Draw(g_dev, 2408, 1433, content, 1.0f, s, r, g_cfg);
                g_dev->EndScene();
            }
            QueryPerformanceCounter(&t1);
            printf("  [bench] %s: %.3f ms/frame (CPU, %.1f fps budget 16.7ms)\n", label,
                   (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart / N, 1000.0 / ((double)(t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart / N));
            g_dev->SetRenderTarget(0, nullptr);
            back->Release();
        };
        MatchSnapshot s = BaseSnapshot();
        SetName(s.left, L"uuz"); SetName(s.right, L"liu");
        s.left.slotLevel[0] = 2; s.left.slotLevel[1] = 1; s.left.slotLevel[3] = 3;
        s.right.slotLevel[0] = 1; s.right.slotLevel[1] = 2; s.right.slotLevel[2] = 3; s.right.slotLevel[3] = 4; s.right.slotLevel[4] = 1;
        for (int i = 0; i < 20; ++i) { s.left.deck[i] = (unsigned short)(102 + i % 4); s.left.deckState[i] = (i < 5) ? 2 : (i < 19 ? 1 : 3); }
        for (int i = 0; i < 20; ++i) { s.right.deck[i] = (unsigned short)(i); s.right.deckState[i] = (i < 3) ? 2 : (i < 15 ? 1 : 3); }
        RatingSnapshot r = BaseRating();
        bench("default(2408x1433)", s, r);

        MatchSnapshot sl = BaseSnapshot();
        SetName(sl.left, L"一二三四五六七八九十一二三四五六七八九十");
        SetName(sl.right, L"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
        bench("very-long-names", sl, r);
    }

    Gdiplus::GdiplusShutdown(token);
    if (g_dev) g_dev->Release();
    if (g_d3d) g_d3d->Release();
    printf("done\n");
    return 0;
}