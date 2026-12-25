// tests/test_logic.cpp — 白盒单元/集成测试（x86，/DMOD_DEBUG）
// 覆盖：config 解析与钳制、名字解码、State_Sample（场景可见性/名字优先级/回放名/技能等级/卡组状态）、
//       rating_client（预测公式、缓存、强制刷新、notFound、超时、失败退避；需要本地 mock 服务器）
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <vector>
#include <string>

#include "state.h"
#include "rating_client.h"
#include "config.h"

// ---------------------------------------------------------------------------
// 日志桩（/DMOD_DEBUG 下 LOGF -> LogRaw）
// ---------------------------------------------------------------------------
wchar_t g_logPathW[MAX_PATH] = L"";
void LogInitW(HMODULE) {}
void LogRaw(const char* fmt, ...) {
    const char* p = getenv("SSC_TEST_LOG");
    if (!p) return;
    FILE* f = nullptr;
    if (fopen_s(&f, p, "a") != 0 || !f) return;
    va_list a;
    va_start(a, fmt);
    vfprintf(f, fmt, a);
    va_end(a);
    fputc('\n', f);
    fclose(f);
}

// ---------------------------------------------------------------------------
// 迷你测试框架
// ---------------------------------------------------------------------------
static int g_checks = 0;
static int g_fails = 0;
static const char* g_curCase = "";

static void CheckImpl(bool ok, const char* expr, int line) {
    ++g_checks;
    if (!ok) {
        ++g_fails;
        printf("  [FAIL] %s : line %d : %s\n", g_curCase, line, expr);
    }
}
#define EXPECT(cond) CheckImpl((cond) != 0, #cond, __LINE__)

static void BeginCase(const char* name) {
    g_curCase = name;
    printf("[CASE] %s\n", name);
}

// ---------------------------------------------------------------------------
// Config 测试辅助
// ---------------------------------------------------------------------------
static std::wstring ExeDirIniPath() {
    wchar_t exe[MAX_PATH] = L"";
    ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (slash) slash[1] = 0;
    return std::wstring(exe) + L"SokuStreamCard.ini";
}

static void WriteIni(const char* text) {
    std::wstring path = ExeDirIniPath();
    FILE* f = nullptr;
    _wfopen_s(&f, path.c_str(), L"wb");
    if (f) {
        fwrite(text, 1, strlen(text), f);
        fclose(f);
    }
    ::WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
}

static void DeleteIni() {
    std::wstring path = ExeDirIniPath();
    ::DeleteFileW(path.c_str());
    ::WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
}

static const char* kIniFull =
    "[Display]\nBorderlessFullscreen=0\nMinSideWidthPx=140\nShowInSelect=1\nShowInReplay=1\nCardOpacity=230\n"
    "[Card]\nShowSkillLevels=1\nShowRating=1\n"
    "[Font]\nFaceName=Microsoft YaHei\nScale=1.0\n"
    "[Rating]\nEnabled=1\nApiTimeoutMs=8000\nCacheSeconds=180\n";

static void TestConfig() {
    HMODULE self = ::GetModuleHandleW(nullptr);

    BeginCase("config.defaults(shipped ini)");
    WriteIni(kIniFull);
    Config_Load(self);
    EXPECT(g_cfg.borderlessFullscreen == 0);
    EXPECT(g_cfg.minSideWidthPx == 140);
    EXPECT(g_cfg.showInSelect == 1);
    EXPECT(g_cfg.showInReplay == 1);
    EXPECT(g_cfg.cardOpacity == 230);
    EXPECT(g_cfg.showSkillLevels == 1);
    EXPECT(g_cfg.showRating == 1);
    EXPECT(wcscmp(g_cfg.faceName, L"Microsoft YaHei") == 0);
    EXPECT(fabs(g_cfg.fontScale - 1.0f) < 1e-6f);
    EXPECT(g_cfg.ratingEnabled == 1);
    EXPECT(g_cfg.apiTimeoutMs == 8000);
    EXPECT(g_cfg.cacheSeconds == 180);

    BeginCase("config.empty file defaults");
    WriteIni("");
    Config_Load(self);
    EXPECT(g_cfg.borderlessFullscreen == 0);
    EXPECT(g_cfg.minSideWidthPx == 140);
    EXPECT(g_cfg.showInSelect == 1);
    EXPECT(g_cfg.showInReplay == 1);
    EXPECT(g_cfg.cardOpacity == 230);
    EXPECT(g_cfg.showSkillLevels == 1);
    EXPECT(g_cfg.showRating == 1);
    EXPECT(wcscmp(g_cfg.faceName, L"Microsoft YaHei") == 0);
    EXPECT(fabs(g_cfg.fontScale - 1.0f) < 1e-6f);
    EXPECT(g_cfg.ratingEnabled == 1);
    EXPECT(g_cfg.apiTimeoutMs == 8000);
    EXPECT(g_cfg.cacheSeconds == 180);

    BeginCase("config.missing file defaults");
    DeleteIni();
    Config_Load(self);
    EXPECT(g_cfg.cardOpacity == 230);
    EXPECT(g_cfg.apiTimeoutMs == 8000);
    EXPECT(g_cfg.cacheSeconds == 180);

    BeginCase("config.clamp values");
    WriteIni("[Display]\nCardOpacity=999\nMinSideWidthPx=-7\nShowInSelect=0\nShowInReplay=0\nBorderlessFullscreen=5\n"
             "[Card]\nShowSkillLevels=0\nShowRating=0\n"
             "[Font]\nScale=1.0\n"
             "[Rating]\nEnabled=0\nApiTimeoutMs=100\nCacheSeconds=10\n");
    Config_Load(self);
    EXPECT(g_cfg.cardOpacity == 255);
    EXPECT(g_cfg.minSideWidthPx == 0);
    EXPECT(g_cfg.showInSelect == 0);
    EXPECT(g_cfg.showInReplay == 0);
    EXPECT(g_cfg.borderlessFullscreen == 1);
    EXPECT(g_cfg.showSkillLevels == 0);
    EXPECT(g_cfg.showRating == 0);
    EXPECT(g_cfg.ratingEnabled == 0);
    EXPECT(g_cfg.apiTimeoutMs == 500);
    EXPECT(g_cfg.cacheSeconds == 180);

    BeginCase("config.clamp values 2");
    WriteIni("[Display]\nCardOpacity=-5\n[Rating]\nApiTimeoutMs=999999\n");
    Config_Load(self);
    EXPECT(g_cfg.cardOpacity == 0);
    EXPECT(g_cfg.apiTimeoutMs == 60000);

    BeginCase("config.font scale parsing");
    WriteIni("[Font]\nScale=0.05\n");
    Config_Load(self);
    EXPECT(fabs(g_cfg.fontScale - 1.0f) < 1e-6f); // 非法 -> 默认 1.0
    WriteIni("[Font]\nScale=12\n");
    Config_Load(self);
    EXPECT(fabs(g_cfg.fontScale - 1.0f) < 1e-6f);
    WriteIni("[Font]\nScale=abc\n");
    Config_Load(self);
    EXPECT(fabs(g_cfg.fontScale - 1.0f) < 1e-6f);
    WriteIni("[Font]\nScale=0.5\n");
    Config_Load(self);
    EXPECT(fabs(g_cfg.fontScale - 0.5f) < 1e-6f);
    WriteIni("[Font]\nScale=2.25\n");
    Config_Load(self);
    EXPECT(fabs(g_cfg.fontScale - 2.25f) < 1e-6f);
    // 边界：README 说合法范围 0.1–10.0（含端点）
    WriteIni("[Font]\nScale=0.1\n");
    Config_Load(self);
    EXPECT(fabs(g_cfg.fontScale - 0.1f) < 1e-6f);
    WriteIni("[Font]\nScale=10.0\n");
    Config_Load(self);
    EXPECT(fabs(g_cfg.fontScale - 10.0f) < 1e-6f);

    BeginCase("config.face name");
    WriteIni("[Font]\nFaceName=SimHei\n");
    Config_Load(self);
    EXPECT(wcscmp(g_cfg.faceName, L"SimHei") == 0);

    // 恢复默认 ini 供后面 rating 测试用
    WriteIni(kIniFull);
    Config_Load(self);
}

