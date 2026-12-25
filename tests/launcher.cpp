// tests/launcher.cpp — 极简启动器：在 CRT/堆初始化之前占住 0x00890000..0x008B0000（模拟游戏全局地址），
// 然后加载 test_logic.dll 并调用 RunLogicTests。
// 编译：cl /c /O2 /GS- launcher.cpp 然后 link /NODEFAULTLIB /ENTRY:entry /SUBSYSTEM:CONSOLE launcher.obj kernel32.lib
#include <windows.h>

extern "C" int __stdcall entry() {
    void* r = ::VirtualAlloc((LPVOID)0x00890000, 0x20000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    const int ok = (r == (void*)0x00890000) ? 1 : 0;
    int rc = 3;
    HMODULE h = ::LoadLibraryW(L"test_logic.dll");
    if (h) {
        typedef int (*RunFn)(int);
        RunFn fn = reinterpret_cast<RunFn>(::GetProcAddress(h, "RunLogicTests"));
        if (fn) rc = fn(ok);
    } else {
        ::MessageBoxA(nullptr, "LoadLibrary(test_logic.dll) failed", "test launcher", MB_OK);
    }
    return rc;
}