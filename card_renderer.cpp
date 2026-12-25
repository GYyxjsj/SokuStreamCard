#include "card_renderer.h"
#include "config.h"

#include <objbase.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <algorithm>
#include <math.h>

#pragma comment(lib, "gdiplus.lib")

namespace {

struct Vtx {
    float x, y, z, rhw;
    DWORD color;
    float u, v;
};
const DWORD kFvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

struct TexEntry {
    std::wstring text;
    int px;
    int weight;
    int w;
    int h;
    IDirect3DTexture9* tex;
    ULONGLONG lastUse;
    unsigned __int64 hash;
};

static std::vector<TexEntry> s_cache;

struct ImgEntry {
    std::wstring path;
    IDirect3DTexture9* tex;
    int w;
    int h;
    ULONGLONG lastUse;
    unsigned __int64 hash;
};
static std::vector<ImgEntry> s_portraits; // 大图：当前角色立绘，最多保留 4 张
static std::vector<ImgEntry> s_icons;     // 小图：技能卡缩略图，最多保留 64 张

// ---- 批处理绘制（性能）：把同一纹理/采样状态的连续四边形合并成一次 DrawPrimitiveUP ----
static Vtx s_batchVb[6 * 1024];
static int s_batchCount = 0;
static IDirect3DDevice9* s_batchDev = nullptr;
static IDirect3DTexture9* s_batchTex = reinterpret_cast<IDirect3DTexture9*>(1); // 哨兵：强制首帧 SetTexture
static bool s_batchPoint = false;

static void BatchFlush() {
    if (s_batchCount > 0 && s_batchDev) {
        s_batchDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, s_batchCount / 3, s_batchVb, sizeof(Vtx));
        s_batchCount = 0;
    }
}

static void BatchBegin(IDirect3DDevice9* dev) {
    s_batchDev = dev;
    s_batchCount = 0;
    s_batchTex = reinterpret_cast<IDirect3DTexture9*>(1);
    s_batchPoint = false; // StateGuard 建立时已把 MIN/MAG 设为 LINEAR
}

static void BatchApplyState(IDirect3DTexture9* tex, bool point) {
    if (s_batchTex != tex) {
        s_batchDev->SetTexture(0, tex);
        s_batchTex = tex;
    }
    if (s_batchPoint != point) {
        const D3DTEXTUREFILTERTYPE f = point ? D3DTEXF_POINT : D3DTEXF_LINEAR;
        s_batchDev->SetSamplerState(0, D3DSAMP_MINFILTER, f);
        s_batchDev->SetSamplerState(0, D3DSAMP_MAGFILTER, f);
        s_batchPoint = point;
    }
}

static void BatchAppendQuad(float x, float y, float w, float h, DWORD colorTop, DWORD colorBottom,
                            IDirect3DTexture9* tex, float u0, float v0, float u1, float v1, bool point) {
    if (!s_batchDev) return;
    if (s_batchTex != tex || s_batchPoint != point ||
        s_batchCount + 6 > (int)(sizeof(s_batchVb) / sizeof(s_batchVb[0]))) {
        BatchFlush();
        BatchApplyState(tex, point);
    }
    const float x0 = x - 0.5f, y0 = y - 0.5f, x1 = x + w - 0.5f, y1 = y + h - 0.5f;
    Vtx* v = s_batchVb + s_batchCount;
    v[0] = { x0, y0, 0.0f, 1.0f, colorTop,    u0, v0 };
    v[1] = { x1, y0, 0.0f, 1.0f, colorTop,    u1, v0 };
    v[2] = { x1, y1, 0.0f, 1.0f, colorBottom, u1, v1 };
    v[3] = { x0, y0, 0.0f, 1.0f, colorTop,    u0, v0 };
    v[4] = { x1, y1, 0.0f, 1.0f, colorBottom, u1, v1 };
    v[5] = { x0, y1, 0.0f, 1.0f, colorBottom, u0, v1 };
    s_batchCount += 6;
}

static void BatchQuadUV(float x, float y, float w, float h, DWORD color, IDirect3DTexture9* tex,
                        float u0, float v0, float u1, float v1, bool point) {
    BatchAppendQuad(x, y, w, h, color, color, tex, u0, v0, u1, v1, point);
}

// 测量用 DC 与字体缓存（避免每帧反复 CreateCompatibleDC / CreateFontW / DeleteObject）
static HDC s_measDC = nullptr;
struct FontEntry { int px; int weight; HFONT font; };
static std::vector<FontEntry> s_fonts;

static void ReleaseMeasureResources() {
    for (auto& f : s_fonts) {
        if (f.font) ::DeleteObject(f.font);
    }
    s_fonts.clear();
    if (s_measDC) { ::DeleteDC(s_measDC); s_measDC = nullptr; }
}

// 标题名字布局记忆化：名字/可用宽度不变时跳过每帧的字号收缩循环与 GDI 测量
struct HeaderLayout {
    std::wstring source;
    int pxStart;
    int pxMin;
    int maxTextW;
    int px;
    std::wstring text;
    bool valid;
};
static HeaderLayout s_headerMemo[2] = { {L"", 0, 0, 0, 0, L"", false}, {L"", 0, 0, 0, 0, L"", false} };

static void DestroyCache() {
    for (auto& e : s_cache) {
        if (e.tex) e.tex->Release();
    }
    s_cache.clear();
    for (auto& e : s_portraits) {
        if (e.tex) e.tex->Release();
    }
    s_portraits.clear();
    for (auto& e : s_icons) {
        if (e.tex) e.tex->Release();
    }
    s_icons.clear();
    ReleaseMeasureResources();
    for (int i = 0; i < 2; ++i) s_headerMemo[i].valid = false;
}

static void DrawQuadUV(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD color,
                       IDirect3DTexture9* tex, float u0, float v0, float u1, float v1) {
    (void)dev;
    BatchQuadUV(x, y, w, h, color, tex, u0, v0, u1, v1, false);
}

static void DrawQuad(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD color,
                     IDirect3DTexture9* tex = nullptr) {
    DrawQuadUV(dev, x, y, w, h, color, tex, 0.0f, 0.0f, 1.0f, 1.0f);
}

static void DrawGradientQuad(IDirect3DDevice9* dev, float x, float y, float w, float h,
                             DWORD colorTop, DWORD colorBottom) {
    (void)dev;
    BatchAppendQuad(x, y, w, h, colorTop, colorBottom, nullptr, 0.0f, 0.0f, 0.0f, 0.0f, false);
}

static HFONT MakeFont(int px, int weight) {
    return ::CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                         DEFAULT_PITCH | FF_DONTCARE, g_cfg.faceName);
}

static HFONT GetCachedFont(int px, int weight) {
    for (auto& f : s_fonts) {
        if (f.px == px && f.weight == weight) return f.font;
    }
    HFONT h = MakeFont(px, weight);
    if (h) s_fonts.push_back({px, weight, h});
    return h;
}

static int MeasureTextW(const wchar_t* text, int px, int weight) {
    if (!text || !text[0]) return 0;
    if (!s_measDC) s_measDC = ::CreateCompatibleDC(nullptr);
    if (!s_measDC) return 0;
    HFONT font = GetCachedFont(px, weight);
    if (!font) return 0;
    HGDIOBJ old = ::SelectObject(s_measDC, font);
    SIZE sz = {0, 0};
    ::GetTextExtentPoint32W(s_measDC, text, (int)wcslen(text), &sz);
    ::SelectObject(s_measDC, old);
    return sz.cx;
}

