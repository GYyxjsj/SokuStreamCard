// tests/test_winhttp_timeout.cpp — 小实验：WinHTTP 500ms 超时对“延迟响应”的本地 HTTP 服务是否生效
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#pragma comment(lib, "winhttp.lib")

int main() {
    ::WinHttpSetTimeouts(nullptr, 500, 500, 500, 500); // 默认值
    HINTERNET hs = ::WinHttpOpen(L"t/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    BOOL ok = ::WinHttpSetTimeouts(hs, 500, 500, 500, 500);
    printf("settimeouts=%d err=%lu\n", ok, ::GetLastError());
#ifdef WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT
    printf("WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT defined=%d\n", (int)WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT);
#endif
    DWORD v = 500;
    BOOL o1 = ::WinHttpSetOption(hs, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &v, sizeof(v));
    printf("setoption(RECEIVE_RESPONSE_TIMEOUT=%d,%lu)=%d err=%lu\n", (int)WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, (unsigned long)v, o1, ::GetLastError());
    HINTERNET hc = ::WinHttpConnect(hs, L"10.255.255.1", 81, 0);
    BOOL t1 = ::WinHttpSetTimeouts(hc, 500, 500, 500, 500);
    printf("settimeouts(conn)=%d err=%lu\n", t1, ::GetLastError());
    HINTERNET hr = ::WinHttpOpenRequest(hc, L"POST", L"/api/v1/ratings/players", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    BOOL t2 = ::WinHttpSetTimeouts(hr, 500, 500, 500, 500);
    printf("settimeouts(req)=%d err=%lu\n", t2, ::GetLastError());
    BOOL o2 = ::WinHttpSetOption(hr, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &v, sizeof(v));
    printf("setoption(req, RECEIVE_RESPONSE_TIMEOUT)=%d err=%lu\n", o2, ::GetLastError());
    const char* body = "{\"names\":[\"slow\"]}";
    ULONGLONG t0 = ::GetTickCount64();
    BOOL sent = ::WinHttpSendRequest(hr, L"Content-Type: application/json\r\n", (DWORD)-1L, (LPVOID)body, (DWORD)strlen(body), (DWORD)strlen(body), 0);
    printf("send=%d err=%lu t=%llu\n", sent, ::GetLastError(), (unsigned long long)(::GetTickCount64() - t0));
    BOOL recv = ::WinHttpReceiveResponse(hr, nullptr);
    printf("recv=%d err=%lu t=%llu\n", recv, ::GetLastError(), (unsigned long long)(::GetTickCount64() - t0));
    if (hr) ::WinHttpCloseHandle(hr);
    if (hc) ::WinHttpCloseHandle(hc);
    if (hs) ::WinHttpCloseHandle(hs);
    return 0;
}