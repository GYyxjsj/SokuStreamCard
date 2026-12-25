#include "state.h"
#include "config.h"
#include "rating_client.h"
#include <stdlib.h>
#include <algorithm>

// 角色表：顺序与 SokuLib::Character 一致；技能方向顺序取自
// SokuMods/modules/SokuStreaming/static/js/updateOverlay.js
static const CharInfo kChars[21] = {
    // name, shortName, assetName, skillPrefix, color, moveCount, moves[]
    { L"博丽灵梦",       L"灵梦",   L"reimu",    L"Ha", 0xE8434F, 4, {236, 214, 421, 623, 0} },
    { L"雾雨魔理沙",     L"魔理沙", L"marisa",   L"Ma", 0xF5C542, 4, {214, 623, 22,  236, 0} },
    { L"十六夜咲夜",     L"咲夜",   L"sakuya",   L"Iz", 0x8FB8E8, 4, {623, 214, 236, 22,  0} },
    { L"爱丽丝·玛格特罗伊德", L"爱丽丝", L"alice", L"Al", 0x5B9BD5, 4, {236, 623, 214, 22, 0} },
    { L"帕秋莉·诺蕾姬",  L"帕秋莉", L"patchouli", L"Pa", 0xA57CDB, 5, {236, 22,  623, 214, 421} },
    { L"魂魄妖梦",       L"妖梦",   L"youmu",    L"Yo", 0x7ED321, 4, {236, 623, 214, 22,  0} },
    { L"蕾米莉亚·斯卡雷特", L"蕾米莉亚", L"remilia", L"Re", 0xD9364A, 4, {236, 214, 623, 22, 0} },
    { L"西行寺幽幽子",   L"幽幽子", L"yuyuko",   L"Ji", 0xF48FB1, 4, {214, 236, 421, 623, 0} },
    { L"八云紫",         L"紫",     L"yukari",   L"Yu", 0x9B59B6, 4, {236, 623, 214, 421, 0} },
    { L"伊吹萃香",       L"萃香",   L"suika",    L"Ib", 0xE67E22, 4, {236, 623, 214, 22,  0} },
    { L"铃仙·优昙华院·因幡", L"铃仙", L"reisen", L"Ud", 0xB39DDB, 4, {236, 214, 623, 22, 0} },
    { L"射命丸文",       L"文",     L"aya",      L"Ay", 0xD32F2F, 4, {236, 214, 22,  421, 0} },
    { L"小野塚小町",     L"小町",   L"komachi",  L"Ko", 0x7CB342, 4, {236, 623, 22,  214, 0} },
    { L"永江衣玖",       L"衣玖",   L"iku",      L"Ik", 0x4FC3F7, 4, {236, 623, 22,  214, 0} },
    { L"比那名居天子",   L"天子",   L"tenshi",   L"Te", 0x5C9EFF, 4, {214, 22,  236, 623, 0} },
    { L"东风谷早苗",     L"早苗",   L"sanae",    L"Sa", 0x66BB6A, 4, {236, 22,  623, 214, 0} },
    { L"琪露诺",         L"琪露诺", L"cirno",    L"Ci", 0x4DD0E1, 4, {236, 214, 22,  623, 0} },
    { L"红美铃",         L"美铃",   L"meiling",  L"Me", 0x43A047, 4, {214, 623, 22,  236, 0} },
    { L"灵乌路空",       L"阿空",   L"utsuho",   L"Ut", 0xFF7043, 4, {623, 236, 22,  214, 0} },
    { L"洩矢诹访子",     L"诹访子", L"suwako",   L"Sw", 0xC0CA33, 4, {214, 623, 236, 22,  0} },
    { L"随机",           L"随机",   nullptr,     nullptr, 0x9AA0A6, 4, {236, 214, 623, 22,  0} },
};

const CharInfo* State_GetCharInfo(int charId) {
    if (charId < 0 || charId >= 21) return nullptr;
    return &kChars[charId];
}

// ---------------------------------------------------------------------------
// 地址（来源：swrs.h + 本机 th123.exe 反汇编核对）
// ---------------------------------------------------------------------------
// Profile1 / Profile2 对象：SokuLib::Profile 布局，name 为 SokuLib::String，偏移 +0xB4
// （SokuLib/src/SokuAddresses.hpp: ADDR_PLAYER1_PROFILE=0x00898868 / ADDR_PLAYER2_PROFILE=0x00899054）
// 允许测试构建（tests/include/swrs.h）把这几个全局地址重定位到测试进程内分配的内存。
#ifndef SSC_ADDR_PROFILE1
#define SSC_ADDR_PROFILE1 0x00898868
#endif
#ifndef SSC_ADDR_PROFILE2
#define SSC_ADDR_PROFILE2 0x00899054
#endif
#ifndef SSC_ADDR_INPUTMGR
#define SSC_ADDR_INPUTMGR 0x00898718
#endif
static const DWORD kAddrProfile1 = SSC_ADDR_PROFILE1;
static const DWORD kAddrProfile2 = SSC_ADDR_PROFILE2;
static const DWORD kOffProfileName = 0xB4;