// ---------------------------------------------------------------------------
// 名字解码测试
// ---------------------------------------------------------------------------
static void TestNameDecode() {
    wchar_t w[64];
    char u8[160];

    BeginCase("decode.cp932 japanese");
    {
        const char raw[] = "\x82\xC4\x82\xB7\x82\xC6"; // てすと
        State_DecodeGameName(raw, w, 64, u8, sizeof(u8));
        EXPECT(wcscmp(w, L"\u3066\u3059\u3068") == 0);
        EXPECT(strcmp(u8, "\xE3\x81\xA6\xE3\x81\x99\xE3\x81\xA8") == 0);
    }

    BeginCase("decode.cp936 chinese");
    {
        const char raw[] = "\xD2\xBB\xC7\xD0\xB0\xB2\xBA\xC3"; // 一切安好 (GBK)
        State_DecodeGameName(raw, w, 64, u8, sizeof(u8));
        EXPECT(wcscmp(w, L"\u4E00\u5207\u5B89\u597D") == 0);
    }

    BeginCase("decode.utf8");
    {
        const char raw[] = "\xE7\x8E\xA9\xE5\xAE\xB6" "A"; // 玩家A
        State_DecodeGameName(raw, w, 64, u8, sizeof(u8));
        EXPECT(wcscmp(w, L"\u73A9\u5BB6" L"A") == 0);
    }

    BeginCase("decode.trim/control/empty");
    {
        State_DecodeGameName("abc   ", w, 64, u8, sizeof(u8));
        EXPECT(wcscmp(w, L"abc") == 0);
        State_DecodeGameName("", w, 64, u8, sizeof(u8));
        EXPECT(w[0] == 0 && u8[0] == 0);
        State_DecodeGameName(nullptr, w, 64, u8, sizeof(u8));
        EXPECT(w[0] == 0);
        State_DecodeGameName("a\x01" "b", w, 64, u8, sizeof(u8));
        EXPECT(wcscmp(w, L"a b") == 0);
    }
}

// ---------------------------------------------------------------------------
// State_Sample 测试（需要把游戏全局地址映射到本进程）
// ---------------------------------------------------------------------------
static const DWORD kMemBase = SSC_TEST_MEM_BASE;
static const DWORD kMemSize = 0x00020000;
static bool g_memOk = false;

static void DumpMemMap(DWORD lo, DWORD hi) {
    DWORD a = lo;
    while (a < hi) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!::VirtualQuery((LPCVOID)a, &mbi, sizeof(mbi))) break;
        DWORD base = (DWORD)(uintptr_t)mbi.BaseAddress;
        DWORD size = (DWORD)mbi.RegionSize;
        printf("    region %08lX-%08lX state=0x%lX type=0x%lX prot=0x%lX\n",
               (unsigned long)base, (unsigned long)(base + size), (unsigned long)mbi.State, (unsigned long)mbi.Type, (unsigned long)mbi.Protect);
        if (base + size <= a) break;
        a = base + size;
    }
}

