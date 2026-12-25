#pragma once

#include "common.h"
#include "state.h"
#include "rating_client.h"
#include "config.h"

// 设备 Reset 时释放缓存的文字纹理
void CardRenderer_OnDeviceReset();

// 在合成时调用：在主画面居中 4:3 区域之外的左右黑区绘制卡片。
// clientToBackbuffer：客户区像素→后缓冲像素的换算系数（= 后缓冲宽/客户区宽）。窗口被 DWM 拉伸时后缓冲
// 比客户区小（全屏/拖大窗口时 <1），minSideWidthPx 这类“屏幕上多少像素”的阈值要乘上它再比较。
void CardRenderer_Draw(IDirect3DDevice9* dev, int fullW, int fullH, const RECT& content,
                       float clientToBackbuffer,
                       const MatchSnapshot& ms, const RatingSnapshot& rs, const Config& cfg);