// BattleManager 的左右 CharacterManager 引用（SokuLib/src/BattleManager.hpp +0x00C/+0x010）
static const DWORD kOffBattleLeftMgr = 0x0C;
static const DWORD kOffBattleRightMgr = 0x10;
// CharacterManager: characterIndex +0x34C, score +0x573, skillMap[16] +0x6C4
static const DWORD kOffCharIndex = 0x34C;
static const DWORD kOffSkillMap = 0x6C4;
// deckInfo +0x57C：deckCopy +0x20、deck +0x34；hand +0x5E8
static const DWORD kOffDeckInfo = 0x57C;
static const DWORD kOffDeckCopy = kOffDeckInfo + 0x20;
static const DWORD kOffDeckRemain = kOffDeckInfo + 0x34;
static const DWORD kOffHand = 0x5E8;
static const DWORD kOffCardCount = 0x5E6;

static int CopyTrimmedNameRaw(const char* raw, char* buf, size_t cap) {
    buf[0] = 0;
    if (!raw || !raw[0]) return 0;
    size_t n = 0;
    while (n + 1 < cap && raw[n]) { buf[n] = raw[n]; ++n; }
    buf[n] = 0;
    // 去掉尾部空白
    while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t' || buf[n - 1] == '\r' || buf[n - 1] == '\n')) {
        buf[--n] = 0;
    }
    return (int)n;
}

static int ScoreDecodedWide(const wchar_t* s) {
    int bad = 0, good = 0;
    for (const wchar_t* p = s; p && *p; ++p) {
        wchar_t c = *p;
        if (c < 0x20 || c == 0xFFFD) bad += 5;
        else if (c >= 0xFF61 && c <= 0xFF9F) bad += 3; // 中文 GBK 被 CP932 硬解时会出现大量半角片假名
        else if (c >= 0x3040 && c <= 0x30FF) ++good;
        else if (c >= 0x4E00 && c <= 0x9FFF) ++good;
        else if (c >= 0xAC00 && c <= 0xD7AF) ++good;
    }
    return bad * 10 - good;
}

static bool DecodeNameCandidate(const char* raw, UINT cp, bool strict, wchar_t* out, int outCap) {
    if (!out || outCap <= 0) return false;
    out[0] = 0;
    DWORD flags = strict ? MB_ERR_INVALID_CHARS : 0;
    int n = ::MultiByteToWideChar(cp, flags, raw, -1, out, outCap);
    if (n <= 0 && strict) n = ::MultiByteToWideChar(cp, 0, raw, -1, out, outCap);
    if (n <= 0) { out[0] = 0; return false; }
    out[outCap - 1] = 0;
    return true;
}

void State_DecodeGameName(const char* raw, wchar_t* outW, int outWCap, char* outUtf8, int outUtf8Cap) {
    if (outW && outWCap > 0) outW[0] = 0;
    if (outUtf8 && outUtf8Cap > 0) outUtf8[0] = 0;

    char buf[48];
    int n = CopyTrimmedNameRaw(raw, buf, sizeof(buf));
    if (n <= 0) return;

    wchar_t w932[64] = {0}, w936[64] = {0}, wutf8[64] = {0};
    bool ok932 = DecodeNameCandidate(buf, 932, true, w932, _countof(w932));
    bool ok936 = DecodeNameCandidate(buf, 936, true, w936, _countof(w936));
    bool okUtf8 = DecodeNameCandidate(buf, CP_UTF8, true, wutf8, _countof(wutf8));
    bool hasHighByte = false;
    for (const char* p = buf; *p; ++p) {
        if ((unsigned char)*p >= 0x80) { hasHighByte = true; break; }
    }
    const wchar_t* chosen = nullptr;
    int bestScore = 0x7FFFFFFF;
    if (okUtf8 && hasHighByte && ScoreDecodedWide(wutf8) <= 0) {
        // 严格 UTF-8 解码成功且确实含多字节字符：UTF-8 自校验很强（CP932/CP936 字节几乎不可能恰好合法），
        // 直接采用，避免 UTF-8 机签名被 CP936 硬解成看似“干净”的乱码中文。
        chosen = wutf8;
        bestScore = ScoreDecodedWide(wutf8);
    } else {
        if (ok932) { chosen = w932; bestScore = ScoreDecodedWide(w932); }
        if (ok936) {
            int sc = ScoreDecodedWide(w936);
            // 只有明显比 CP932 干净时才换（避免影响正常日文机签名）
            if (!chosen || sc + 5 < bestScore) { chosen = w936; bestScore = sc; }
        }
        if (okUtf8) {
            int sc = ScoreDecodedWide(wutf8);
            if (!chosen || sc + 5 < bestScore) { chosen = wutf8; bestScore = sc; }
        }
    }
    if (!chosen) {
        if (!DecodeNameCandidate(buf, CP_ACP, false, w932, _countof(w932))) return;
        chosen = w932;
    }

    wchar_t wbuf[64];
    wcsncpy_s(wbuf, _countof(wbuf), chosen, _TRUNCATE);
    // 过滤不可打印字符
    for (wchar_t* p = wbuf; *p; ++p) {
        if (*p < 0x20) *p = L' ';
    }

    if (outW && outWCap > 0) {
        wcsncpy_s(outW, (size_t)outWCap, wbuf, _TRUNCATE);
    }
    if (outUtf8 && outUtf8Cap > 0) {
        int un = ::WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, outUtf8, outUtf8Cap, nullptr, nullptr);
        if (un <= 0) outUtf8[0] = 0;
        else outUtf8[outUtf8Cap - 1] = 0;
    }
}

