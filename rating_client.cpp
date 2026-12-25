#include "rating_client.h"
#include "config.h"

#include <winhttp.h>
#include <math.h>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

#pragma comment(lib, "winhttp.lib")

static const wchar_t kApiHost[] = L"soku.cleista.cc";
static const wchar_t kApiPath[] = L"/api/v1/ratings/players";

struct PublishedState {
    RatingSnapshot snap;
    char names[2][3][160];
    ULONGLONG lastAttemptTick;
    bool hasAttempt;
    bool inFlight;
};

static CRITICAL_SECTION s_cs;
static bool s_csInit = false;
static HANDLE s_event = nullptr;
static HANDLE s_thread = nullptr;
static volatile bool s_stop = false;

static char s_desired[2][3][160];
static bool s_hasDesired = false;

static PublishedState s_pub;

struct NameCacheEntry {
    char cands[3][160];
    RatingInfo info;
    ULONGLONG tick;
};
static std::vector<NameCacheEntry> s_nameCache; // 仅 worker 线程访问
static volatile bool s_forceRefresh = false;    // 打完一局回选人：允许立即重新查询

static ULONGLONG NowMs() { return ::GetTickCount64(); }

static bool SameCandidates(const char a[2][3][160], const char b[2][3][160]) {
    for (int side = 0; side < 2; ++side) {
        for (int k = 0; k < 3; ++k) {
            if (strcmp(a[side][k], b[side][k]) != 0) return false;
        }
    }
    return true;
}

static bool SameSideCandidates(const char a[3][160], const char b[3][160]) {
    for (int k = 0; k < 3; ++k) {
        if (strcmp(a[k], b[k]) != 0) return false;
    }
    return true;
}

static bool CacheLookup(const char cands[3][160], ULONGLONG now, ULONGLONG ttlMs, RatingInfo* out) {
    if (!out) return false;
    bool any = false;
    for (int k = 0; k < 3; ++k) if (cands[k][0]) any = true;
    if (!any) {
        // 没有名字的一侧直接视为 N/A，不需要发请求
        memset(out, 0, sizeof(*out));
        return true;
    }
    for (const auto& e : s_nameCache) {
        if (!SameSideCandidates(e.cands, cands)) continue;
        if (now - e.tick < ttlMs) {
            *out = e.info;
            return true;
        }
    }
    return false;
}

static void CacheStore(const char cands[3][160], const RatingInfo& info, ULONGLONG now) {
    for (auto& e : s_nameCache) {
        if (SameSideCandidates(e.cands, cands)) {
            e.info = info;
            e.info.pending = false;
            e.tick = now;
            return;
        }
    }
    NameCacheEntry e;
    memset(&e, 0, sizeof(e));
    memcpy(e.cands, cands, sizeof(e.cands));
    e.info = info;
    e.info.pending = false;
    e.tick = now;
    s_nameCache.push_back(e);
}

static void ResetSnapshotLocked() {
    memset(&s_pub.snap, 0, sizeof(s_pub.snap));
    s_pub.hasAttempt = false;
    s_pub.inFlight = false;
    memset(s_pub.names, 0, sizeof(s_pub.names));
}

// 等级分预期分差（Elo / Bradley-Terry 期望胜率，固定 K=20）：
//   p = 1 / (1 + 10^((r_opp - r_self) / 400))
//   赢：+K * (1 - p)    输：-K * p
// 同等水平约 ±10 分，稍强一方赢约 +8~9、输约 -11~12，符合常见对局加减分幅度。
static const double kPredictionK = 20.0;

static void ComputePrediction(RatingInfo& self, RatingInfo& opp, double* outWin, double* outLose) {
    *outWin = 0.0;
    *outLose = 0.0;
    if (!self.found || !opp.found) return;
    double p = 1.0 / (1.0 + pow(10.0, (opp.rating - self.rating) / 400.0));
    if (p < 1e-6) p = 1e-6;
    if (p > 1.0 - 1e-6) p = 1.0 - 1e-6;
    *outWin = kPredictionK * (1.0 - p);
    *outLose = kPredictionK * p;
}

struct WinHttpHandle {
    HINTERNET h = nullptr;
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET v) : h(v) {}
    ~WinHttpHandle() { if (h) { ::WinHttpCloseHandle(h); h = nullptr; } }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

