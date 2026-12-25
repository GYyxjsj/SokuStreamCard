// tests/include/swrs.h — 仅供单元测试（/I tests\include 优先于 SokuMods-dev）：原样引入真实 swrs.h，
// 再把 state.cpp 用到的几个全局地址重定位到测试进程里 VirtualAlloc 出来的 0x30000000 区间，
// 以便在测试进程里构造假的游戏内存并驱动 State_Sample()。（产品构建不会用到这个文件。）
#pragma once
#include "swrs_orig.h"

// 重定位基准：原 0x00890000 区间 -> 0x30000000（映射关系 new = 0x30000000 + (old - 0x00890000)）
#undef ADDR_BATTLE_MANAGER
#define ADDR_BATTLE_MANAGER 0x300085E4
#undef ADDR_COMM_MODE
#define ADDR_COMM_MODE 0x30008690
#undef ADDR_SUB_MODE
#define ADDR_SUB_MODE 0x30008688
#undef ADDR_SCENE_ID_NEW
#define ADDR_SCENE_ID_NEW 0x30010040
#undef ADDR_PNETOBJECT
#define ADDR_PNETOBJECT 0x300086A0
#undef ADDR_LCHARID
#define ADDR_LCHARID 0x30009D10
#undef ADDR_RCHARID
#define ADDR_RCHARID 0x30009D30

#define SSC_ADDR_PROFILE1 0x30008868
#define SSC_ADDR_PROFILE2 0x30009054
#define SSC_ADDR_INPUTMGR 0x30008718
#define SSC_TEST_MEM_BASE 0x30000000