static std::wstring TruncateToWidth(std::wstring s, int px, int weight, int maxW) {
    if (maxW <= 0) return L"";
    if (MeasureTextW(s.c_str(), px, weight) <= maxW) return s;
    const wchar_t ell = L'…';
    while (s.size() > 1) {
        s.pop_back();
        std::wstring t = s + ell;
        if (MeasureTextW(t.c_str(), px, weight) <= maxW) return t;
    }
    return L"…";
}

static IDirect3DTexture9* CreateTextTexture(IDirect3DDevice9* dev, const std::wstring& text,
                                            int px, int weight, int* outW, int* outH) {
    *outW = 0;
    *outH = 0;
    if (text.empty() || px <= 0) return nullptr;

    HDC hdc = ::CreateCompatibleDC(nullptr);
    if (!hdc) return nullptr;
    HFONT font = MakeFont(px, weight);
    HGDIOBJ oldFont = ::SelectObject(hdc, font);

    SIZE sz = {0, 0};
    ::GetTextExtentPoint32W(hdc, text.c_str(), (int)text.size(), &sz);
    int w = sz.cx + 4;
    int h = (std::max)(px + 4, (int)sz.cy + 4);
    if (w < 2) w = 2;
    if (w > 4096) w = 4096;

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hbm = ::CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    IDirect3DTexture9* tex = nullptr;
    if (hbm && bits) {
        HGDIOBJ oldBmp = ::SelectObject(hdc, hbm);
        memset(bits, 0, (size_t)w * h * 4);
        ::SetBkMode(hdc, TRANSPARENT);
        ::SetTextColor(hdc, RGB(255, 255, 255));
        ::SetTextAlign(hdc, TA_TOP | TA_LEFT);
        ::TextOutW(hdc, 2, 2, text.c_str(), (int)text.size());
        ::GdiFlush();

        // GDI 白字黑底 -> 白色 + 由亮度得到的 alpha
        unsigned char* p = (unsigned char*)bits;
        for (int i = 0; i < w * h; ++i) {
            unsigned char b = p[i * 4 + 0];
            unsigned char g = p[i * 4 + 1];
            unsigned char r = p[i * 4 + 2];
            unsigned char a = (std::max)(r, (std::max)(g, b));
            p[i * 4 + 0] = 255;
            p[i * 4 + 1] = 255;
            p[i * 4 + 2] = 255;
            p[i * 4 + 3] = a;
        }

        if (SUCCEEDED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr))) {
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
                for (int y = 0; y < h; ++y) {
                    memcpy((unsigned char*)lr.pBits + y * lr.Pitch, p + (size_t)y * w * 4, (size_t)w * 4);
                }
                tex->UnlockRect(0);
                *outW = w;
                *outH = h;
            } else {
                tex->Release();
                tex = nullptr;
            }
        }
        ::SelectObject(hdc, oldBmp);
    }
    if (hbm) ::DeleteObject(hbm);
    ::SelectObject(hdc, oldFont);
    ::DeleteObject(font);
    ::DeleteDC(hdc);
    return tex;
}

struct TexDraw {
    IDirect3DTexture9* tex;
    int w, h;
};

static unsigned __int64 HashTextKey(const wchar_t* text, int px, int weight) {
    unsigned __int64 h = 1469598103934665603ull;
    if (text) {
        for (const wchar_t* p = text; *p; ++p) {
            h ^= (unsigned __int64)(*p);
            h *= 1099511628211ull;
        }
    }
    h ^= (unsigned __int64)((unsigned)px * 131u + (unsigned)weight);
    h *= 1099511628211ull;
    return h;
}

static unsigned __int64 HashPath(const wchar_t* path) {
    unsigned __int64 h = 1469598103934665603ull;
    if (path) {
        for (const wchar_t* p = path; *p; ++p) {
            h ^= (unsigned __int64)(*p);
            h *= 1099511628211ull;
        }
    }
    return h;
}

static TexDraw GetText(IDirect3DDevice9* dev, const std::wstring& text, int px, int weight) {
    TexDraw out = { nullptr, 0, 0 };
    if (text.empty() || px <= 0) return out;
    ULONGLONG now = ::GetTickCount64();
    const unsigned __int64 tHash = HashTextKey(text.c_str(), px, weight);
    for (auto& e : s_cache) {
        if (e.hash == tHash && e.px == px && e.weight == weight && e.text == text && e.tex) {
            e.lastUse = now;
            out.tex = e.tex;
            out.w = e.w;
            out.h = e.h;
            return out;
        }
    }
    int w = 0, h = 0;
    IDirect3DTexture9* tex = CreateTextTexture(dev, text, px, weight, &w, &h);
    if (!tex) return out;
    if (s_cache.size() >= 160) {
        // 简单的 LRU 淘汰
        auto it = std::min_element(s_cache.begin(), s_cache.end(),
                                   [](const TexEntry& a, const TexEntry& b) { return a.lastUse < b.lastUse; });
        if (it != s_cache.end() && it->tex) {
            it->tex->Release();
            s_cache.erase(it);
        }
    }
    TexEntry e;
    e.text = text;
    e.px = px;
    e.weight = weight;
    e.w = w;
    e.h = h;
    e.tex = tex;
    e.lastUse = now;
    e.hash = tHash;
    s_cache.push_back(e);
    out.tex = tex;
    out.w = w;
    out.h = h;
    return out;
}

static void DrawTextTex(IDirect3DDevice9* dev, const TexDraw& td, float x, float y, DWORD color) {
    (void)dev;
    if (!td.tex) return;
    // 文本纹理按 1:1 像素绘制：取整位置 + 点采样，避免半像素/线性采样造成重影和糊边
    BatchQuadUV(floorf(x + 0.5f), floorf(y + 0.5f), (float)td.w, (float)td.h, color, td.tex,
                0.0f, 0.0f, 1.0f, 1.0f, true);
}

static float DrawTextLine(IDirect3DDevice9* dev, const std::wstring& text, float x, float y,
                          int px, int weight, DWORD color) {
    TexDraw td = GetText(dev, text, px, weight);
    if (!td.tex) return 0.0f;
    DrawTextTex(dev, td, x, y, color);
    return (float)td.w;
}

// ---------------------------------------------------------------------------
// PNG 资源（角色立绘 / 技能卡缩略图）：GDI+ 解码 -> D3D9 纹理
// 资源取自 SokuStreaming 的 static/img（随模组放在 assets/ 下）
// ---------------------------------------------------------------------------
static bool s_gdipStarted = false;
static ULONG_PTR s_gdipToken = 0;

static void EnsureGdiPlus() {
    if (s_gdipStarted) return;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&s_gdipToken, &input, nullptr) == Gdiplus::Ok) {
        s_gdipStarted = true;
    }
}

