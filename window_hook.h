#pragma once

#include "common.h"

// 安装窗口/IAT/D3D9 钩子（在 Initialize 中调用）
bool WindowHook_Install();

// 卸载/停止（仅用于热卸载尝试；正常进程退出直接回收）
void WindowHook_Shutdown();