static void DecodeAltNameUtf8(const char* raw, UINT codePage, bool strict, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = 0;
    char buf[48];
    if (CopyTrimmedNameRaw(raw, buf, sizeof(buf)) <= 0) return;
    wchar_t wbuf[64];
    wbuf[0] = 0;
    DWORD flags = strict ? MB_ERR_INVALID_CHARS : 0;
    int wn = ::MultiByteToWideChar(codePage, flags, buf, -1, wbuf, _countof(wbuf));
    if (wn <= 0) return;
    wbuf[_countof(wbuf) - 1] = 0;
    int un = ::WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, out, cap, nullptr, nullptr);
    if (un <= 0) out[0] = 0;
    else out[cap - 1] = 0;
}

static void ReadNetName(int side, char* out, size_t cap) {
    out[0] = 0;
    char* pnet = g_pnetObject;
    if ((uintptr_t)pnet < 0x10000 || !IsReadablePtr(pnet, 0x50)) return;
    // 网络对象里的两块名字缓冲按画面左右存放：
    // +0x04 是左侧 1P，+0x24 是右侧 2P（与 SokuMods 的 g_pprofP1/g_pprofP2、SokuStreaming 的 profile1name/profile2name 一致）。
    // 主机可能是 1P 也可能是 2P，不能再按“主机固定在左”来映射。
    const char* base = pnet + (side == 0 ? 0x04 : 0x24);
    if (!IsReadablePtr(base, 32)) return;
    char tmp[33];
    memcpy(tmp, base, 32);
    tmp[32] = 0;
    strncpy_s(out, cap, tmp, _TRUNCATE);
}

static void ReadVc9StringAt(DWORD addr, char* out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = 0;
    if (!IsReadablePtr((const void*)addr, sizeof(VC9STRING))) return;
    const VC9STRING* s = reinterpret_cast<const VC9STRING*>(addr);
    const char* p = nullptr;
    if (s->res >= VC9STRING::_BUF_SIZE) {
        p = s->body.ptr;
        if (!IsReadablePtr(p, 1) || ::IsBadStringPtrA(p, 1024)) return;
        strncpy_s(out, cap, p, _TRUNCATE);
    } else {
        size_t n = 0;
        while (n + 1 < cap && n < VC9STRING::_BUF_SIZE && s->body.buf[n]) {
            out[n] = s->body.buf[n];
            ++n;
        }
        out[n] = 0;
    }
}

static void ReadProfileName(int side, char* out, size_t cap) {
    out[0] = 0;
    const DWORD addr = (side == 0 ? kAddrProfile1 : kAddrProfile2) + kOffProfileName;
    ReadVc9StringAt(addr, out, cap);
}

// 当前回放的本地文件路径保存在 CInputManager + 0x108（VC9STRING，ReadReplay 时写入）
static const DWORD kAddrInputManager = SSC_ADDR_INPUTMGR;
static const DWORD kOffInputReplayPath = 0x108;

static bool DecodeReplayPathWide(const char* raw, wchar_t* out, int cap) {
    if (!out || cap <= 0) return false;
    out[0] = 0;
    if (!raw || !raw[0]) return false;
    // 先按 UTF-8 严格解，失败再按系统 ANSI / CP932
    int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, -1, out, cap);
    if (n <= 0) n = ::MultiByteToWideChar(CP_ACP, 0, raw, -1, out, cap);
    if (n <= 0) n = ::MultiByteToWideChar(932, 0, raw, -1, out, cap);
    if (n <= 0) { out[0] = 0; return false; }
    out[cap - 1] = 0;
    return true;
}

// SokuReplays 的本地回放文件名格式：
// YY-MM-DD_HH-MM-SS_P1名(P1角色)_P2名(P2角色)_(比分_结果).rep
static bool ParseReplayNamesFromFile(wchar_t names[2][64]) {
    names[0][0] = 0;
    names[1][0] = 0;
    char rawPath[1024];
    rawPath[0] = 0;
    ReadVc9StringAt(kAddrInputManager + kOffInputReplayPath, rawPath, sizeof(rawPath));
    if (!rawPath[0]) return false;

    wchar_t pathW[1024];
    if (!DecodeReplayPathWide(rawPath, pathW, _countof(pathW))) return false;
    const wchar_t* base = pathW;
    for (const wchar_t* p = pathW; *p; ++p) {
        if (*p == L'\\' || *p == L'/') base = p + 1;
    }
    const size_t len = wcslen(base);
    // 时间前缀 "YY-MM-DD_HH-MM-SS_" 共 18 个字符
    size_t pos = 0;
    if (len >= 18 && base[2] == L'-' && base[5] == L'-' && base[8] == L'_' &&
        base[11] == L'-' && base[14] == L'-' && base[17] == L'_') {
        pos = 18;
    } else {
        return false;
    }

    auto parseOne = [&](size_t start, wchar_t* out, int cap, size_t* next) -> bool {
        size_t open = start;
        while (base[open] && base[open] != L'(') ++open;
        if (!base[open] || open == start) return false;
        size_t close = open + 1;
        while (base[close] && base[close] != L')') ++close;
        if (!base[close]) return false;
        size_t n = open - start;
        if (n >= (size_t)cap) n = (size_t)cap - 1;
        wcsncpy_s(out, (size_t)cap, base + start, n);
        out[n] = 0;
        *next = close + 1;
        return true;
    };

    size_t next = 0;
    if (!parseOne(pos, names[0], 64, &next)) return false;
    if (base[next] == L'_') ++next;
    if (!parseOne(next, names[1], 64, &next)) return false;
    return names[0][0] != 0 && names[1][0] != 0;
}

