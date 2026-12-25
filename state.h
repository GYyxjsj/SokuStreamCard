#pragma once

#include "common.h"

struct CharInfo {
    const wchar_t* name;   // 中文角色名
    const wchar_t* shortName;
    const wchar_t* assetName; // SokuStreaming static/img/characters/<name>.png
    const wchar_t* skillPrefix; // SokuStreaming static/img/cards/<name>/<prefix><move>bc1.png
    DWORD color;           // 角色主题色 0xRRGGBB
    int moveCount;
    int moves[5];          // 与 SokuStreaming/updateOverlay.js 的 slot 顺序一致
};

struct SideSnapshot {
    wchar_t name[64];      // 解码后的显示名
    char nameUtf8[160];    // 用于评分接口的 UTF-8 名字（主候选：CP932）
    char nameAlt1Utf8[160]; // 备用候选：CP936（中文客户端名字）
    char nameAlt2Utf8[160]; // 备用候选：UTF-8（th123intl 等）
    int charId;            // 0-20，-1 未知
    int moveCount;
    int slotLevel[5];      // -1 = 未使用/未知
    int skillVariant[5];   // 每个必杀槽当前选用的技能卡变体 1..3（对应 bc1/bc2/bc3）
    unsigned short deck[20]; // 20 张卡组卡牌 ID（0=空位）
    unsigned char deckState[20]; // 0=空/未知，1=牌库，2=手牌，3=已使用
};

struct MatchSnapshot {
    bool visible;          // 当前场景是否允许显示卡片
    bool isSelect;         // 选人界面
    bool isBattle;         // 对战/观战/回放
    unsigned sceneId;
    SideSnapshot left;
    SideSnapshot right;
};

const CharInfo* State_GetCharInfo(int charId);
const MatchSnapshot& State_Sample();

// 从游戏内存读取名字并转换为 UTF-16/UTF-8（供其他地方复用）
void State_DecodeGameName(const char* raw, wchar_t* outW, int outWCap, char* outUtf8, int outUtf8Cap);