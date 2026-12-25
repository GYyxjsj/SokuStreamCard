#pragma once

#include "common.h"

struct Config {
    // [Display]
    int borderlessFullscreen;
    int minSideWidthPx;
    int showInSelect;
    int showInReplay;
    int cardOpacity;
    // [Card]
    int showSkillLevels;
    int showRating;
    // [Font]
    wchar_t faceName[128];
    float fontScale;
    // [Rating]
    int ratingEnabled;
    int apiTimeoutMs;
    int cacheSeconds;
};

extern Config g_cfg;

void Config_Load(HMODULE hMyModule);
const wchar_t* Config_GetDirW();