static int GetSideCharId(int side, bool isBattle, void* mgr) {
    int id = (side == 0 ? g_leftCharID : g_rightCharID);
    if (id >= 0 && id < 21) {
        if (id != 20) return id;
    }
    if (isBattle && mgr && IsReadablePtr((const char*)mgr + kOffCharIndex, 1)) {
        unsigned char ci = *reinterpret_cast<const unsigned char*>((const char*)mgr + kOffCharIndex);
        if (ci < 21) return (int)ci;
    }
    if (id >= 0 && id < 21) return id;
    return -1;
}

static void ReadSkills(void* mgr, SideSnapshot& side, int sideIndex) {
    side.slotLevel[0] = side.slotLevel[1] = side.slotLevel[2] = side.slotLevel[3] = side.slotLevel[4] = -1;
    for (int j = 0; j < 5; ++j) side.skillVariant[j] = 1;
    if (!mgr || !IsReadablePtr((const char*)mgr + kOffSkillMap, 16)) return;
    const unsigned char* map = reinterpret_cast<const unsigned char*>((const char*)mgr + kOffSkillMap);
    const unsigned char* lvls = reinterpret_cast<const unsigned char*>((const char*)mgr + 0x6A4);
#ifdef MOD_DEBUG
    static unsigned char s_lastMap[2][16] = {};
    static unsigned char s_lastLvls[2][16] = {};
    static bool s_lastInit[2] = { false, false };
    const int si = (sideIndex == 1) ? 1 : 0;
    bool changed = !s_lastInit[si] || memcmp(s_lastMap[si], map, 16) != 0 || memcmp(s_lastLvls[si], lvls, 16) != 0;
    if (changed && s_lastInit[si]) {
        memcpy(s_lastMap[si], map, 16);
        memcpy(s_lastLvls[si], lvls, 16);
        LOGF("skillMap changed: map=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X lvls=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
             map[0],map[1],map[2],map[3],map[4],map[5],map[6],map[7],map[8],map[9],map[10],map[11],map[12],map[13],map[14],map[15],
             lvls[0],lvls[1],lvls[2],lvls[3],lvls[4],lvls[5],lvls[6],lvls[7],lvls[8],lvls[9],lvls[10],lvls[11],lvls[12],lvls[13],lvls[14],lvls[15]);
    } else if (!s_lastInit[si]) {
        s_lastInit[si] = true;
        memcpy(s_lastMap[si], map, 16);
        memcpy(s_lastLvls[si], lvls, 16);
        LOGF("skillMap initial: map=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X lvls=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
             map[0],map[1],map[2],map[3],map[4],map[5],map[6],map[7],map[8],map[9],map[10],map[11],map[12],map[13],map[14],map[15],
             lvls[0],lvls[1],lvls[2],lvls[3],lvls[4],lvls[5],lvls[6],lvls[7],lvls[8],lvls[9],lvls[10],lvls[11],lvls[12],lvls[13],lvls[14],lvls[15]);
    }
#endif
    const int count = (side.moveCount >= 4 && side.moveCount <= 5) ? side.moveCount : 4;
    for (int i = 0; i < 16; ++i) {
        unsigned char b = map[i];
        bool notUsed = (b & 0x80) != 0;
        int level = b & 0x7F;
        if (notUsed) continue;
        if (level <= 0 || level > 10) continue;
        int slot = i % count;
        side.slotLevel[slot] = level; // 与 SokuStreaming 的 key 升序覆盖一致（后者覆盖前者）
        const int variant = i / count + 1;
        if (variant >= 1 && variant <= 3) side.skillVariant[slot] = variant;
    }
    LOG_ONCE(skillmap_dump, "skillMap raw left? first bytes: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
             map[0], map[1], map[2], map[3], map[4], map[5], map[6], map[7],
             map[8], map[9], map[10], map[11], map[12], map[13], map[14], map[15]);
}

// 读取 SokuLib::Dequeue<unsigned short>（T** data，每块 8 个元素）
static int ReadDeckDequeue(void* mgr, DWORD off, unsigned short* out, int maxOut) {
    if (!mgr || !out || maxOut <= 0) return 0;
    const char* base = reinterpret_cast<const char*>(mgr) + off;
    if (!IsReadablePtr(base, 0x14)) return 0;
    int chunkSize = *reinterpret_cast<const int*>(base + 8);
    int counter = *reinterpret_cast<const int*>(base + 12);
    int size = *reinterpret_cast<const int*>(base + 16);
    void* const* data = *reinterpret_cast<void* const* const*>(base + 4);
    if (!data || chunkSize <= 0 || chunkSize > 32 || size < 0 || size > 40) return 0;
    if (!IsReadablePtr(data, (size_t)chunkSize * sizeof(void*))) return 0;
    int n = 0;
    for (int i = 0; i < size && n < maxOut; ++i) {
        int pos = counter + i;
        if (pos < 0) continue;
        int chunk = (pos >> 3) % chunkSize;
        int idx = pos & 7;
        void* bucket = data[chunk];
        if (!bucket || !IsReadablePtr(bucket, 8 * sizeof(unsigned short))) continue;
        out[n++] = reinterpret_cast<const unsigned short*>(bucket)[idx];
    }
    return n;
}