static IDirect3DTexture9* LoadPngTexture(IDirect3DDevice9* dev, const std::wstring& path, int* outW, int* outH) {
    *outW = 0;
    *outH = 0;
    if (path.empty()) return nullptr;
    if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
    EnsureGdiPlus();
    if (!s_gdipStarted) return nullptr;

    Gdiplus::Bitmap* src = Gdiplus::Bitmap::FromFile(path.c_str(), FALSE);
    if (!src) return nullptr;
    if (src->GetLastStatus() != Gdiplus::Ok) {
        delete src;
        return nullptr;
    }
    const UINT w = src->GetWidth();
    const UINT h = src->GetHeight();
    if (w == 0 || h == 0 || w > 4096 || h > 4096) {
        delete src;
        return nullptr;
    }

    Gdiplus::Bitmap* argb = src->Clone(0, 0, (INT)w, (INT)h, PixelFormat32bppARGB);
    if (!argb || argb->GetLastStatus() != Gdiplus::Ok) {
        delete argb;
        argb = new Gdiplus::Bitmap(w, h, PixelFormat32bppARGB);
        if (argb->GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::Graphics g(argb);
            g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            g.DrawImage(src, 0, 0, (INT)w, (INT)h);
        }
    }
    delete src;
    if (!argb || argb->GetLastStatus() != Gdiplus::Ok) {
        delete argb;
        return nullptr;
    }

    Gdiplus::Rect rect(0, 0, (INT)w, (INT)h);
    Gdiplus::BitmapData bd;
    memset(&bd, 0, sizeof(bd));
    IDirect3DTexture9* tex = nullptr;
    if (argb->LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        if (SUCCEEDED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) && tex) {
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
                const int stride = bd.Stride;
                const int absStride = stride >= 0 ? stride : -stride;
                for (UINT y = 0; y < h; ++y) {
                    const BYTE* srow;
                    if (stride >= 0) srow = reinterpret_cast<const BYTE*>(bd.Scan0) + (size_t)y * stride;
                    else srow = reinterpret_cast<const BYTE*>(bd.Scan0) + (size_t)(h - 1 - y) * absStride;
                    memcpy(reinterpret_cast<BYTE*>(lr.pBits) + (size_t)y * lr.Pitch, srow, (size_t)w * 4);
                }
                tex->UnlockRect(0);
                *outW = (int)w;
                *outH = (int)h;
            } else {
                tex->Release();
                tex = nullptr;
            }
        }
        argb->UnlockBits(&bd);
    }
    delete argb;
    return tex;
}

static IDirect3DTexture9* GetCachedImage(IDirect3DDevice9* dev, const wchar_t* path,
                                         int* outW, int* outH,
                                         std::vector<ImgEntry>& cache, size_t maxEntries) {
    *outW = 0;
    *outH = 0;
    if (!dev || !path || !path[0]) return nullptr;
    const ULONGLONG now = ::GetTickCount64();
    const unsigned __int64 pHash = HashPath(path);
    for (auto& e : cache) {
        if (e.hash == pHash && e.path == path && e.tex) {
            e.lastUse = now;
            *outW = e.w;
            *outH = e.h;
            return e.tex;
        }
    }
    int w = 0, h = 0;
    IDirect3DTexture9* tex = LoadPngTexture(dev, path, &w, &h);
    if (!tex) return nullptr;
    if (cache.size() >= maxEntries) {
        auto it = std::min_element(cache.begin(), cache.end(),
                                   [](const ImgEntry& a, const ImgEntry& b) { return a.lastUse < b.lastUse; });
        if (it != cache.end()) {
            if (it->tex) it->tex->Release();
            cache.erase(it);
        }
    }
    ImgEntry e;
    e.path = path;
    e.tex = tex;
    e.w = w;
    e.h = h;
    e.lastUse = now;
    e.hash = pHash;
    cache.push_back(e);
    *outW = w;
    *outH = h;
    return tex;
}

static IDirect3DTexture9* GetPortrait(IDirect3DDevice9* dev, const CharInfo* ci, int* outW, int* outH) {
    *outW = 0;
    *outH = 0;
    const wchar_t* dir = Config_GetDirW();
    if (!ci || !ci->assetName || !dir || !dir[0]) return nullptr;
    wchar_t path[MAX_PATH];
    swprintf_s(path, L"%s\\assets\\characters\\%s.png", dir, ci->assetName);
    return GetCachedImage(dev, path, outW, outH, s_portraits, 4);
}

static IDirect3DTexture9* GetSkillCardIcon(IDirect3DDevice9* dev, const CharInfo* ci, int move, int variant,
                                           int* outW, int* outH) {
    *outW = 0;
    *outH = 0;
    const wchar_t* dir = Config_GetDirW();
    if (!ci || !ci->assetName || !ci->skillPrefix || move <= 0 || !dir || !dir[0]) return nullptr;
    if (variant < 1 || variant > 3) variant = 1;
    wchar_t path[MAX_PATH];
    swprintf_s(path, L"%s\\assets\\cards\\%s\\%s%d%s%d.png",
               dir, ci->assetName, ci->skillPrefix, move, L"bc", variant);
    return GetCachedImage(dev, path, outW, outH, s_icons, 128);
}

// 与 SokuStreaming updateOverlay.js 的 getCardImage(charId, cardId) 相同规则
static IDirect3DTexture9* GetDeckCardIcon(IDirect3DDevice9* dev, const CharInfo* ci, unsigned short cardId,
                                          int* outW, int* outH) {
    *outW = 0;
    *outH = 0;
    const wchar_t* dir = Config_GetDirW();
    if (!dir || !dir[0]) return nullptr;
    wchar_t path[MAX_PATH];
    path[0] = 0;
    if (cardId < 100) {
        swprintf_s(path, L"%s\\assets\\cards\\system\\Soku_common_card%03u.png", dir, (unsigned)cardId);
    } else if (ci && ci->assetName && ci->skillPrefix) {
        if (cardId < 200) {
            int idx = (int)cardId - 100;
            int len = (ci->moveCount == 5) ? 5 : 4;
            int skill = ci->moves[idx % len];
            int lvl = idx / len + 1;
            swprintf_s(path, L"%s\\assets\\cards\\%s\\%s%d%s%d.png",
                       dir, ci->assetName, ci->skillPrefix, skill, L"bc", lvl);
        } else {
            int sc = (int)cardId - 200;
            swprintf_s(path, L"%s\\assets\\cards\\%s\\%s%s%02d.png",
                       dir, ci->assetName, ci->skillPrefix, L"sc", sc);
        }
    }
    if (!path[0]) return nullptr;
    return GetCachedImage(dev, path, outW, outH, s_icons, 128);
}

// 保存/恢复我们用到的 D3D9 状态，避免污染游戏渲染
struct StateGuard {
    IDirect3DDevice9* dev;
    struct RS { D3DRENDERSTATETYPE s; DWORD v; } rs[16];
    int rsCount;
    struct TS { DWORD stage; D3DTEXTURESTAGESTATETYPE s; DWORD v; } ts[8];
    int tsCount;
    struct SS { DWORD sampler; D3DSAMPLERSTATETYPE s; DWORD v; } ss[6];
    int ssCount;
    IDirect3DBaseTexture9* tex0;
    IDirect3DVertexShader9* vs;
    IDirect3DPixelShader9* ps;
    DWORD fvf;
    D3DVIEWPORT9 vp;
    DWORD colorWrite;