static bool InitGameMemory() {
    // 必须在进程启动后尽早调用（堆/映射还没铺到 0x890000 区间）。
    void* r = ::VirtualAlloc((LPVOID)SSC_TEST_MEM_BASE, 0x20000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (r != (void*)SSC_TEST_MEM_BASE) {
        printf("  VirtualAlloc(SSC_TEST_MEM_BASE,128K) -> %p err=%lu\n", r, ::GetLastError());
        DumpMemMap(SSC_TEST_MEM_BASE, (SSC_TEST_MEM_BASE + 0x20000));
        return false;
    }
    memset((void*)SSC_TEST_MEM_BASE, 0, 0x20000);
    g_memOk = true;
    return true;
}

static void ClearGameMemory() {
    if (!g_memOk) return;
    memset((void*)SSC_TEST_MEM_BASE, 0, 0x20000);
}

static void SetVc9(DWORD addr, const char* s) {
    VC9STRING* v = reinterpret_cast<VC9STRING*>(addr);
    memset(v, 0, sizeof(*v));
    size_t n = s ? strlen(s) : 0;
    if (n < 16) {
        if (n) memcpy(v->body.buf, s, n);
        v->size = n;
        v->res = 15;
    } else {
        char* dup = static_cast<char*>(calloc(1, n + 1));
        memcpy(dup, s, n);
        v->body.ptr = dup;
        v->size = n;
        v->res = n + 1;
    }
}

static void ClearVc9(DWORD addr) {
    memset(reinterpret_cast<void*>(addr), 0, sizeof(VC9STRING));
}

static void BuildDequeue(void* base, DWORD off, const std::vector<unsigned short>& items, int chunkSize = 4, int counter = 0) {
    char* p = reinterpret_cast<char*>(base) + off;
    memset(p, 0, 0x14);
    if (chunkSize < 1) chunkSize = 1;
    void** data = static_cast<void**>(calloc(chunkSize, sizeof(void*)));
    for (int c = 0; c < chunkSize; ++c) data[c] = calloc(8, sizeof(unsigned short));
    for (size_t i = 0; i < items.size(); ++i) {
        const int pos = counter + (int)i;
        const int chunk = (pos >> 3) % chunkSize;
        const int idx = pos & 7;
        static_cast<unsigned short*>(data[chunk])[idx] = items[i];
    }
    *reinterpret_cast<void***>(p + 4) = data;
    *reinterpret_cast<int*>(p + 8) = chunkSize;
    *reinterpret_cast<int*>(p + 12) = counter;
    *reinterpret_cast<int*>(p + 16) = (int)items.size();
}

static void ClearDequeue(void* base, DWORD off) {
    memset(reinterpret_cast<char*>(base) + off, 0, 0x14);
}

static void BuildHand(void* mgr, const std::vector<unsigned short>& hand, int maxCards = 8, int selected = 0) {
    char* h = reinterpret_cast<char*>(mgr) + 0x5E8;
    memset(h, 0, 0x28);
    void** base = static_cast<void**>(calloc(maxCards, sizeof(void*)));
    unsigned short* vals = static_cast<unsigned short*>(calloc(maxCards, sizeof(unsigned short)));
    for (int i = 0; i < maxCards; ++i) {
        vals[i] = (i < (int)hand.size()) ? hand[i] : 0;
        base[i] = &vals[i];
    }
    *reinterpret_cast<void***>(h + 4) = base;
    *reinterpret_cast<int*>(h + 8) = maxCards;
    *reinterpret_cast<int*>(h + 12) = selected;
    *reinterpret_cast<int*>(h + 0x10) = (int)hand.size();
    *reinterpret_cast<unsigned char*>(reinterpret_cast<char*>(mgr) + 0x5E6) = (unsigned char)hand.size();
}

static void BuildSkills(void* mgr, const unsigned char map[16], const unsigned char lvls[16]) {
    memcpy(reinterpret_cast<char*>(mgr) + 0x6C4, map, 16);
    memcpy(reinterpret_cast<char*>(mgr) + 0x6A4, lvls, 16);
}

static void SetCharIndex(void* mgr, int id) {
    *reinterpret_cast<unsigned char*>(reinterpret_cast<char*>(mgr) + 0x34C) = (unsigned char)id;
}

static void* NewMgr() {
    return calloc(1, 0x800);
}

static void CountDeckStates(const SideSnapshot& s, int* hand, int* rem, int* used) {
    *hand = *rem = *used = 0;
    for (int i = 0; i < 20; ++i) {
        if (s.deckState[i] == 2) ++*hand;
        else if (s.deckState[i] == 1) ++*rem;
        else if (s.deckState[i] == 3) ++*used;
    }
}

// 准备一场普通离线对战场景（scene=5, mainMode=VSCOM）
static void SetupBattleBase() {
    ClearGameMemory();
    g_cfg = Config{}; // not used; fill defaults:
    g_cfg.borderlessFullscreen = 0; g_cfg.minSideWidthPx = 140; g_cfg.showInSelect = 1; g_cfg.showInReplay = 1;
    g_cfg.cardOpacity = 230; g_cfg.showSkillLevels = 1; g_cfg.showRating = 1;
    wcscpy_s(g_cfg.faceName, L"Microsoft YaHei"); g_cfg.fontScale = 1.0f;
    g_cfg.ratingEnabled = 1; g_cfg.apiTimeoutMs = 3000; g_cfg.cacheSeconds = 180;
    g_sceneIdNew = SWRSSCENE_BATTLE;
    g_mainMode = SWRSMODE_VSCOM;
    g_subMode = SWRSSUBMODE_UNKNOWN1;
    g_leftCharID = 0;
    g_rightCharID = 1;
}

static void TestVisibility() {
    BeginCase("visibility scenes");
    SetupBattleBase();
    g_sceneIdNew = SWRSSCENE_TITLE;
    MatchSnapshot s = State_Sample();
    EXPECT(!s.visible && !s.isSelect && !s.isBattle);
    EXPECT(s.sceneId == SWRSSCENE_TITLE);

    g_sceneIdNew = SWRSSCENE_SELECT;
    s = State_Sample();
    EXPECT(s.isSelect && !s.isBattle && s.visible);

    g_cfg.showInSelect = 0;
    s = State_Sample();
    EXPECT(s.isSelect && !s.visible);
    g_cfg.showInSelect = 1;

    g_sceneIdNew = SWRSSCENE_SELECTSV;
    s = State_Sample();
    EXPECT(s.isSelect && s.visible);
    g_sceneIdNew = SWRSSCENE_SELECTCL;
    s = State_Sample();
    EXPECT(s.isSelect && s.visible);

    g_sceneIdNew = SWRSSCENE_BATTLE; g_mainMode = SWRSMODE_VSCOM; g_subMode = 0;
    s = State_Sample();
    EXPECT(s.isBattle && s.visible);

    // 回放：showInReplay 控制
    g_subMode = SWRSSUBMODE_REPLAY;
    s = State_Sample();
    EXPECT(s.isBattle && s.visible);
    g_cfg.showInReplay = 0;
    s = State_Sample();
    EXPECT(s.isBattle && !s.visible);
    g_cfg.showInReplay = 1;
    g_subMode = 0;

    // 观战 VSWATCH
    g_mainMode = SWRSMODE_VSWATCH;
    s = State_Sample();
    EXPECT(s.isBattle && s.visible);
    g_cfg.showInReplay = 0;
    s = State_Sample();
    EXPECT(!s.visible);
    g_cfg.showInReplay = 1;
    g_mainMode = SWRSMODE_VSCOM;

    // BATTLEWATCH 场景 15
    g_sceneIdNew = SWRSSCENE_BATTLEWATCH;
    s = State_Sample();
    EXPECT(s.isBattle && s.visible);
    g_cfg.showInReplay = 0;
    s = State_Sample();
    EXPECT(!s.visible);
    g_cfg.showInReplay = 1;

    // 联机对战场景 13/14 不受 showInReplay 影响
    g_sceneIdNew = SWRSSCENE_BATTLESV; g_mainMode = SWRSMODE_VSSERVER;
    g_cfg.showInReplay = 0;
    s = State_Sample();
    EXPECT(s.isBattle && s.visible);
    g_sceneIdNew = SWRSSCENE_BATTLECL; g_mainMode = SWRSMODE_VSCLIENT;
    s = State_Sample();
    EXPECT(s.isBattle && s.visible);
    g_cfg.showInReplay = 1;
    // 其他场景
    g_sceneIdNew = SWRSSCENE_LOADING;
    s = State_Sample();
    EXPECT(!s.visible && !s.isBattle && !s.isSelect);
}

static void TestNames() {
    BeginCase("names.profile priority offline");
    SetupBattleBase();
    SetVc9(SSC_ADDR_PROFILE1 + 0xB4, "uuz");
    SetVc9(SSC_ADDR_PROFILE2 + 0xB4, "liu");
    MatchSnapshot s = State_Sample();
    EXPECT(wcscmp(s.left.name, L"uuz") == 0);
    EXPECT(wcscmp(s.right.name, L"liu") == 0);
    EXPECT(strcmp(s.left.nameUtf8, "uuz") == 0);

    BeginCase("names.net priority when online");
    // 构造 net object: +0x04 left, +0x24 right
    {
        char* net = static_cast<char*>(calloc(1, 0x100));
        memcpy(net + 0x04, "netLeft", 7);
        memcpy(net + 0x24, "netRight", 8);
        g_pnetObject = net;
        g_mainMode = SWRSMODE_VSCLIENT;
        s = State_Sample();
        EXPECT(wcscmp(s.left.name, L"netLeft") == 0);
        EXPECT(wcscmp(s.right.name, L"netRight") == 0);
        // VSWATCH 也优先 net
        g_mainMode = SWRSMODE_VSWATCH;
        s = State_Sample();
        EXPECT(wcscmp(s.left.name, L"netLeft") == 0);
        // 离线模式用 profile
        g_mainMode = SWRSMODE_VSCOM;
        s = State_Sample();
        EXPECT(wcscmp(s.left.name, L"uuz") == 0);
        // net 名为空白 → 在线时回退 profile
        memset(net + 0x04, ' ', 8);
        g_mainMode = SWRSMODE_VSCLIENT;
        s = State_Sample();
        EXPECT(wcscmp(s.left.name, L"uuz") == 0);
        EXPECT(wcscmp(s.right.name, L"netRight") == 0);
        g_pnetObject = nullptr;
    }

    BeginCase("names.replay from file name");
    SetupBattleBase();
    SetVc9(SSC_ADDR_PROFILE1 + 0xB4, "profA");
    SetVc9(SSC_ADDR_PROFILE2 + 0xB4, "profB");
    g_subMode = SWRSSUBMODE_REPLAY;
    g_mainMode = SWRSMODE_VSCOM;
    SetVc9(SSC_ADDR_INPUTMGR + 0x108, "C:\\replay\\25-01-02_03-04-05_\xE9\x98\xBF\xE6\xB1\x82(\xE7\x81\xB5\xE6\xA2\xA6)_\xE5\xB0\x8F\xE9\x93\x83(\xE9\xAD\x94\xE7\x90\x86\xE6\xB2\x99)_(0-1).rep");
    s = State_Sample();
    EXPECT(wcscmp(s.left.name, L"\u963F\u6C42") == 0);   // 阿求
    EXPECT(wcscmp(s.right.name, L"\u5C0F\u94C3") == 0);  // 小铃
    EXPECT(strcmp(s.left.nameUtf8, "\xE9\x98\xBF\xE6\xB1\x82") == 0);

    BeginCase("names.replay invalid path falls back to profile");
    SetVc9(SSC_ADDR_INPUTMGR + 0x108, "C:\\replay\\not_a_standard_name.rep");
    s = State_Sample();
    EXPECT(wcscmp(s.left.name, L"profA") == 0);
    EXPECT(wcscmp(s.right.name, L"profB") == 0);
    g_subMode = 0;
    ClearVc9(SSC_ADDR_INPUTMGR + 0x108);
}

static void TestCharAndSkills() {
    BeginCase("charids and skillMap 4-slot");
    SetupBattleBase();
    void* mgr0 = NewMgr();
    void* mgr1 = NewMgr();
    g_pbattleMgr = malloc(0x40); // dummy battle manager
    memset(g_pbattleMgr, 0, 0x40);
    *reinterpret_cast<void**>(reinterpret_cast<char*>(g_pbattleMgr) + 0x0C) = mgr0;
    *reinterpret_cast<void**>(reinterpret_cast<char*>(g_pbattleMgr) + 0x10) = mgr1;
    g_leftCharID = 0;  // 灵梦 4 槽
    g_rightCharID = 4; // 帕秋莉 5 槽

    unsigned char map0[16], lv0[16];
    memset(map0, 0xFF, 16); memset(lv0, 0, 16);
    // 灵梦: slot0 连续升级到 4（i=0,4,8,12）→ lvl4, variant 最终停在 3 (i=12 variant=4 被忽略)
    map0[0] = 1; map0[4] = 2; map0[8] = 3; map0[12] = 4;
    // slot1: i=1 → lvl2 var1
    map0[1] = 2;
    // slot2: i=6 → 6%4=2 → lvl3 var2
    map0[6] = 3;
    // slot3: i=11 → 11%4=3 → lvl1 var3
    map0[11] = 1;
    // i=2 未使用位(bit7) → 忽略; i=3 等级 11 (>10) → 忽略
    map0[2] = 0x80 | 3;
    map0[3] = 11;
    BuildSkills(mgr0, map0, lv0);

    unsigned char map1[16], lv1[16];
    memset(map1, 0xFF, 16); memset(lv1, 0, 16);
    // 帕秋莉 5 槽: i=0,5,10,15 → slot 0 连续；i=15 variant=4 忽略
    map1[0] = 1; map1[5] = 2; map1[10] = 3; map1[15] = 4;
    map1[2] = 2; // slot2 lvl2 var1
    BuildSkills(mgr1, map1, lv1);

    MatchSnapshot s = State_Sample();
    EXPECT(s.left.charId == 0 && s.left.moveCount == 4);
    EXPECT(s.right.charId == 4 && s.right.moveCount == 5);
    EXPECT(s.left.slotLevel[0] == 4);
    EXPECT(s.left.skillVariant[0] == 3);
    EXPECT(s.left.slotLevel[1] == 2 && s.left.skillVariant[1] == 1);
    EXPECT(s.left.slotLevel[2] == 3 && s.left.skillVariant[2] == 2);
    EXPECT(s.left.slotLevel[3] == 1 && s.left.skillVariant[3] == 3);
    EXPECT(s.left.slotLevel[4] == -1);
    EXPECT(s.right.slotLevel[0] == 4 && s.right.skillVariant[0] == 3);
    EXPECT(s.right.slotLevel[1] == -1);
    EXPECT(s.right.slotLevel[2] == 2 && s.right.skillVariant[2] == 1);

    BeginCase("charids.random in battle uses manager index / invalid");
    g_leftCharID = 20; // 随机
    SetCharIndex(mgr0, 6); // 蕾米莉亚
    s = State_Sample();
    EXPECT(s.left.charId == 6);
    // 全局 ID 非法(99) 时，战斗中回退读 CharacterManager 的 characterIndex；
    // manager 的 index 也非法(200) 时才得到 -1
    g_rightCharID = 99; // 非法
    SetCharIndex(mgr1, 200);
    s = State_Sample();
    EXPECT(s.right.charId == -1);
    SetCharIndex(mgr1, 4);
    g_leftCharID = 0; g_rightCharID = 4;

    BeginCase("skills.initial map all zero -> unknown Lv");
    unsigned char mapZ[16], lvZ[16];
    memset(mapZ, 0, 16); memset(lvZ, 0, 16);
    BuildSkills(mgr0, mapZ, lvZ);
    BuildSkills(mgr1, mapZ, lvZ);
    s = State_Sample();
    for (int j = 0; j < 5; ++j) {
        EXPECT(s.left.slotLevel[j] == -1 && s.left.skillVariant[j] == 1);
        EXPECT(s.right.slotLevel[j] == -1 && s.right.skillVariant[j] == 1);
    }

    free(g_pbattleMgr); g_pbattleMgr = nullptr;
}

static void TestDeck() {
    BeginCase("deck.hand+rem+used (copy=20 rem=14 hand=5)");
    SetupBattleBase();
    void* mgr0 = NewMgr();
    g_pbattleMgr = calloc(1, 0x40);
    *reinterpret_cast<void**>(reinterpret_cast<char*>(g_pbattleMgr) + 0x0C) = mgr0;
    g_leftCharID = 0;
    std::vector<unsigned short> copy;
    for (int i = 0; i < 20; ++i) copy.push_back((unsigned short)(100 + i));
    std::vector<unsigned short> hand = {100, 101, 102, 103, 104};
    std::vector<unsigned short> rem;
    for (int i = 5; i < 19; ++i) rem.push_back((unsigned short)(100 + i)); // 14 张剩余， 119 已消耗
    BuildDequeue(mgr0, 0x57C + 0x20, copy);
    BuildDequeue(mgr0, 0x57C + 0x34, rem);
    BuildHand(mgr0, hand);
    MatchSnapshot s = State_Sample();
    int h = 0, r = 0, u = 0;
    CountDeckStates(s.left, &h, &r, &u);
    EXPECT(h == 5 && r == 14 && u == 1);
    // 手牌排在最前，黄框
    for (int i = 0; i < 5; ++i) {
        EXPECT(s.left.deckState[i] == 2);
        EXPECT(s.left.deck[i] == hand[i]);
    }
    EXPECT(s.left.deckState[19] == 3 && s.left.deck[19] == 119);

    BeginCase("deck.duplicates matching");
    // 真实卡组存在大量重复卡（如 102 x4）
    std::vector<unsigned short> copy2 = {102, 102, 102, 102, 200, 200, 200, 200, 205, 205, 205, 205,
                                         13, 13, 13, 13, 18, 18, 18, 18};
    std::vector<unsigned short> hand2 = {102, 200, 205};
    std::vector<unsigned short> rem2;
    for (int i = 0; i < 20; ++i) rem2.push_back(copy2[i]);
    // 从 rem 中移除手牌对应的 3 张（各移除一个）
    for (unsigned short hv : hand2) {
        for (size_t k = 0; k < rem2.size(); ++k) if (rem2[k] == hv) { rem2.erase(rem2.begin() + k); break; }
    }
    BuildDequeue(mgr0, 0x57C + 0x20, copy2);
    BuildDequeue(mgr0, 0x57C + 0x34, rem2);
    BuildHand(mgr0, hand2);
    s = State_Sample();
    CountDeckStates(s.left, &h, &r, &u);
    EXPECT(h == 3 && r == 17 && u == 0);

    BeginCase("deck.deck empty (rem=0 hand=1 copy=20) -> untaken should be used");
    std::vector<unsigned short> hand3 = {105};
    BuildDequeue(mgr0, 0x57C + 0x20, copy);
    BuildDequeue(mgr0, 0x57C + 0x34, std::vector<unsigned short>());
    BuildHand(mgr0, hand3);
    s = State_Sample();
    CountDeckStates(s.left, &h, &r, &u);
    // 牌库空：手里 1 张，其余 19 张都应该是已消耗（变暗）
    EXPECT(h == 1);
    EXPECT(u == 19);
    EXPECT(r == 0);

    BeginCase("deck.battle with no battle cards -> profile fallback + first 5 hand");
    // 无 hand/rem/copy，只用 profile 卡组兜底（直接跳转开局）
    BuildDequeue(mgr0, 0x57C + 0x20, std::vector<unsigned short>());
    BuildDequeue(mgr0, 0x57C + 0x34, std::vector<unsigned short>());
    BuildHand(mgr0, std::vector<unsigned short>());
    // profile1 (0x898868) cards[0][0] at +0x1AC
    std::vector<unsigned short> prof;
    for (int i = 0; i < 20; ++i) prof.push_back((unsigned short)(10 + i));
    BuildDequeue(reinterpret_cast<void*>(SSC_ADDR_PROFILE1), 0x1AC, prof);
    s = State_Sample();
    CountDeckStates(s.left, &h, &r, &u);
    EXPECT(h == 5 && r == 15 && u == 0);
    EXPECT(s.left.deck[0] == 10 && s.left.deck[19] == 29);

    BeginCase("deck.non-battle scene -> profile deck, no hand highlight");
    g_sceneIdNew = SWRSSCENE_SELECT;
    s = State_Sample();
    CountDeckStates(s.left, &h, &r, &u);
    EXPECT(h == 0 && r == 20 && u == 0);
    EXPECT(s.left.deck[0] == 10 && s.left.deckState[0] == 1);
    g_sceneIdNew = SWRSSCENE_BATTLE;

    free(g_pbattleMgr); g_pbattleMgr = nullptr;
}

// ---------------------------------------------------------------------------
// Rating 测试（使用本地 mock，需要 SSC_RATING_HOST/PORT 环境变量）
// ---------------------------------------------------------------------------
static int CountMockRequests(const char* logPath) {
    FILE* f = nullptr;
    if (fopen_s(&f, logPath, "rb") != 0 || !f) return 0;
    int lines = 0;
    int c;
    while ((c = fgetc(f)) != EOF) if (c == '\n') ++lines;
    fclose(f);
    return lines;
}

static std::string LastMockRequest(const char* logPath) {
    FILE* f = nullptr;
    if (fopen_s(&f, logPath, "rb") != 0 || !f) return std::string();
    std::string all;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
    fclose(f);
    while (!all.empty() && (all.back() == '\n' || all.back() == '\r')) all.pop_back();
    size_t pos = all.rfind('\n');
    std::string last = (pos == std::string::npos) ? all : all.substr(pos + 1);
    return last;
}

static bool WaitForSnapshot(bool (*pred)(const RatingSnapshot&), int timeoutMs, RatingSnapshot* out) {
    const ULONGLONG start = ::GetTickCount64();
    while (::GetTickCount64() - start < (ULONGLONG)timeoutMs) {
        Rating_GetSnapshot(out);
        if (pred(*out)) return true;
        ::Sleep(20);
    }
    Rating_GetSnapshot(out);
    return pred(*out);
}

static bool PredBothFound(const RatingSnapshot& s) { return s.left.found && s.right.found; }
static bool PredSettled(const RatingSnapshot& s) { return !s.left.pending && !s.right.pending; }
static bool PredLeftNotFound(const RatingSnapshot& t) { return !t.left.pending && !t.left.found && !t.right.pending; }

static void TestRating() {
    const char* host = getenv("SSC_RATING_HOST");
    const char* logPath = getenv("SSC_MOCK_LOG");
    if (!host || !logPath) {
        printf("[SKIP] rating tests (SSC_RATING_HOST / SSC_MOCK_LOG not set)\n");
        return;
    }

    BeginCase("rating.basic query + prediction");
    g_cfg.ratingEnabled = 1;
    g_cfg.apiTimeoutMs = 3000;
    g_cfg.cacheSeconds = 180;
    Rating_Init();
    Rating_PresentNamesEx("uuz", nullptr, nullptr, "liu", nullptr, nullptr);
    // 首次查询（hasAttempt=false）也必须立即标 pending，卡片显示 "..." 而不是先闪 N/A
    {
        RatingSnapshot rs0;
        Rating_GetSnapshot(&rs0);
        EXPECT(rs0.left.pending && rs0.right.pending);
        EXPECT(!rs0.left.found && !rs0.right.found);
    }
    RatingSnapshot rs;
    bool ok = WaitForSnapshot(PredBothFound, 8000, &rs);
    EXPECT(ok);
    EXPECT(fabs(rs.left.rating - 1092.0) < 1e-6);
    EXPECT(fabs(rs.right.rating - 1048.0) < 1e-6);
    EXPECT(rs.predictionValid);
    {
        double p = 1.0 / (1.0 + pow(10.0, (1048.0 - 1092.0) / 400.0));
        double w = 20.0 * (1.0 - p), l = 20.0 * p;
        EXPECT(fabs(rs.leftWin - w) < 1e-4);
        EXPECT(fabs(rs.leftLose - l) < 1e-4);
        EXPECT(fabs(rs.rightWin - l) < 1e-4);
        EXPECT(fabs(rs.rightLose - w) < 1e-4);
        EXPECT(fabs(rs.leftWin + rs.leftLose - 20.0) < 1e-4);
    }
    EXPECT(rs.left.rd > 0 && rs.right.rd > 0);
    EXPECT(strcmp(rs.left.displayName, "uuz") == 0);
    {
        std::string last = LastMockRequest(logPath);
        EXPECT(last.find("\"names\": [\"uuz\", \"liu\"]") != std::string::npos);
    }

    BeginCase("rating.cache partial hit: only new name requested");
    int req0 = CountMockRequests(logPath);
    Rating_PresentNamesEx("uuz", nullptr, nullptr, "newname", nullptr, nullptr);
    ok = WaitForSnapshot([](const RatingSnapshot& s) { return s.right.found && fabs(s.right.rating - 1000.0) < 1e-6; }, 8000, &rs);
    EXPECT(ok);
    EXPECT(fabs(rs.left.rating - 1092.0) < 1e-6); // 左侧直接来自缓存
    {
        int req1 = CountMockRequests(logPath);
        EXPECT(req1 == req0 + 1);
        std::string last = LastMockRequest(logPath);
        EXPECT(last.find("\"names\": [\"newname\"]") != std::string::npos);
        EXPECT(last.find("uuz") == std::string::npos);
    }

    BeginCase("rating.cache both hit: no network request");
    req0 = CountMockRequests(logPath);
    Rating_PresentNamesEx("uuz", nullptr, nullptr, "liu", nullptr, nullptr);
    ok = WaitForSnapshot(PredBothFound, 4000, &rs);
    EXPECT(ok);
    ::Sleep(1500);
    EXPECT(CountMockRequests(logPath) == req0);

    BeginCase("rating.notFound cached");
    req0 = CountMockRequests(logPath);
    Rating_PresentNamesEx("nobody_abc", nullptr, nullptr, "nobody_def", nullptr, nullptr);
    ok = WaitForSnapshot([](const RatingSnapshot& s) { return !s.left.pending && !s.left.found && !s.right.pending && !s.right.found; }, 8000, &rs);
    EXPECT(ok);
    EXPECT(!rs.predictionValid);
    EXPECT(CountMockRequests(logPath) == req0 + 1);
    ::Sleep(1500);
    EXPECT(CountMockRequests(logPath) == req0 + 1); // notFound 也缓存，不重复请求

    BeginCase("rating.force refresh after match end");
    req0 = CountMockRequests(logPath);
    Rating_NotifyMatchEnded();
    Rating_PresentNamesEx("uuz", nullptr, nullptr, "liu", nullptr, nullptr); // 同名，触发 force
    ::Sleep(600);
    ok = WaitForSnapshot(PredBothFound, 8000, &rs);
    EXPECT(ok);
    {
        int req1 = CountMockRequests(logPath);
        EXPECT(req1 >= req0 + 1);
        std::string last = LastMockRequest(logPath);
        EXPECT(last.find("uuz") != std::string::npos && last.find("liu") != std::string::npos);
    }

    BeginCase("rating.timeout (slow server, 500ms): pending kept, 3rd failure -> N/A");
    g_cfg.apiTimeoutMs = 500;
    req0 = CountMockRequests(logPath);
    ULONGLONG t0 = ::GetTickCount64();
    Rating_PresentNamesEx("slow", nullptr, nullptr, "liu", nullptr, nullptr);
    // 第一次超时（约 0.2s 合并 + 0.5s 硬超时）后：失败但 pending 保留（卡片显示 "..."，后台退避重试）
    ::Sleep(1400);
    Rating_GetSnapshot(&rs);
    EXPECT(!rs.left.found);
    EXPECT(rs.left.pending);
    EXPECT(CountMockRequests(logPath) == req0 + 1);
    // 连续失败 3 次（0.5s 超时 + 5s 退避 + 0.5s + 10s 退避 + 0.5s ≈ 17s）后才清 pending → N/A
    ok = WaitForSnapshot([](const RatingSnapshot& s) { return !s.left.pending && !s.left.found; }, 22000, &rs);
    {
        ULONGLONG dt = ::GetTickCount64() - t0;
        EXPECT(ok);
        EXPECT(dt < 20000); // 硬超时生效时约 17s；若 500ms 超时不生效，每次要等服务器 2.5s，总时长会 >22s
    }
    g_cfg.apiTimeoutMs = 8000;
    // 用 force refresh 清掉退避状态并恢复
    Rating_NotifyMatchEnded();
    Rating_PresentNamesEx("uuz", nullptr, nullptr, "liu", nullptr, nullptr);
    ok = WaitForSnapshot(PredBothFound, 8000, &rs);
    EXPECT(ok);

    BeginCase("rating.http500 then failure backoff");
    // 上一步查询成功后缓存里有 uuz/liu
    req0 = CountMockRequests(logPath);
    Rating_PresentNamesEx("http500", nullptr, nullptr, "liu", nullptr, nullptr);
    {
        bool requested = false;
        ULONGLONG start = ::GetTickCount64();
        while (::GetTickCount64() - start < 6000) {
            if (CountMockRequests(logPath) > req0) { requested = true; break; }
            ::Sleep(50);
        }
        EXPECT(requested);
    }
    ::Sleep(1200); // 等 HTTP 500 响应处理完
    Rating_GetSnapshot(&rs);
    EXPECT(!rs.left.found);
    EXPECT(rs.left.pending); // 连续失败 1 次（streak=1）仍保持 pending
    int reqFail = CountMockRequests(logPath);
    EXPECT(reqFail == req0 + 1);
    ::Sleep(2500);
    // 退避期内（5s）不重复请求
    EXPECT(CountMockRequests(logPath) == reqFail);
    // 5s 退避到期后才会重试一次（轮询等待，最多 8s）；第 2 次失败（streak=2）仍保留 pending
    {
        bool retried = false;
        ULONGLONG start = ::GetTickCount64();
        while (::GetTickCount64() - start < 8000) {
            if (CountMockRequests(logPath) > reqFail) { retried = true; break; }
            ::Sleep(100);
        }
        EXPECT(retried);
        EXPECT(CountMockRequests(logPath) == reqFail + 1);
    }
    ::Sleep(1200);
    Rating_GetSnapshot(&rs);
    EXPECT(rs.left.pending);
    // 10s 退避后第 3 次失败（streak=3）才清 pending → N/A
    ok = WaitForSnapshot([](const RatingSnapshot& s) { return !s.left.pending && !s.left.found; }, 14000, &rs);
    EXPECT(ok);

    Rating_Shutdown();
}

// ---------------------------------------------------------------------------
// 性能基准：State_Sample 每帧开销
// ---------------------------------------------------------------------------
static void BenchState() {
    SetupBattleBase();
    SetVc9(SSC_ADDR_PROFILE1 + 0xB4, "uuz");
    SetVc9(SSC_ADDR_PROFILE2 + 0xB4, "liu");
    g_sceneIdNew = SWRSSCENE_BATTLE; g_mainMode = SWRSMODE_VSCOM; g_subMode = SWRSSUBMODE_UNKNOWN1;
    for (int i = 0; i < 200; ++i) State_Sample();
    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    const int N = 5000;
    volatile unsigned acc = 0;
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < N; ++i) acc += State_Sample().sceneId;
    QueryPerformanceCounter(&t1);
    printf("[bench] State_Sample visible battle: %.2f us/call\n", (double)(t1.QuadPart - t0.QuadPart) * 1e6 / f.QuadPart / N);

    g_sceneIdNew = SWRSSCENE_TITLE; // 不可见场景（标题/菜单）
    for (int i = 0; i < 200; ++i) State_Sample();
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < N; ++i) acc += State_Sample().sceneId;
    QueryPerformanceCounter(&t1);
    printf("[bench] State_Sample invisible scene: %.2f us/call\n", (double)(t1.QuadPart - t0.QuadPart) * 1e6 / f.QuadPart / N);
    (void)acc;
}

// ---------------------------------------------------------------------------
// 由 launcher.exe 调用：launcher 在 CRT 初始化之前就用 VirtualAlloc 占住了 0x890000..0x8B0000
// （否则正常 exe 启动后该区间已被进程堆/映射占用），memAlready=1 表示已经占好。
extern "C" __declspec(dllexport) int RunLogicTests(int memAlready) {
    const bool memOk = memAlready ? (g_memOk = true, memset((void*)SSC_TEST_MEM_BASE, 0, 0x20000), true) : InitGameMemory();
    SetConsoleOutputCP(65001);
    printf("=== SokuStreamCard logic tests ===\n");

    TestConfig();
    TestNameDecode();

    if (memOk) {
        TestVisibility();
        TestNames();
        TestCharAndSkills();
        TestDeck();
    } else {
        printf("[SKIP] state tests (cannot map game memory region)\n");
    }

    TestRating();

    if (memOk) BenchState();

    printf("=== %d checks, %d failures ===\n", g_checks, g_fails);
    fflush(stdout);
    return g_fails == 0 ? 0 : 1;
}

int main() {
    return RunLogicTests(0);
}