static int ReadHandCards(void* mgr, unsigned short* out, int maxOut) {
    if (!mgr || !out || maxOut <= 0) return 0;
    const char* h = reinterpret_cast<const char*>(mgr) + kOffHand;
    if (!IsReadablePtr(h, 0x28)) return 0;
    void* const* base = *reinterpret_cast<void* const* const*>(h + 4);
    int maxCards = *reinterpret_cast<const int*>(h + 8);
    int selected = *reinterpret_cast<const int*>(h + 12);
    // 手牌数量在 cardCount2（0x5F8，h+0x10）；h+0x20 是无关字段
    int count = *reinterpret_cast<const int*>(h + 0x10);
    if (count <= 0 || count > 8) count = (int)(unsigned char)*reinterpret_cast<const unsigned char*>((const char*)mgr + 0x5E6);
    if (!base || maxCards <= 0 || maxCards > 8 || count < 0 || count > 8) return 0;
    if (!IsReadablePtr(base, (size_t)maxCards * sizeof(void*))) return 0;
    int n = 0;
    for (int i = 0; i < count && n < maxOut; ++i) {
        int idx = (i + selected) % maxCards;
        if (idx < 0) continue;
        const void* card = base[idx];
        if (!card || !IsReadablePtr(card, 4)) continue;
        out[n++] = *reinterpret_cast<const unsigned short*>(card);
    }
    return n;
}

static void ReadDeck(void* mgr, SideSnapshot& side, int sideIndex) {
    memset(side.deck, 0, sizeof(side.deck));
    memset(side.deckState, 0, sizeof(side.deckState));

    const unsigned scene = g_sceneIdNew;
    const bool inBattle = (scene == 5 || scene == 13 || scene == 14 || scene == 15);
    // 非战斗场景（选人/菜单）不沿用上一局残留的手牌/已消耗状态，整副牌组都按未使用高亮展示
    if (!inBattle) mgr = nullptr;

    unsigned short copyCards[24], remCards[24], handCards[8];
    memset(copyCards, 0, sizeof(copyCards));
    memset(remCards, 0, sizeof(remCards));
    memset(handCards, 0, sizeof(handCards));
    int nCopy = 0, nRem = 0, nHand = 0;
    if (mgr) {
        nCopy = ReadDeckDequeue(mgr, kOffDeckCopy, copyCards, 24);
        nRem = ReadDeckDequeue(mgr, kOffDeckRemain, remCards, 24);
        nHand = ReadHandCards(mgr, handCards, 8);
    }

#ifdef MOD_DEBUG
    static int s_lastCopy[2] = { -1, -1 }, s_lastRem[2] = { -1, -1 }, s_lastHand[2] = { -1, -1 };
    static int s_logCount[2] = { 0, 0 };
    if (mgr && sideIndex >= 0 && sideIndex < 2 &&
        (nCopy != s_lastCopy[sideIndex] || nRem != s_lastRem[sideIndex] || nHand != s_lastHand[sideIndex]) &&
        s_logCount[sideIndex] < 8) {
        s_lastCopy[sideIndex] = nCopy;
        s_lastRem[sideIndex] = nRem;
        s_lastHand[sideIndex] = nHand;
        ++s_logCount[sideIndex];
        const char* h = reinterpret_cast<const char*>(mgr) + kOffHand;
        int handMax = IsReadablePtr(h, 0x28) ? *reinterpret_cast<const int*>(h + 8) : -1;
        int selected = IsReadablePtr(h, 0x28) ? *reinterpret_cast<const int*>(h + 12) : -1;
        int handSize = IsReadablePtr(h, 0x28) ? *reinterpret_cast<const int*>(h + 0x10) : -1;
        int handCount = IsReadablePtr(h, 0x28) ? *reinterpret_cast<const int*>(h + 0x20) : -1;
        int cardCount = IsReadablePtr((const char*)mgr + kOffCardCount, 1)
                            ? (int)*reinterpret_cast<const unsigned char*>((const char*)mgr + kOffCardCount) : -1;
        LOGF("deck[%d]: scene=%u copy=%d rem=%d hand=%d handMax=%d selected=%d handSize=%d handCount=%d cardCount=%d",
             sideIndex, g_sceneIdNew, nCopy, nRem, nHand, handMax, selected, handSize, handCount, cardCount);
        char buf[512]; int pos = 0;
        for (int i = 0; i < nCopy && pos < (int)sizeof(buf) - 8; ++i) pos += snprintf(buf + pos, sizeof(buf) - pos, "%u ", copyCards[i]);
        buf[pos] = 0; LOGF("deck[%d] copy: %s", sideIndex, buf);
        pos = 0;
        for (int i = 0; i < nRem && pos < (int)sizeof(buf) - 8; ++i) pos += snprintf(buf + pos, sizeof(buf) - pos, "%u ", remCards[i]);
        buf[pos] = 0; LOGF("deck[%d] rem: %s", sideIndex, buf);
        pos = 0;
        for (int i = 0; i < nHand && pos < (int)sizeof(buf) - 8; ++i) pos += snprintf(buf + pos, sizeof(buf) - pos, "%u ", handCards[i]);
        buf[pos] = 0; LOGF("deck[%d] hand: %s", sideIndex, buf);
    }
#endif

    // Profile 中当前角色的默认 20 张卡组：战斗牌组读不到时兜底，也用于判断已消耗的卡
    unsigned short profCards[24];
    memset(profCards, 0, sizeof(profCards));
    int nProf = 0;
    if (side.charId >= 0 && side.charId < 20) {
        const DWORD base = (sideIndex == 0 ? kAddrProfile1 : kAddrProfile2);
        const DWORD off = 0x1AC + (DWORD)((side.charId * 4) * 0x14); // cards[charId][0]
        nProf = ReadDeckDequeue(reinterpret_cast<void*>(base), off, profCards, 24);
    }
    unsigned short full[20];
    int nFull = 0;
    if (nCopy == 20) {
        for (int i = 0; i < 20; ++i) full[i] = copyCards[i];
        nFull = 20;
    } else if (nProf == 20) {
        for (int i = 0; i < 20; ++i) full[i] = profCards[i];
        nFull = 20;
    }

    const bool haveBattleCards = (nHand > 0 || nRem > 0 || nCopy > 0);

    // 展示顺序与 SokuStreaming 一致：手牌（黄框）→ 牌库剩余 → 已消耗（变暗）
    int outN = 0;
    auto addCard = [&](unsigned short id, unsigned char st) {
        if (outN < 20) {
            side.deck[outN] = id;
            side.deckState[outN] = st;
            ++outN;
        }
    };

    if (nFull == 20) {
        bool taken[20] = { false };
        int handIdx[8], nH = 0;
        int remIdx[20], nR = 0;
        for (int i = 0; i < nHand; ++i) {
            for (int j = 0; j < 20; ++j) {
                if (!taken[j] && full[j] == handCards[i]) {
                    taken[j] = true;
                    handIdx[nH++] = j;
                    break;
                }
            }
        }
        for (int i = 0; i < nRem; ++i) {
            for (int j = 0; j < 20; ++j) {
                if (!taken[j] && full[j] == remCards[i]) {
                    taken[j] = true;
                    remIdx[nR++] = j;
                    break;
                }
            }
        }
        for (int i = 0; i < nH; ++i) addCard(full[handIdx[i]], 2);
        if (nRem > 0) {
            for (int i = 0; i < nR; ++i) addCard(full[remIdx[i]], 1);
        } else if (nHand == 0) {
            // 没读到任何战斗牌（nRem=0 且 nHand=0）：整副按“还在牌库”展示（含直接跳转开局/选人兜底）
            for (int j = 0; j < 20; ++j) {
                if (!taken[j]) { addCard(full[j], 1); taken[j] = true; }
            }
        }
        // 剩余未被手牌/牌库占用的卡 = 已消耗（含“牌库已空但读到了手牌”的情况）
        for (int j = 0; j < 20; ++j) {
            if (!taken[j]) addCard(full[j], 3);
        }
    } else {
        for (int i = 0; i < nHand; ++i) addCard(handCards[i], 2);
        for (int i = 0; i < nRem; ++i) addCard(remCards[i], 1);
    }

    // 直接跳转开局（没有读到战斗手牌/牌库）时，前 5 张作为手牌黄框展示
    if (nHand == 0 && !haveBattleCards && nFull == 20 && outN == 20 && inBattle) {
        for (int i = 0; i < 5; ++i) side.deckState[i] = 2;
    }
}