    explicit StateGuard(IDirect3DDevice9* d) : dev(d), rsCount(0), tsCount(0), ssCount(0), tex0(nullptr), vs(nullptr), ps(nullptr), fvf(0), colorWrite(0) {
        memset(&vp, 0, sizeof(vp));
        const D3DRENDERSTATETYPE states[] = {
            D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_ZENABLE,
            D3DRS_ZWRITEENABLE, D3DRS_CULLMODE, D3DRS_LIGHTING, D3DRS_SCISSORTESTENABLE,
            D3DRS_ALPHATESTENABLE, D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_CLIPPING,
            D3DRS_SRGBWRITEENABLE, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_BLENDOP,
        };
        for (D3DRENDERSTATETYPE s : states) {
            if (rsCount >= (int)(sizeof(rs) / sizeof(rs[0]))) break;
            DWORD v = 0;
            if (SUCCEEDED(dev->GetRenderState(s, &v))) {
                rs[rsCount].s = s;
                rs[rsCount].v = v;
                ++rsCount;
            }
        }
        const D3DTEXTURESTAGESTATETYPE tstates[] = {
            D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2,
            D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1, D3DTSS_ALPHAARG2,
        };
        for (D3DTEXTURESTAGESTATETYPE s : tstates) {
            if (tsCount >= (int)(sizeof(ts) / sizeof(ts[0]))) break;
            DWORD v = 0;
            if (SUCCEEDED(dev->GetTextureStageState(0, s, &v))) {
                ts[tsCount].stage = 0;
                ts[tsCount].s = s;
                ts[tsCount].v = v;
                ++tsCount;
            }
        }
        const D3DSAMPLERSTATETYPE sstates[] = {
            D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV,
            D3DSAMP_SRGBTEXTURE,
        };
        for (D3DSAMPLERSTATETYPE s : sstates) {
            if (ssCount >= (int)(sizeof(ss) / sizeof(ss[0]))) break;
            DWORD v = 0;
            if (SUCCEEDED(dev->GetSamplerState(0, s, &v))) {
                ss[ssCount].sampler = 0;
                ss[ssCount].s = s;
                ss[ssCount].v = v;
                ++ssCount;
            }
        }
        dev->GetTexture(0, &tex0);
        dev->GetVertexShader(&vs);
        dev->GetPixelShader(&ps);
        dev->GetFVF(&fvf);
        dev->GetViewport(&vp);
        dev->GetRenderState(D3DRS_COLORWRITEENABLE, &colorWrite);

        // 必杀卡/符卡过场可能临时启用 VS/PS；这里用固定管线 FVF 画卡片，必须清掉并恢复，
        // 否则固定管线绘制会被残留 shader 干扰。
        dev->SetVertexShader(nullptr);
        dev->SetPixelShader(nullptr);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        dev->SetRenderState(D3DRS_CLIPPING, FALSE);
        dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0F);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        dev->SetFVF(kFvf);
    }

    ~StateGuard() {
        for (int i = 0; i < rsCount; ++i) dev->SetRenderState(rs[i].s, rs[i].v);
        for (int i = 0; i < tsCount; ++i) dev->SetTextureStageState(ts[i].stage, ts[i].s, ts[i].v);
        for (int i = 0; i < ssCount; ++i) dev->SetSamplerState(ss[i].sampler, ss[i].s, ss[i].v);
        dev->SetTexture(0, tex0);
        if (tex0) tex0->Release();
        dev->SetFVF(fvf);
        dev->SetVertexShader(vs);
        if (vs) vs->Release();
        dev->SetPixelShader(ps);
        if (ps) ps->Release();
        dev->SetViewport(&vp);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
    }
};

