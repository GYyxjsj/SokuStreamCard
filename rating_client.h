#pragma once

#include "common.h"

struct RatingInfo {
    bool found;
    bool pending;
    double rating;
    double rd;
    char displayName[160]; // 接口命中时返回的玩家名（UTF-8），优先用于卡片显示
};

struct RatingSnapshot {
    RatingInfo left;
    RatingInfo right;
    bool predictionValid;
    double leftWin;
    double leftLose;
    double rightWin;
    double rightLose;
};

void Rating_Init();
void Rating_Shutdown();

// 由渲染线程每帧调用；名字相同不会触发新请求（内部去重/缓存）。
// 每个名字可附带备用编码候选（CP932 / CP936 / UTF-8），任一候选在接口命中即可显示该侧评分。
void Rating_PresentNames(const char* leftUtf8, const char* rightUtf8);
void Rating_PresentNamesEx(const char* left0, const char* left1, const char* left2,
                           const char* right0, const char* right1, const char* right2);
// 刚打完一局回到选人界面时调用：允许立即重新查询一次双方等级分
void Rating_NotifyMatchEnded();

void Rating_GetSnapshot(RatingSnapshot* out);