#ifdef MOD_DEBUG
static char s_testNames[2][160];
static bool s_testNamesLoaded = false;
static void ApplyTestNames(SideSnapshot* sides[2]) {
    if (!s_testNamesLoaded) {
        s_testNamesLoaded = true;
        char buf[512] = "";
        DWORD n = ::GetEnvironmentVariableA("SSC_TEST_NAMES", buf, sizeof(buf));
        if (n > 0 && n < sizeof(buf) && strchr(buf, '|')) {
            const char* bar = strchr(buf, '|');
            size_t l = (size_t)(bar - buf);
            if (l >= sizeof(s_testNames[0])) l = sizeof(s_testNames[0]) - 1;
            memcpy(s_testNames[0], buf, l); s_testNames[0][l] = 0;
            strncpy_s(s_testNames[1], bar + 1, _TRUNCATE);
        }
    }
    for (int i = 0; i < 2; ++i) {
        if (!s_testNames[i][0]) continue;
        strncpy_s(sides[i]->nameUtf8, s_testNames[i], _TRUNCATE);
        ::MultiByteToWideChar(CP_UTF8, 0, s_testNames[i], -1, sides[i]->name, _countof(sides[i]->name));
        sides[i]->name[_countof(sides[i]->name) - 1] = 0;
    }
}
static void ApplyTestSkills(SideSnapshot* sides[2]) {
    static int s_testLv[2][5];
    static bool s_loaded = false;
    if (!s_loaded) {
        s_loaded = true;
        char buf[256] = "";
        DWORD n = ::GetEnvironmentVariableA("SSC_TEST_SKILLS", buf, sizeof(buf));
        if (n > 0 && n < sizeof(buf)) {
            char* bar = strchr(buf, '|');
            if (bar) {
                *bar = 0;
                const char* parts[2] = { buf, bar + 1 };
                for (int side = 0; side < 2; ++side) {
                    const char* p = parts[side];
                    for (int j = 0; j < 5 && p && *p; ++j) {
                        int v = atoi(p);
                        if (v < 0) v = 0;
                        if (v > 4) v = 4;
                        s_testLv[side][j] = v;
                        const char* comma = strchr(p, ',');
                        p = comma ? comma + 1 : nullptr;
                    }
                }
            }
        }
    }
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 5; ++j) {
            if (s_testLv[i][j] > 0) sides[i]->slotLevel[j] = s_testLv[i][j];
        }
    }
}
#endif
static MatchSnapshot s_snapshot;