static DWORD ColorWithAlpha(DWORD rgb, int a) {
    return D3DCOLOR_ARGB((DWORD)a, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

static DWORD MixRgb(DWORD a, DWORD b, float t) {
    int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
    int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
    int r = (int)(ar + (br - ar) * t + 0.5f);
    int g = (int)(ag + (bg - ag) * t + 0.5f);
    int bl = (int)(ab + (bb - ab) * t + 0.5f);
    return ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)bl;
}

static void DrawCardSide(IDirect3DDevice9* dev, const RECT& bar, const RECT& content, int fullH,
                         int sideIndex, const SideSnapshot& side, const RatingInfo& rating,
                         double winDelta, double loseDelta, bool predValid,
                         const MatchSnapshot& ms, const RatingSnapshot& rs, const Config& cfg) {
    const float barW = (float)(bar.right - bar.left);
    // 贴靠左右黑区边缘（无外边距），把可用宽度全部留给卡片
    const float margin = 0.0f;
    float cardW = barW - margin * 2.0f;
    // 比例适配：除了按高度缩放，还按卡片实际宽度限制字号/间距。
    // 左右黑区变窄（例如全屏侧栏 208～213）时，卡片内文字、必杀徽章等会一起等比缩小，不会挤爆或显得过大。
    const float baseU = ((float)fullH / 1080.0f) * cfg.fontScale;
    float u = baseU;
    const float widthU = (cardW / 180.0f) * cfg.fontScale;
    if (widthU < u) u = widthU;
    const float maxCardW = 420.0f * u;
    if (cardW > maxCardW) cardW = maxCardW;
    if (cardW < 100.0f * u) cardW = barW - margin * 2.0f;
    const float barCenter = (float)bar.left + barW * 0.5f;

    const float cardX = barCenter - cardW * 0.5f;
    // 卡片占满整条左右黑区（贴靠上下边），这样 4:3 后缓冲里为卡片让出的侧栏也能完整显示
    const float cardY = 0.0f;
    const float cardH = (float)fullH - margin * 2.0f;
    if (cardH < 200.0f) return;

    const float pad = (std::max)(4.0f, 4.0f * u);
    const float innerX = cardX + pad;
    const float innerW = cardW - pad * 2.0f;

    const CharInfo* ci = State_GetCharInfo(side.charId);
    const DWORD charColor = ci ? ci->color : 0x9AA0A6;
    const DWORD accent = (sideIndex == 0) ? D3DCOLOR_ARGB(255, 98, 190, 255)
                                          : D3DCOLOR_ARGB(255, 255, 150, 96);
    const DWORD textWhite = D3DCOLOR_ARGB(255, 242, 245, 250);
    const DWORD textDim = D3DCOLOR_ARGB(215, 155, 165, 180);
    const DWORD green = D3DCOLOR_ARGB(255, 112, 228, 135);
    const DWORD red = D3DCOLOR_ARGB(255, 255, 112, 112);
    const DWORD gold = D3DCOLOR_ARGB(255, 255, 214, 120);

    // 卡片底板：柔和纵向渐变，避免整块死黑
    DrawGradientQuad(dev, cardX, cardY, cardW, cardH,
                     ColorWithAlpha(MixRgb(charColor, 16, 0.88f), cfg.cardOpacity),
                     ColorWithAlpha(7, cfg.cardOpacity));

    // 顶部角色立绘区：不显示 P1/P2，不显示角色名；玩家名（机签名）单独放在卡片最上方的标题条里，不遮挡角色图
    const int namePxStart = (std::max)(12, (int)(22.0f * u + 0.5f));
    const int minNamePx = (std::max)(8, (int)(9.0f * u + 0.5f));
    std::wstring nameSource;
    // 卡片标题始终优先显示游戏内机签名（回放则用 rep 文件名里的 P1/P2 名）；
    // 接口返回的 displayName 只在本地名字为空时兜底，避免“垃圾桶”被站点名“饿晕小桶”替换掉。
    if (side.name[0]) {
        nameSource = side.name;
    } else if (rating.found && rating.displayName[0]) {
        wchar_t matched[160];
        CopyUtf8ToWide(rating.displayName, matched, _countof(matched));
        if (matched[0]) nameSource = matched;
    }
    if (nameSource.empty()) nameSource = L"(无名字)";
    // 名字过长时自动缩小字号，尽量把 8~9 个字的机签名完整放进标题条；结果按 (名字, 宽度, 字号范围) 记忆化，
    // 避免每帧重复做 GDI 文本测量（长名字/缩放时这一步原本每帧要测十几次）
    const int maxNameTexW = (std::max)(48, (int)(cardW - 2.0f * u));
    const int maxNameTextW = (std::max)(32, maxNameTexW - 4);
    HeaderLayout& hdr = s_headerMemo[sideIndex & 1];
    if (!hdr.valid || hdr.pxStart != namePxStart || hdr.pxMin != minNamePx ||
        hdr.maxTextW != maxNameTextW || hdr.source != nameSource) {
        int px = namePxStart;
        while (px > minNamePx && MeasureTextW(nameSource.c_str(), px, FW_BOLD) > maxNameTextW) {
            --px;
        }
        hdr.source = nameSource;
        hdr.pxStart = namePxStart;
        hdr.pxMin = minNamePx;
        hdr.maxTextW = maxNameTextW;
        hdr.px = px;
        // 缩到最小字号仍放不下才省略
        hdr.text = TruncateToWidth(nameSource, px, FW_BOLD, maxNameTextW);
        hdr.valid = true;
    }
    const int namePx = hdr.px;
    const std::wstring& nameText = hdr.text;
    TexDraw nameTex = GetText(dev, nameText, namePx, FW_BOLD);

    const float headerH = (nameTex.tex ? (float)nameTex.h : namePx * 1.35f) + 8.0f * u;

    // 先规划整张卡片的垂直预算：卡组固定 4×5 贴满宽度，必杀固定舒适的格子高度，
    // 剩下的高度全部留给上方立绘区——这样必杀与卡组之间不会出现大段空白。
    const int labelPx = (std::max)(7, (int)(11.0f * u + 0.5f));
    const int labelH = (int)(labelPx * 1.35f);
    const float labelBarW = (std::max)(2.0f, 2.2f * u);
    const int bigPx = (std::max)(12, (int)(30.0f * u + 0.5f));
    const int predPx = (std::max)(8, (int)(14.0f * u + 0.5f));
    const float predRowH = (std::max)(16.0f * u, predPx * 1.65f);
    std::wstring plannedRatingText;
    DWORD plannedRatingColor = textWhite;
    if (!cfg.ratingEnabled) {
        plannedRatingText = L"OFF";
        plannedRatingColor = textDim;
    } else if (rating.pending && !rating.found) {
        plannedRatingText = L"...";
        plannedRatingColor = textDim;
    } else if (!rating.found) {
        plannedRatingText = L"N/A";
        plannedRatingColor = textDim;
    } else {
        wchar_t buf[32];
        swprintf_s(buf, L"%.0f", rating.rating);
        plannedRatingText = buf;
    }
    TexDraw ratingProbe = GetText(dev, plannedRatingText, bigPx, FW_BOLD);
    const float ratingTextH = ratingProbe.tex ? (float)ratingProbe.h : bigPx * 1.2f;
    const int skillRows = (side.moveCount == 5) ? 5 : 4;
    const int skillGridRows = (skillRows + 1) / 2;
    const int skillPx = (std::max)(11, (int)(17.0f * u + 0.5f));
    const float skillColGap = 3.5f * u;
    const float skillCellW = (innerW - skillColGap) * 0.5f;
    const float skillRowH = (std::max)(44.0f * u, (std::min)(68.0f * u, skillCellW * 0.85f));
    const float deckDesiredCellW = cardW / 4.0f;
    const float deckDesiredCellH = deckDesiredCellW * 64.0f / 39.0f;
    const float deckGridH = deckDesiredCellH * 5.0f;
    const float skillBlockH = cfg.showSkillLevels ? (labelH + 3.0f * u + skillRowH * (float)skillGridRows) : 0.0f;
    float fixedBelow = 10.0f * u + (1.0f + 8.0f * u);
    if (cfg.showRating) {
        fixedBelow += (labelH + 3.0f * u);                    // RATING 小标题
        fixedBelow += ratingTextH + 2.5f * u;                 // 分数大字
        fixedBelow += 2.0f * (predRowH + 3.0f * u);           // WIN / LOSE 两行
        fixedBelow += 4.0f * u + (1.0f + 8.0f * u);           // 间距 + 分隔线
    }
    fixedBelow += skillBlockH + 10.0f * u + deckGridH;

    float topH = cardH - fixedBelow;
    if (topH < headerH + 56.0f * u) topH = headerH + 56.0f * u;
    const float topY = cardY;
    const float portraitY = cardY + headerH;
    const float portraitH = (std::max)(topH - headerH, 1.0f);
    {
        const float innerLeft = cardX + 1.0f;
        const float innerTopW = cardW - 2.0f;

        // 标题条：玩家名（机签名）居中显示在独立区域，不覆盖立绘；无阴影，避免看起来像残影
        int headerAlpha = (int)(240.0f * ((float)cfg.cardOpacity / 255.0f));
        if (headerAlpha < 100) headerAlpha = 100;
        if (headerAlpha > 255) headerAlpha = 255;
        DrawGradientQuad(dev, cardX, cardY, cardW, headerH,
                         ColorWithAlpha(MixRgb(charColor, 255, 0.22f), headerAlpha),
                         ColorWithAlpha(MixRgb(charColor, 8, 0.70f), headerAlpha));
        const float accentH = (std::max)(1.5f, 2.0f * u);
        DrawQuad(dev, cardX, cardY + headerH - accentH, cardW, accentH, ColorWithAlpha(charColor, 235));
        if (nameTex.tex) {
            float tx = cardX + (cardW - nameTex.w) * 0.5f;
            float ty = cardY + (headerH - nameTex.h) * 0.5f;
            DrawTextTex(dev, nameTex, tx, ty, textWhite);
        }

        // 立绘区：平滑主题渐变只作为透明立绘的背景，不叠加任何遮罩
        DrawGradientQuad(dev, innerLeft, portraitY, innerTopW, portraitH,
                         ColorWithAlpha(MixRgb(charColor, 255, 0.34f), 210),
                         ColorWithAlpha(MixRgb(charColor, 8, 0.78f), 238));

        int pw = 0, ph = 0;
        IDirect3DTexture9* portrait = GetPortrait(dev, ci, &pw, &ph);
        if (portrait && pw > 0 && ph > 0) {
            // cover 裁剪：按高度铺满、水平居中；右卡水平镜像，与 SokuStreaming 的 .rightChr 一致
            const float imgAspect = (float)pw / (float)ph;
            const float dstAspect = innerTopW / portraitH;
            float u0 = 0.0f, u1 = 1.0f, v0 = 0.0f, v1 = 1.0f;
            if (imgAspect > dstAspect) {
                const float vis = dstAspect / imgAspect;
                u0 = 0.5f - vis * 0.5f;
                u1 = 0.5f + vis * 0.5f;
            } else {
                const float vis = imgAspect / dstAspect;
                v0 = 0.5f - vis * 0.5f;
                v1 = 0.5f + vis * 0.5f;
            }
            if (sideIndex == 1) std::swap(u0, u1);
            DrawQuadUV(dev, innerLeft, portraitY, innerTopW, portraitH,
                       D3DCOLOR_ARGB(255, 255, 255, 255), portrait, u0, v0, u1, v1);
        }
    }

    float y = topY + topH + 10.0f * u;
    auto divider = [&]() {
        DrawQuad(dev, innerX, y, innerW, (std::max)(1.0f, 1.0f * u), D3DCOLOR_ARGB(70, 120, 130, 150));
        y += 1.0f + 8.0f * u;
    };
    divider();

    auto drawSectionLabel = [&](const std::wstring& text, DWORD color) {
        DrawQuad(dev, innerX, y + 1.0f * u, labelBarW, (std::max)(4.0f, (float)labelH - 2.0f * u),
                 ColorWithAlpha(color & 0xFFFFFF, 255));
        TexDraw tl = GetText(dev, text, labelPx, FW_BOLD);
        if (tl.tex) {
            DrawTextTex(dev, tl, innerX + labelBarW + 4.5f * u, y, color);
        }
        y += labelH + 3.0f * u;
    };

    if (cfg.showRating) {
        // 等级分
        drawSectionLabel(L"RATING", textDim);

        const std::wstring& ratingText = plannedRatingText;
        const DWORD ratingColor = plannedRatingColor;
        TexDraw tr = GetText(dev, ratingText, bigPx, FW_BOLD);
        if (tr.tex) {
            DrawTextTex(dev, tr, innerX, y, ratingColor);
            y += (float)tr.h + 2.5f * u;
        } else {
            y += bigPx * 1.2f;
        }

        // 胜负预测分差（绿/红渐变条）
        const float rowH = predRowH;
        std::wstring wText, lText;
        DWORD wColor = green, lColor = red;
        if (predValid && cfg.ratingEnabled) {
            wchar_t wb[48], lb[48];
            swprintf_s(wb, L"+%.1f", winDelta);
            swprintf_s(lb, L"-%.1f", loseDelta);
            wText = wb; lText = lb;
        } else {
            wText = L"0"; lText = L"0";
            wColor = textDim; lColor = textDim;
        }
        const TexDraw winLabelTex = GetText(dev, L"WIN", predPx, FW_BOLD);
        const TexDraw loseLabelTex = GetText(dev, L"LOSE", predPx, FW_BOLD);
        const float valueX = innerX + 6.5f * u + (float)(std::max)(winLabelTex.w, loseLabelTex.w) + 6.0f * u;
        auto drawPredRow = [&](const std::wstring& label, const std::wstring& value, DWORD color, DWORD barTop, DWORD barBottom) {
            DrawGradientQuad(dev, innerX, y, innerW, rowH, barTop, barBottom);
            DrawQuad(dev, innerX, y, (std::max)(2.0f, 2.2f * u), rowH, ColorWithAlpha(color & 0xFFFFFF, 235));
            TexDraw tl = GetText(dev, label, predPx, FW_BOLD);
            TexDraw tv = GetText(dev, value, predPx, FW_BOLD);
            if (tl.tex) DrawTextTex(dev, tl, innerX + 6.5f * u, y + (rowH - tl.h) * 0.5f, color);
            if (tv.tex) DrawTextTex(dev, tv, valueX, y + (rowH - tv.h) * 0.5f, color);
            y += rowH + 3.0f * u;
        };
        drawPredRow(L"WIN", wText, wColor, D3DCOLOR_ARGB(58, 40, 150, 70), D3DCOLOR_ARGB(18, 40, 150, 70));
        drawPredRow(L"LOSE", lText, lColor, D3DCOLOR_ARGB(58, 170, 50, 50), D3DCOLOR_ARGB(18, 170, 50, 50));
        y += 4.0f * u;
        divider();
    }

    const float bottomLimit = cardY + cardH;
    // 底部 20 张卡组：5 行 × 4 列、卡与卡之间无间隙、贴满卡片宽度
    const float deckCellH = deckDesiredCellH;
    const float deckCellW = deckDesiredCellW;
    const float deckGridW = deckCellW * 4.0f;
    const float deckX = cardX + (cardW - deckGridW) * 0.5f;
    const float deckTop = bottomLimit - deckGridH;
    const float skillsBottom = deckTop - 8.0f * u;

if (cfg.showSkillLevels) {
        drawSectionLabel(L"必杀等级", D3DCOLOR_ARGB(255, 255, 224, 130));
        const float colGap = skillColGap;
        const float cellW = skillCellW;
        const float rowH = skillRowH;
        const DWORD lvEmpty = D3DCOLOR_ARGB(190, 165, 176, 192);
        auto LevelColor = [](int lv, bool bright) -> DWORD {
            switch (lv) {
            case 1: return bright ? D3DCOLOR_ARGB(255, 125, 255, 145) : D3DCOLOR_ARGB(255, 70, 210, 95);   // 绿
            case 2: return bright ? D3DCOLOR_ARGB(255, 115, 175, 255) : D3DCOLOR_ARGB(255, 55, 105, 225);  // 深蓝
            case 3: return bright ? D3DCOLOR_ARGB(255, 255, 200, 95) : D3DCOLOR_ARGB(255, 245, 150, 40);   // 橘黄
            case 4: return bright ? D3DCOLOR_ARGB(255, 255, 115, 115) : D3DCOLOR_ARGB(255, 230, 45, 45);   // 大红
            default: return bright ? D3DCOLOR_ARGB(190, 165, 176, 192) : D3DCOLOR_ARGB(160, 95, 105, 120);
            }
        };
        for (int j = 0; j < skillRows; ++j) {
            const int colIdx = j & 1;
            const int rowIdx = j >> 1;
            const float cy = y + rowIdx * rowH;
            if (cy + rowH > skillsBottom + 0.5f) break;
            const float cx = innerX + colIdx * (cellW + colGap);
            const int move = (ci && j < ci->moveCount) ? ci->moves[j] : 0;
            const int lv = (j < 5) ? side.slotLevel[j] : -1;
            const DWORD lvMain = LevelColor(lv, false);
            const DWORD lvBright = LevelColor(lv, true);

            // 每个必杀格子：淡底；已升级按等级用对应颜色（绿/深蓝/橘黄/大红）
            if (lv > 0) {
                DrawQuad(dev, cx, cy + 1.0f * u, cellW, (std::max)(4.0f, rowH - 2.0f * u),
                         ColorWithAlpha(lvMain & 0x00FFFFFF, 38));
                DrawQuad(dev, cx, cy + 1.0f * u, (std::max)(3.0f, 3.0f * u),
                         (std::max)(4.0f, rowH - 2.0f * u), lvMain);
            } else {
                DrawQuad(dev, cx, cy + 1.0f * u, cellW, (std::max)(4.0f, rowH - 2.0f * u),
                         D3DCOLOR_ARGB(22, 255, 255, 255));
            }

            int cwImg = 0, chImg = 0;
            int skillVar = (j < 5 && side.skillVariant[j] >= 1 && side.skillVariant[j] <= 3) ? side.skillVariant[j] : 1;
            IDirect3DTexture9* cardTex = GetSkillCardIcon(dev, ci, move, skillVar, &cwImg, &chImg);
            if (cardTex && cwImg > 0 && chImg > 0) {
                float th = rowH - 5.0f * u;
                if (th < 12.0f) th = rowH;
                float tw = th * (float)cwImg / (float)chImg;
                const float maxTw = cellW * 0.58f;
                if (tw > maxTw) {
                    tw = maxTw;
                    th = tw * (float)chImg / (float)cwImg;
                }
                const float iconX = cx + 2.5f * u;
                const float iconY = cy + (rowH - th) * 0.5f;
                DrawQuad(dev, iconX - 1.5f * u, iconY - 1.5f * u, tw + 3.0f * u, th + 3.0f * u,
                         D3DCOLOR_ARGB(150, 4, 6, 10));
                DrawQuadUV(dev, iconX, iconY, tw, th,
                           D3DCOLOR_ARGB(255, 255, 255, 255), cardTex, 0.0f, 0.0f, 1.0f, 1.0f);

                // 紧凑等级徽章：LV 小标 + 大号个位数字在一行，下面是 4 格能量条
                const float infoL = iconX + tw + 4.0f * u;
                const float infoR = cx + cellW - 2.0f * u;
                const float infoW = infoR - infoL;
                const float infoTop = cy + 2.0f * u;
                const float infoH = (std::max)(10.0f, rowH - 4.0f * u);
                if (infoW > 20.0f) {
                    const DWORD plateTop = (lv > 0) ? ColorWithAlpha(MixRgb(lvMain & 0x00FFFFFF, 20, 0.45f), 110) : D3DCOLOR_ARGB(65, 30, 35, 46);
                    const DWORD plateBot = (lv > 0) ? ColorWithAlpha(MixRgb(lvMain & 0x00FFFFFF, 8, 0.60f), 72) : D3DCOLOR_ARGB(40, 12, 14, 18);
                    DrawGradientQuad(dev, infoL, infoTop, infoW, infoH, plateTop, plateBot);
                    const float be = (std::max)(1.2f, 1.5f * u);
                    const float bl = (std::min)((std::max)(6.0f, 7.5f * u), infoW * 0.28f);
                    const DWORD bracketCol = (lv > 0) ? ColorWithAlpha(lvMain & 0x00FFFFFF, 235) : D3DCOLOR_ARGB(95, 150, 160, 175);
                    DrawQuad(dev, infoL, infoTop, bl, be, bracketCol);
                    DrawQuad(dev, infoL, infoTop, be, bl, bracketCol);
                    DrawQuad(dev, infoL + infoW - bl, infoTop, bl, be, bracketCol);
                    DrawQuad(dev, infoL + infoW - be, infoTop, be, bl, bracketCol);
                    DrawQuad(dev, infoL, infoTop + infoH - be, bl, be, bracketCol);
                    DrawQuad(dev, infoL, infoTop + infoH - bl, be, bl, bracketCol);
                    DrawQuad(dev, infoL + infoW - bl, infoTop + infoH - be, bl, be, bracketCol);
                    DrawQuad(dev, infoL + infoW - be, infoTop + infoH - bl, be, bl, bracketCol);
                    if (lv > 0) {
                        DrawQuad(dev, infoL, infoTop + infoH - (std::max)(2.0f, 2.4f * u), infoW,
                                 (std::max)(2.0f, 2.4f * u), lvMain);
                    }

                    wchar_t numBuf[8];
                    swprintf_s(numBuf, L"%d", lv > 0 ? lv : 0);
                    int tagPx = (std::max)(8, (int)(9.0f * u + 0.5f));
                    int numPx = (std::max)(14, (int)(23.0f * u + 0.5f));
                    const float gapTagNum = 2.0f * u;
                    // 徽章可用宽度（两边各留一点边）
                    const float badgeAvail = (std::max)(4.0f, infoW - 3.0f * u);
                    TexDraw tTag = GetText(dev, L"LV", tagPx, FW_BOLD);
                    TexDraw tNum = GetText(dev, numBuf, numPx, FW_BOLD);
                    float tagW = tTag.tex ? (float)tTag.w : (float)(tagPx * 2);
                    float tagH = tTag.tex ? (float)tTag.h : (float)(tagPx + 3);
                    float numW = tNum.tex ? (float)tNum.w : (float)(numPx * 0.7f);
                    float numH = tNum.tex ? (float)tNum.h : (float)(numPx + 4);
                    // 字号最小值钳制（8/14px）是按后缓冲像素写的；全屏/窗口被 DWM 拉伸时布局单位 u 只有 ~0.77，
                    // 固定的最小字号会让 “LV+数字” 比徽章格子还宽 → 数字“出格子”。这里按可用宽度等比缩字号，
                    // 保证 LV 和数字始终落在徽章底板内。
                    for (int k = 0; k < 4 && (tagW + gapTagNum + numW) > badgeAvail && (numPx > 5 || tagPx > 5); ++k) {
                        const float f = badgeAvail / (tagW + gapTagNum + numW);
                        int newNumPx = (int)((float)numPx * f);
                        int newTagPx = (int)((float)tagPx * f);
                        if (newNumPx >= numPx) newNumPx = numPx - 1;
                        if (newTagPx >= tagPx) newTagPx = tagPx - 1;
                        if (newNumPx < 5) newNumPx = 5;
                        if (newTagPx < 5) newTagPx = 5;
                        if (newNumPx == numPx && newTagPx == tagPx) break;
                        numPx = newNumPx;
                        tagPx = newTagPx;
                        tTag = GetText(dev, L"LV", tagPx, FW_BOLD);
                        tNum = GetText(dev, numBuf, numPx, FW_BOLD);
                        tagW = tTag.tex ? (float)tTag.w : (float)(tagPx * 2);
                        tagH = tTag.tex ? (float)tTag.h : (float)(tagPx + 3);
                        numW = tNum.tex ? (float)tNum.w : (float)(numPx * 0.7f);
                        numH = tNum.tex ? (float)tNum.h : (float)(numPx + 4);
                    }
                    const float topRowH = (std::max)(tagH, numH);
                    const float barsH = (std::max)(6.0f * u, infoH * 0.20f);
                    const float gapTB = 2.5f * u;
                    const float contentH = topRowH + gapTB + barsH;
                    const float ty0 = infoTop + (infoH - contentH) * 0.5f;
                    const float totalTopW = tagW + gapTagNum + numW;
                    const float tx = infoL + (std::max)(2.0f * u, (infoW - totalTopW) * 0.5f);
                    if (tTag.tex) {
                        DrawTextTex(dev, tTag, tx, ty0 + (topRowH - tagH) - 1.2f * u,
                                    (lv > 0) ? ColorWithAlpha(MixRgb(lvMain & 0x00FFFFFF, 255, 0.35f), 255) : lvEmpty);
                    }
                    if (tNum.tex) {
                        DrawTextTex(dev, tNum, tx + tagW + gapTagNum, ty0,
                                    (lv > 0) ? lvBright : lvEmpty);
                    }

                    // 4 格竖向能量条
                    const float barsPad = infoW * 0.12f;
                    const float barsL = infoL + barsPad;
                    const float barsR = infoL + infoW - barsPad;
                    const float barsW = barsR - barsL;
                    if (barsW > 8.0f) {
                        const float barGap = (std::max)(1.6f, 2.2f * u);
                        const float barW = (barsW - barGap * 3.0f) / 4.0f;
                        const float barY = ty0 + topRowH + gapTB;
                        for (int d = 0; d < 4; ++d) {
                            const float bx = barsL + d * (barW + barGap);
                            const bool on = (lv > 0 && d < lv);
                            if (on) {
                                DrawQuad(dev, bx - 0.9f * u, barY - 0.9f * u, barW + 1.8f * u, barsH + 1.8f * u,
                                         ColorWithAlpha(lvMain & 0x00FFFFFF, 85));
                                DrawGradientQuad(dev, bx, barY, barW, barsH,
                                                 ColorWithAlpha(MixRgb(lvMain & 0x00FFFFFF, 255, 0.55f), 255),
                                                 ColorWithAlpha(lvMain & 0x00FFFFFF, 255));
                            } else {
                                DrawGradientQuad(dev, bx, barY, barW, barsH,
                                                 D3DCOLOR_ARGB(150, 48, 50, 58),
                                                 D3DCOLOR_ARGB(130, 22, 24, 30));
                                DrawQuad(dev, bx, barY, barW, (std::max)(1.0f, 1.0f * u),
                                         D3DCOLOR_ARGB(90, 120, 125, 135));
                            }
                        }
                    }
                }
            } else {
                // 资源缺失兜底：方向数字 + Lv + 进度点
                wchar_t mb[16];
                if (move) swprintf_s(mb, L"%d", move);
                else wcscpy_s(mb, L"-");
                const float moveW = (float)MeasureTextW(mb, skillPx, FW_BOLD);
                const float textY = cy + (rowH - (float)(skillPx + 4)) * 0.5f;
                DrawTextLine(dev, mb, cx + 2.0f * u, textY, skillPx, FW_BOLD, textWhite);
                wchar_t lb[24];
                DWORD lvColor = textDim;
                if (lv > 0) {
                    swprintf_s(lb, L"Lv %d", lv);
                    lvColor = lvBright;
                } else {
                    wcscpy_s(lb, L"Lv 0");
                }
                float lvW = (float)MeasureTextW(lb, skillPx, FW_BOLD);
                float lvX = cx + cellW - 2.0f * u - lvW;
                DrawTextLine(dev, lb, lvX, textY, skillPx, FW_BOLD, lvColor);
                const float areaL = cx + 2.0f * u + moveW + 4.0f * u;
                const float areaR = lvX - 4.0f * u;
                float dotSize = 5.0f * u;
                float dotGap = 2.5f * u;
                const float avail = areaR - areaL;
                const float need = dotSize * 4.0f + dotGap * 3.0f;
                if (avail > 0.0f && avail < need) {
                    float k = avail / need;
                    if (k < 0.25f) k = 0.25f;
                    dotSize *= k;
                    dotGap *= k;
                }
                if (dotSize < 2.0f) dotSize = 2.0f;
                const float dotsTotal = dotSize * 4.0f + dotGap * 3.0f;
                const float dotsX = areaL + (std::max)(0.0f, (areaR - areaL - dotsTotal) * 0.5f);
                for (int d = 0; d < 4; ++d) {
                    DWORD dc = (lv > 0 && d < lv) ? lvBright : D3DCOLOR_ARGB(90, 120, 130, 150);
                    DrawQuad(dev, dotsX + d * (dotSize + dotGap), cy + (rowH - dotSize) * 0.5f + 1.0f * u,
                             dotSize, dotSize, dc);
                }
            }
        }
        y += rowH * (float)skillGridRows;
    }

    // 底部 20 张卡组（5 行 × 4 列，无间隙）：来自战斗牌组或 Profile 中保存的该角色 20 张卡组
    if (deckCellW > 4.0f && deckCellH > 4.0f) {
        DrawQuad(dev, deckX, deckTop, deckGridW, deckGridH, D3DCOLOR_ARGB(120, 0, 0, 0));
        for (int i = 0; i < 20; ++i) {
            int col = i % 4;
            int row = i / 4;
            float cx = deckX + col * deckCellW;
            float cy = deckTop + row * deckCellH;
            DrawQuad(dev, cx, cy, deckCellW, deckCellH, D3DCOLOR_ARGB(180, 8, 10, 16));
            if (side.deckState[i] != 0) {
                int iw = 0, ih = 0;
                IDirect3DTexture9* tex = GetDeckCardIcon(dev, ci, side.deck[i], &iw, &ih);
                if (tex && iw > 0 && ih > 0) {
                    float s = (std::min)(deckCellW / (float)iw, deckCellH / (float)ih);
                    float dw = iw * s, dh = ih * s;
                    DrawQuadUV(dev, cx + (deckCellW - dw) * 0.5f, cy + (deckCellH - dh) * 0.5f, dw, dh,
                               D3DCOLOR_ARGB(255, 255, 255, 255), tex, 0.0f, 0.0f, 1.0f, 1.0f);
                }
                if (side.deckState[i] == 3) {
                    // 已消耗：整体变暗
                    DrawQuad(dev, cx, cy, deckCellW, deckCellH, D3DCOLOR_ARGB(160, 0, 0, 0));
                }
            }
        }
        // 手牌高亮放到第二遍统一绘制，保证外发光和边框不会被相邻卡片的底色盖住
        for (int i = 0; i < 20; ++i) {
            if (side.deckState[i] != 2) continue;
            const int col = i % 4;
            const int row = i / 4;
            const float cx = deckX + col * deckCellW;
            const float cy = deckTop + row * deckCellH;
            const float glow = (std::max)(1.6f, 1.8f * u);
            const DWORD glowCol = D3DCOLOR_ARGB(85, 255, 198, 40);
            DrawQuad(dev, cx - glow, cy - glow, deckCellW + glow * 2.0f, glow, glowCol);
            DrawQuad(dev, cx - glow, cy + deckCellH, deckCellW + glow * 2.0f, glow, glowCol);
            DrawQuad(dev, cx - glow, cy, glow, deckCellH, glowCol);
            DrawQuad(dev, cx + deckCellW, cy, glow, deckCellH, glowCol);
            DrawQuad(dev, cx, cy, deckCellW, deckCellH, D3DCOLOR_ARGB(26, 255, 214, 64));
            const float bw2 = (std::max)(3.0f, 4.0f * u);
            const DWORD hc = D3DCOLOR_ARGB(255, 255, 236, 76);
            DrawQuad(dev, cx, cy, deckCellW, bw2, hc);
            DrawQuad(dev, cx, cy + deckCellH - bw2, deckCellW, bw2, hc);
            DrawQuad(dev, cx, cy, bw2, deckCellH, hc);
            DrawQuad(dev, cx + deckCellW - bw2, cy, bw2, deckCellH, hc);
        }
    }

    // 外边框：低对比度描边 + 主题色细线，整体更干净
    const float bw = (std::max)(1.0f, 1.0f * u);
    const DWORD edgeCol = ColorWithAlpha(MixRgb(charColor, 255, 0.18f), 105);
    DrawQuad(dev, cardX, cardY, bw, cardH, edgeCol);
    DrawQuad(dev, cardX + cardW - bw, cardY, bw, cardH, edgeCol);
    DrawQuad(dev, cardX, cardY + cardH - bw, cardW, bw, D3DCOLOR_ARGB(90, 255, 255, 255));

    (void)ms; (void)rs;
}
} // namespace