struct CriticalSectionLock {
    CRITICAL_SECTION* cs;
    explicit CriticalSectionLock(CRITICAL_SECTION* c) : cs(c) { ::EnterCriticalSection(cs); }
    ~CriticalSectionLock() { ::LeaveCriticalSection(cs); }
    CriticalSectionLock(const CriticalSectionLock&) = delete;
    CriticalSectionLock& operator=(const CriticalSectionLock&) = delete;
};

static std::string ReadHttpResponse(HINTERNET hRequest, DWORD timeoutMs) {
    std::string out;
    DWORD available = 0;
    const DWORD maxBytes = 262144;
    while (::WinHttpQueryDataAvailable(hRequest, &available) && available > 0) {
        if (out.size() >= maxBytes) break;
        DWORD toRead = available;
        if (out.size() + toRead > maxBytes) toRead = maxBytes - (DWORD)out.size();
        std::vector<char> buf(toRead);
        DWORD read = 0;
        if (!::WinHttpReadData(hRequest, buf.data(), toRead, &read) || read == 0) break;
        out.append(buf.data(), read);
    }
    (void)timeoutMs;
    return out;
}

static bool QueryRatings(const char leftCands[3][160], const char rightCands[3][160],
                         bool needLeft, bool needRight,
                         RatingInfo* outLeft, RatingInfo* outRight) {
    if (needLeft) {
        outLeft->found = outLeft->pending = false;
        outLeft->rating = outLeft->rd = 0.0;
        outLeft->displayName[0] = 0;
    }
    if (needRight) {
        outRight->found = outRight->pending = false;
        outRight->rating = outRight->rd = 0.0;
        outRight->displayName[0] = 0;
    }

    nlohmann::json arr = nlohmann::json::array();
    std::string requested;
    auto addName = [&](const char* s) {
        if (!s || !s[0]) return;
        if (!requested.empty()) requested += " | ";
        requested += s;
        arr.push_back(s);
    };
    if (needLeft) for (int k = 0; k < 3; ++k) addName(leftCands[k]);
    if (needRight) for (int k = 0; k < 3; ++k) addName(rightCands[k]);
    if (arr.empty()) return false;
    // 去重（同名或同一候选只请求一次）
    nlohmann::json unique = nlohmann::json::array();
    for (const auto& v : arr) {
        if (!v.is_string()) continue;
        const std::string s = v.get<std::string>();
        bool dup = false;
        for (const auto& u : unique) {
            if (u.get<std::string>() == s) { dup = true; break; }
        }
        if (!dup) unique.push_back(s);
    }
    nlohmann::json req;
    req["names"] = unique;
    std::string body;
    try {
        // 联机玩家名可能包含非 UTF-8 字节，替换非法字符而不是抛异常导致进程退出
        body = req.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    } catch (...) {
        LOG_ONCE(rating_json_dump_err, "rating: request json dump failed");
        return false;
    }

    const int timeoutMs = g_cfg.apiTimeoutMs;
    // 调试版可用环境变量把请求指向本地 mock（仅 MOD_DEBUG 编译，发行版不包含）。
    // SSC_RATING_HOST=127.0.0.1 + SSC_RATING_PORT=18231 -> 明文 HTTP，用于自动化测试。
    wchar_t apiHost[256] = L"";
    wcscpy_s(apiHost, kApiHost);
    INTERNET_PORT apiPort = INTERNET_DEFAULT_HTTPS_PORT;
    DWORD apiFlags = WINHTTP_FLAG_SECURE;
#ifdef MOD_DEBUG
    {
        wchar_t envBuf[256] = L"";
        if (::GetEnvironmentVariableW(L"SSC_RATING_HOST", envBuf, _countof(envBuf)) > 0 && envBuf[0]) {
            wcscpy_s(apiHost, envBuf);
            apiFlags = 0;
            if (::GetEnvironmentVariableW(L"SSC_RATING_PORT", envBuf, _countof(envBuf)) > 0 && envBuf[0]) {
                const int p = _wtoi(envBuf);
                if (p > 0 && p < 65536) apiPort = (INTERNET_PORT)p;
            }
        }
    }
#endif
    // 直连（实测 AUTOMATIC_PROXY 在本机会卡在代理自动探测直到超时）
    WinHttpHandle hSession(::WinHttpOpen(L"SokuStreamCard/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!hSession) {
        hSession.h = ::WinHttpOpen(L"SokuStreamCard/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hSession) {
        LOGF("rating: WinHttpOpen failed err=%lu", ::GetLastError());
        return false;
    }
    ::WinHttpSetTimeouts(hSession.h, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    DWORD protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    ::WinHttpSetOption(hSession.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));

    WinHttpHandle hConnect(::WinHttpConnect(hSession.h, apiHost, apiPort, 0));
    if (!hConnect) {
        LOGF("rating: WinHttpConnect failed err=%lu", ::GetLastError());
        return false;
    }
    WinHttpHandle hRequest(::WinHttpOpenRequest(hConnect.h, L"POST", kApiPath, nullptr,
                                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                apiFlags));
    if (!hRequest) {
        LOGF("rating: WinHttpOpenRequest failed err=%lu", ::GetLastError());
        return false;
    }

    const wchar_t* headers = L"Content-Type: application/json\r\n";
    BOOL sent = ::WinHttpSendRequest(hRequest.h, headers, (DWORD)-1L, (LPVOID)body.data(),
                                     (DWORD)body.size(), (DWORD)body.size(), 0);
    bool ok = false;
    if (sent && ::WinHttpReceiveResponse(hRequest.h, nullptr)) {
        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        ::WinHttpQueryHeaders(hRequest.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            std::string resp = ReadHttpResponse(hRequest.h, timeoutMs);
            auto j = nlohmann::json::parse(resp, nullptr, false);
            if (!j.is_discarded() && j.is_object()) {
                ok = true;
                auto tryFill = [&](const char* query, RatingInfo* info) -> bool {
                    if (!query || !query[0] || info->found) return info->found;
                    if (j.contains("players") && j["players"].is_array()) {
                        for (const auto& pl : j["players"]) {
                            if (!pl.is_object()) continue;
                            std::string q;
                            if (pl.contains("query") && pl["query"].is_string()) q = pl["query"].get<std::string>();
                            else if (pl.contains("name") && pl["name"].is_string()) q = pl["name"].get<std::string>();
                            if (q != query) continue;
                            if (pl.contains("rating") && pl["rating"].is_number()) {
                                info->rating = pl["rating"].get<double>();
                                info->rd = 100.0;
                                if (pl.contains("rd") && pl["rd"].is_number()) info->rd = pl["rd"].get<double>();
                                if (pl.contains("name") && pl["name"].is_string()) {
                                    strncpy_s(info->displayName, pl["name"].get<std::string>().c_str(), _TRUNCATE);
                                } else {
                                    strncpy_s(info->displayName, query, _TRUNCATE);
                                }
                                info->found = true;
                                return true;
                            }
                            break;
                        }
                    }
                    return false;
                };
                if (needLeft) for (int k = 0; k < 3 && !outLeft->found; ++k) tryFill(leftCands[k], outLeft);
                if (needRight) for (int k = 0; k < 3 && !outRight->found; ++k) tryFill(rightCands[k], outRight);
                LOG_ONCE(rating_response, "rating: first response bytes=%zu leftFound=%d rightFound=%d",
                         resp.size(), outLeft->found ? 1 : 0, outRight->found ? 1 : 0);
            } else {
                LOG_ONCE(rating_parse_err, "rating: JSON parse failed size=%zu", resp.size());
            }
        } else {
            LOG_ONCE(rating_http_err, "rating: HTTP status=%lu", status);
        }
    } else {
        LOG_ONCE(rating_net_err, "rating: request failed err=%lu", ::GetLastError());
    }

    // WinHTTP 句柄由 RAII 自动关闭
    return ok;
}

// ---------------------------------------------------------------------------
// 单次查询放到独立线程里执行，worker 最多等 g_cfg.apiTimeoutMs 就放弃（硬超时）。
// 同步 WinHTTP 在等待服务器响应时并不受 WinHttpSetTimeouts 的接收超时约束（实测会被挂住），
// 外层等待保证接口卡住时仍按 ApiTimeoutMs 返回，不阻塞后续查询。
// ---------------------------------------------------------------------------
struct QueryJob {
    char leftCands[3][160];
    char rightCands[3][160];
    bool needLeft;
    bool needRight;
    RatingInfo leftOut;
    RatingInfo rightOut;
    bool ok;
    HANDLE done;
};

static DWORD WINAPI QueryThreadProc(LPVOID param) {
    QueryJob* j = static_cast<QueryJob*>(param);
    memset(&j->leftOut, 0, sizeof(j->leftOut));
    memset(&j->rightOut, 0, sizeof(j->rightOut));
    bool ok = false;
    try {
        ok = QueryRatings(j->leftCands, j->rightCands, j->needLeft, j->needRight, &j->leftOut, &j->rightOut);
    } catch (...) {
        LOG_ONCE(rating_query_exc, "rating: query threw exception, ignored");
        ok = false;
    }
    j->ok = ok;
    ::SetEvent(j->done);
    return 0;
}

// 被超时放弃、可能还在跑的上次查询（仅 worker 线程访问）
struct OrphanQuery {
    HANDLE thread = nullptr;
    HANDLE event = nullptr;
    QueryJob* job = nullptr;
};
static OrphanQuery s_orphan;

static DWORD WINAPI WorkerProc(LPVOID) {
    // 仅 worker 线程访问：失败退避状态
    ULONGLONG s_failRetryAfter = 0;
    int s_failStreak = 0;
    while (!s_stop) {
        ::WaitForSingleObject(s_event, 1000);
        if (s_stop) break;
        // 合并短时间内的名字变化
        ::Sleep(200);
        if (s_stop) break;

        char want[2][3][160];
        bool has = false;
        ::EnterCriticalSection(&s_cs);
        if (s_hasDesired) {
            memcpy(want, s_desired, sizeof(want));
            has = (want[0][0][0] != 0 || want[1][0][0] != 0 ||
                   want[0][1][0] != 0 || want[1][1][0] != 0 ||
                   want[0][2][0] != 0 || want[1][2][0] != 0);
        }
        ::LeaveCriticalSection(&s_cs);
        if (!has) continue;

        ULONGLONG now = NowMs();
        bool force = false;
        ::EnterCriticalSection(&s_cs);
        if (s_forceRefresh) {
            force = true;
            s_forceRefresh = false;
        }
        ::LeaveCriticalSection(&s_cs);
        if (force) s_nameCache.clear();
        if (force) { s_failStreak = 0; s_failRetryAfter = 0; }

        const ULONGLONG ttlMs = (ULONGLONG)g_cfg.cacheSeconds * 1000ULL;
        RatingInfo li, ri;
        memset(&li, 0, sizeof(li));
        memset(&ri, 0, sizeof(ri));
        bool hitL = false, hitR = false;
        if (!force) {
            hitL = CacheLookup(want[0], now, ttlMs, &li);
            hitR = CacheLookup(want[1], now, ttlMs, &ri);
        }
        // 网络失败后的退避期：不重复发请求（不耗流量），等退避时间到再试；有新对局/换名字时重置
        if (!force && !(hitL && hitR) && now < s_failRetryAfter) {
            continue;
        }
        auto publish = [&](bool allowPredict) {
            s_pub.snap.left = li;
            s_pub.snap.right = ri;
            s_pub.snap.left.pending = false;
            s_pub.snap.right.pending = false;
            s_pub.snap.predictionValid = allowPredict && (li.found && ri.found);
            if (s_pub.snap.predictionValid) {
                ComputePrediction(li, ri, &s_pub.snap.leftWin, &s_pub.snap.leftLose);
                ComputePrediction(ri, li, &s_pub.snap.rightWin, &s_pub.snap.rightLose);
            } else {
                s_pub.snap.leftWin = s_pub.snap.leftLose = 0.0;
                s_pub.snap.rightWin = s_pub.snap.rightLose = 0.0;
            }
        };
        if (hitL && hitR) {
            // 两个人在 3 分钟缓存内：完全不发网络请求
            ::EnterCriticalSection(&s_cs);
            memcpy(s_pub.names, want, sizeof(want));
            s_pub.lastAttemptTick = now;
            s_pub.hasAttempt = true;
            s_pub.inFlight = false;
            publish(true);
            ::LeaveCriticalSection(&s_cs);
            continue;
        }

        const bool needLeft = !hitL;
        const bool needRight = !hitR;
        ::EnterCriticalSection(&s_cs);
        s_pub.inFlight = true;
        if (needLeft) s_pub.snap.left.pending = true;
        if (needRight) s_pub.snap.right.pending = true;
        if (hitL) { s_pub.snap.left = li; s_pub.snap.left.pending = false; }
        if (hitR) { s_pub.snap.right = ri; s_pub.snap.right.pending = false; }
        ::LeaveCriticalSection(&s_cs);

        LOGF("rating: query needL=%d needR=%d left0='%s' right0='%s'",
             needLeft ? 1 : 0, needRight ? 1 : 0, want[0][0], want[1][0]);
        // 上一个被放弃的超时查询线程还在跑：先不发起新查询（避免堆积线程），等它自然结束回收
        if (s_orphan.thread) {
            if (::WaitForSingleObject(s_orphan.thread, 0) == WAIT_OBJECT_0) {
                ::CloseHandle(s_orphan.thread);
                if (s_orphan.event) ::CloseHandle(s_orphan.event);
                delete s_orphan.job;
                s_orphan.thread = nullptr;
                s_orphan.event = nullptr;
                s_orphan.job = nullptr;
            } else {
                LOGF("rating: previous timed-out query still running, skip this round");
                continue;
            }
        }
        bool netOk = false;
        QueryJob* job = new QueryJob();
        memset(job, 0, sizeof(*job));
        memcpy(job->leftCands, want[0], sizeof(job->leftCands));
        memcpy(job->rightCands, want[1], sizeof(job->rightCands));
        job->needLeft = needLeft;
        job->needRight = needRight;
        job->done = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE qth = job->done ? ::CreateThread(nullptr, 0, QueryThreadProc, job, 0, nullptr) : nullptr;
        if (!qth) {
            if (job->done) ::CloseHandle(job->done);
            delete job;
            LOGF("rating: failed to start query thread err=%lu", ::GetLastError());
        } else {
            const DWORD waitMs = (g_cfg.apiTimeoutMs > 0) ? (DWORD)g_cfg.apiTimeoutMs : 3000;
            const DWORD got = ::WaitForSingleObject(job->done, waitMs);
            if (got == WAIT_OBJECT_0) {
                netOk = job->ok;
                // 只取本次真正查了的那一侧，另一侧保留来自缓存的值
                if (needLeft) li = job->leftOut;
                if (needRight) ri = job->rightOut;
                ::CloseHandle(qth);
                ::CloseHandle(job->done);
                delete job;
            } else {
                // 超时：放弃这次请求（线程跑完会自行退出，之后在下一轮回收）
                s_orphan.thread = qth;
                s_orphan.event = job->done;
                s_orphan.job = job;
                netOk = false;
                LOGF("rating: query wait timeout after %lu ms, detached", (unsigned long)waitMs);
            }
        }
        if (netOk) {
            if (needLeft) CacheStore(want[0], li, now);
            if (needRight) CacheStore(want[1], ri, now);
            s_failStreak = 0;
            s_failRetryAfter = 0;
        } else {
            // 失败退避：5s、10s、20s、40s、80s（上限 80s），避免断网/服务异常时每秒重试耗流量
            if (s_failStreak < 8) ++s_failStreak;
            const int shift = (s_failStreak - 1) < 4 ? (s_failStreak - 1) : 4;
            const ULONGLONG backoff = 5000ULL << shift;
            s_failRetryAfter = NowMs() + backoff;
            LOGF("rating: request failed (streak=%d), next retry after %llu ms", s_failStreak, backoff);
        }

        ::EnterCriticalSection(&s_cs);
        s_pub.inFlight = false;
        if (netOk) {
            memcpy(s_pub.names, want, sizeof(want));
            s_pub.lastAttemptTick = NowMs();
            s_pub.hasAttempt = true;
            publish(true);
        } else {
            if (hitL || hitR) publish(true);
            // 请求失败（超时/断网/HTTP 错）：前两次仍保留 pending（卡片显示 "..."，后台会按 5s/10s 退避自动重试），
            // 避免网络抖动时先闪 N/A 再跳成等级分；连续失败 3 次才判 N/A。
            if (s_failStreak < 3) {
                if (needLeft) s_pub.snap.left.pending = true;
                if (needRight) s_pub.snap.right.pending = true;
            } else {
                s_pub.snap.left.pending = false;
                s_pub.snap.right.pending = false;
            }
        }
        ::LeaveCriticalSection(&s_cs);
    }
    return 0;
}

void Rating_Init() {
    if (s_csInit) return;
    ::InitializeCriticalSection(&s_cs);
    s_csInit = true;
    memset(&s_pub, 0, sizeof(s_pub));
    memset(s_desired, 0, sizeof(s_desired));
    s_hasDesired = false;
    s_nameCache.clear();
    s_forceRefresh = false;
    if (!g_cfg.ratingEnabled) {
        LOGF("rating: disabled by config");
        return;
    }
    s_event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    s_stop = false;
    s_thread = ::CreateThread(nullptr, 0, WorkerProc, nullptr, 0, nullptr);
    LOGF("rating: worker started");
}

void Rating_Shutdown() {
    if (!s_csInit) return;
    s_stop = true;
    if (s_event) ::SetEvent(s_event);
    bool threadStopped = true;
    if (s_thread) {
        const DWORD w = ::WaitForSingleObject(s_thread, 10000);
        if (w == WAIT_OBJECT_0) {
            ::CloseHandle(s_thread);
            s_thread = nullptr;
        } else {
            // 请求仍阻塞在 WinHTTP 中：宁可不释放临界区/事件，也不能让后台线程之后访问已释放对象导致崩溃
            threadStopped = false;
        }
    }
    if (!threadStopped) {
        LOGF("rating: worker still running at shutdown, keeping sync objects alive");
        return;
    }
    if (s_event) {
        ::CloseHandle(s_event);
        s_event = nullptr;
    }
    s_nameCache.clear();
    s_forceRefresh = false;
    ::DeleteCriticalSection(&s_cs);
    s_csInit = false;
}

void Rating_NotifyMatchEnded() {
    if (!s_csInit) return;
    ::EnterCriticalSection(&s_cs);
    s_forceRefresh = true;
    ::LeaveCriticalSection(&s_cs);
    if (s_event && g_cfg.ratingEnabled) ::SetEvent(s_event);
    LOGF("rating: match ended -> allow one immediate refresh on select screen");
}

void Rating_PresentNames(const char* leftUtf8, const char* rightUtf8) {
    Rating_PresentNamesEx(leftUtf8, nullptr, nullptr, rightUtf8, nullptr, nullptr);
}

void Rating_PresentNamesEx(const char* left0, const char* left1, const char* left2,
                           const char* right0, const char* right1, const char* right2) {
    if (!s_csInit) return;
    const char* in[2][3] = {
        { left0 ? left0 : "", left1 ? left1 : "", left2 ? left2 : "" },
        { right0 ? right0 : "", right1 ? right1 : "", right2 ? right2 : "" }
    };
    char desired[2][3][160];
    memset(desired, 0, sizeof(desired));
    bool any = false;
    for (int side = 0; side < 2; ++side) {
        for (int k = 0; k < 3; ++k) {
            strncpy_s(desired[side][k], in[side][k], _TRUNCATE);
            if (desired[side][k][0]) any = true;
        }
    }

    ::EnterCriticalSection(&s_cs);
    bool changed = !SameCandidates(s_desired, desired);
    if (changed) {
        memcpy(s_desired, desired, sizeof(desired));
        s_hasDesired = any;
        // 名字变了（或首次出现名字）：旧结果不属于当前名字 → 清空并标记查询中，卡片显示 "..."。
        // 注意不再要求 s_pub.hasAttempt：否则进程启动后的第一次查询期间不标 pending，卡片会先闪 N/A。
        if (!s_pub.hasAttempt || !SameCandidates(s_pub.names, desired)) {
            memset(&s_pub.snap, 0, sizeof(s_pub.snap));
            if (any) {
                s_pub.snap.left.pending = true;
                s_pub.snap.right.pending = true;
            }
        }
    }
    ::LeaveCriticalSection(&s_cs);
    if (changed && s_event && g_cfg.ratingEnabled) ::SetEvent(s_event);
}

void Rating_GetSnapshot(RatingSnapshot* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_csInit) return;
    ::EnterCriticalSection(&s_cs);
    *out = s_pub.snap;
    ::LeaveCriticalSection(&s_cs);
}