static void SampleStateImpl(MatchSnapshot& s) {
    memset(&s, 0, sizeof(s));
    s.left.charId = -1;
    s.right.charId = -1;
    s.left.slotLevel[0] = s.left.slotLevel[1] = s.left.slotLevel[2] = s.left.slotLevel[3] = s.left.slotLevel[4] = -1;
    s.right.slotLevel[0] = s.right.slotLevel[1] = s.right.slotLevel[2] = s.right.slotLevel[3] = s.right.slotLevel[4] = -1;
    for (int j = 0; j < 5; ++j) { s.left.skillVariant[j] = 1; s.right.skillVariant[j] = 1; }

    const unsigned scene = g_sceneIdNew;
    s.sceneId = scene;

    const bool isSelectOffline = (scene == SWRSSCENE_SELECT);   // 3
    const bool isSelectNet = (scene == SWRSSCENE_SELECTSV || scene == SWRSSCENE_SELECTCL); // 8/9
    const bool isBattleScene = (scene == SWRSSCENE_BATTLE || scene == SWRSSCENE_BATTLESV ||
                                scene == SWRSSCENE_BATTLECL || scene == SWRSSCENE_BATTLEWATCH); // 5/13/14/15
    s.isSelect = isSelectOffline || isSelectNet;
    s.isBattle = isBattleScene;

    // 刚打完一局回到选角色界面时，允许一次立即刷新等级分（否则同一人 3 分钟内不重复查询）
    static bool s_wasInRealBattle = false;
    const bool isReplayOrWatch = (g_subMode == SWRSSUBMODE_REPLAY) || (g_mainMode == SWRSMODE_VSWATCH) ||
                                 (scene == SWRSSCENE_BATTLEWATCH);
    if (isBattleScene && !isReplayOrWatch) {
        s_wasInRealBattle = true;
    } else if (s.isSelect && s_wasInRealBattle) {
        s_wasInRealBattle = false;
        Rating_NotifyMatchEnded();
    }

    if (isSelectNet) s.visible = g_cfg.showInSelect != 0;
    else if (isSelectOffline) s.visible = g_cfg.showInSelect != 0;
    else if (isBattleScene) {
        bool replayOrWatch = (g_subMode == SWRSSUBMODE_REPLAY) || (g_mainMode == SWRSMODE_VSWATCH) ||
                             (scene == SWRSSCENE_BATTLEWATCH);
        s.visible = replayOrWatch ? (g_cfg.showInReplay != 0) : true;
    } else {
        s.visible = false;
    }

    // 名字：联机/观战优先读联机 profile 名；回放文件本身不保存机签名，回放用本地 P1/P2 Profile 名兜底；
    // 本地对战优先读本地 profile 名。
    // 两侧都保留候选编码：部分中文客户端机签实际是 CP936/UTF-8 字节，按 CP932 硬解会变乱码导致评分查不到。
    const bool isReplay = (g_subMode == SWRSSUBMODE_REPLAY);
    const bool useNetNamesFirst = !isReplay &&
                                  (g_mainMode == SWRSMODE_VSWATCH ||
                                   g_mainMode == SWRSMODE_VSSERVER ||
                                   g_mainMode == SWRSMODE_VSCLIENT);
    wchar_t replayNamesW[2][64] = {{0},{0}};
    const bool hasReplayNames = isReplay && ParseReplayNamesFromFile(replayNamesW);
#ifdef MOD_DEBUG
    LOG_ONCE(replay_names_parsed, "replay names parsed=%d p1='%ls' p2='%ls'", hasReplayNames ? 1 : 0, replayNamesW[0], replayNamesW[1]);
#endif
    auto rawHasContent = [](const char* s) -> bool {
        if (!s) return false;
        for (; *s; ++s) {
            unsigned char c = (unsigned char)*s;
            if (c > 0x20) return true;
        }
        return false;
    };
    char nameBytes[2][48];
    char netRawAll[2][48] = {{0},{0}};
    char profRawAll[2][48] = {{0},{0}};
    for (int side = 0; side < 2; ++side) {
        nameBytes[side][0] = 0;
        ReadNetName(side, netRawAll[side], sizeof(netRawAll[side]));
        ReadProfileName(side, profRawAll[side], sizeof(profRawAll[side]));
        const bool netOk = rawHasContent(netRawAll[side]);
        const bool profOk = rawHasContent(profRawAll[side]);
        const char* chosen = netRawAll[side];
        if (useNetNamesFirst) {
            chosen = netOk ? netRawAll[side] : (profOk ? profRawAll[side] : netRawAll[side]);
        } else {
            chosen = profOk ? profRawAll[side] : (netOk ? netRawAll[side] : profRawAll[side]);
        }
        strncpy_s(nameBytes[side], chosen, _TRUNCATE);
    }
#ifdef MOD_DEBUG
    {
        static char s_lastDbg[2][160] = {{0},{0}};
        if (strcmp(s_lastDbg[0], nameBytes[0]) != 0 || strcmp(s_lastDbg[1], nameBytes[1]) != 0) {
            strncpy_s(s_lastDbg[0], nameBytes[0], _TRUNCATE);
            strncpy_s(s_lastDbg[1], nameBytes[1], _TRUNCATE);
            LOGF("names scene=%u main=%lu sub=%lu netFirst=%d | net0='%s' net1='%s' | prof0='%s' prof1='%s' | chosen0='%s' chosen1='%s'",
                 scene, (unsigned long)g_mainMode, (unsigned long)g_subMode, useNetNamesFirst ? 1 : 0,
                 netRawAll[0], netRawAll[1], profRawAll[0], profRawAll[1], nameBytes[0], nameBytes[1]);
        }
    }
#endif

    // 角色与技能（仅对战场景读取 CharacterManager）
    void* mgr[2] = { nullptr, nullptr };
    bool hasBattleMgr = false;
    void* bm = g_pbattleMgr;
    if (isBattleScene && (uintptr_t)bm > 0x10000 && IsReadablePtr((const char*)bm + kOffBattleLeftMgr, 8)) {
        void* lm = *reinterpret_cast<void**>((char*)bm + kOffBattleLeftMgr);
        void* rm = *reinterpret_cast<void**>((char*)bm + kOffBattleRightMgr);
        if ((uintptr_t)lm > 0x10000 && IsReadablePtr(lm, kOffSkillMap + 16)) mgr[0] = lm;
        if ((uintptr_t)rm > 0x10000 && IsReadablePtr(rm, kOffSkillMap + 16)) mgr[1] = rm;
        hasBattleMgr = (mgr[0] != nullptr || mgr[1] != nullptr);
    }

    SideSnapshot* sides[2] = { &s.left, &s.right };
    for (int side = 0; side < 2; ++side) {
        if (hasReplayNames && replayNamesW[side][0]) {
            wcsncpy_s(sides[side]->name, _countof(sides[side]->name), replayNamesW[side], _TRUNCATE);
            int un = ::WideCharToMultiByte(CP_UTF8, 0, replayNamesW[side], -1,
                                           sides[side]->nameUtf8, _countof(sides[side]->nameUtf8), nullptr, nullptr);
            if (un <= 0) sides[side]->nameUtf8[0] = 0;
            else sides[side]->nameUtf8[_countof(sides[side]->nameUtf8) - 1] = 0;
            sides[side]->nameAlt1Utf8[0] = 0;
            sides[side]->nameAlt2Utf8[0] = 0;
        } else {
            State_DecodeGameName(nameBytes[side], sides[side]->name, _countof(sides[side]->name),
                                 sides[side]->nameUtf8, _countof(sides[side]->nameUtf8));
            DecodeAltNameUtf8(nameBytes[side], 936, false, sides[side]->nameAlt1Utf8, _countof(sides[side]->nameAlt1Utf8));
            DecodeAltNameUtf8(nameBytes[side], CP_UTF8, true, sides[side]->nameAlt2Utf8, _countof(sides[side]->nameAlt2Utf8));
            if (strcmp(sides[side]->nameAlt1Utf8, sides[side]->nameUtf8) == 0) sides[side]->nameAlt1Utf8[0] = 0;
            if (strcmp(sides[side]->nameAlt2Utf8, sides[side]->nameUtf8) == 0 ||
                (sides[side]->nameAlt1Utf8[0] && strcmp(sides[side]->nameAlt2Utf8, sides[side]->nameAlt1Utf8) == 0)) {
                sides[side]->nameAlt2Utf8[0] = 0;
            }
        }
        sides[side]->charId = GetSideCharId(side, isBattleScene, mgr[side]);
        const CharInfo* info = State_GetCharInfo(sides[side]->charId);
        sides[side]->moveCount = info ? info->moveCount : 4;
        if (hasBattleMgr) ReadSkills(mgr[side], *sides[side], side);
        ReadDeck(mgr[side], *sides[side], side);
    }
#ifdef MOD_DEBUG
    ApplyTestNames(sides);
    ApplyTestSkills(sides);
#endif

    LOG_ONCE(scene_sample, "first sample: scene=%u select=%d battle=%d visible=%d",
             scene, s.isSelect ? 1 : 0, s.isBattle ? 1 : 0, s.visible ? 1 : 0);
}

static void ResetSnapshotSafe(MatchSnapshot& s) {
    memset(&s, 0, sizeof(s));
    s.left.charId = -1;
    s.right.charId = -1;
    for (int j = 0; j < 5; ++j) {
        s.left.slotLevel[j] = s.right.slotLevel[j] = -1;
        s.left.skillVariant[j] = s.right.skillVariant[j] = 1;
    }
}

static int StateSehFilter(EXCEPTION_POINTERS* ep) {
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
        LOGF("SEH state-sample code=0x%08lX addr=%p", (unsigned long)code, addr);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

const MatchSnapshot& State_Sample() {
    __try {
        SampleStateImpl(s_snapshot);
    } __except (StateSehFilter(GetExceptionInformation())) {
        // 游戏在网络切换/回合结束释放对象时，采样撞到失效指针也不能让进程崩溃
        ResetSnapshotSafe(s_snapshot);
    }
    return s_snapshot;
}