void CardRenderer_OnDeviceReset() {
    DestroyCache();
}

void CardRenderer_Draw(IDirect3DDevice9* dev, int fullW, int fullH, const RECT& content,
                       float clientToBackbuffer,
                       const MatchSnapshot& ms, const RatingSnapshot& rs, const Config& cfg) {
    if (!dev || !ms.visible) return;
    const int leftW = content.left;
    const int rightW = fullW - content.right;
    LOG_ONCE(card_geom, "render: full=%dx%d content=(%ld,%ld,%ld,%ld) leftW=%d rightW=%d scale=%.3f", fullW, fullH, content.left, content.top, content.right, content.bottom, leftW, rightW, clientToBackbuffer);
    // minSideWidthPx 是“屏幕上/客户区里多少像素”的阈值；窗口被 DWM 拉伸（全屏、拖大）而后缓冲没变大时，
    // 侧栏在后缓冲坐标里会按 clientToBackbuffer 缩小（例如 1672/2560≈0.653 时 213px 变成 139px），
    // 阈值必须换算到后缓冲像素，否则会出现“左边 139<140 不画、右边 140>=140 画”的不对称。
    float s = (clientToBackbuffer > 0.05f && clientToBackbuffer < 20.0f) ? clientToBackbuffer : 1.0f;
    int minSide = (int)((float)cfg.minSideWidthPx * s + 0.5f);
    const int proportionalMin = (std::max)(32, fullW / 10);
    if (proportionalMin < minSide) minSide = proportionalMin;
    if (leftW < minSide && rightW < minSide) return;

    // 只在黑区内画：裁剪到整个后台缓冲区
    StateGuard guard(dev);
    D3DVIEWPORT9 vp = { 0, 0, (DWORD)fullW, (DWORD)fullH, 0.0f, 1.0f };
    dev->SetViewport(&vp);
    BatchBegin(dev);

    if (leftW >= minSide) {
        RECT bar = { 0, 0, content.left, fullH };
        DrawCardSide(dev, bar, content, fullH, 0, ms.left, rs.left, rs.leftWin, rs.leftLose, rs.predictionValid, ms, rs, cfg);
    }
    if (rightW >= minSide) {
        RECT bar = { content.right, 0, fullW, fullH };
        DrawCardSide(dev, bar, content, fullH, 1, ms.right, rs.right, rs.rightWin, rs.rightLose, rs.predictionValid, ms, rs, cfg);
    }

    BatchFlush();
    s_batchDev = nullptr;
    // 让守卫在析构时自动恢复状态
}