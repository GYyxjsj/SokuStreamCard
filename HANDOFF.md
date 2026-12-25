# SokuStreamCard 交接文档（2026-12-23 21:05 追加：残影真正根因 = 跨线程设备竞争，已改为游戏线程合成）

> **2026-12-23 21:05 更新（残影二次修复）**
> - 20:11 那版（只还原 RT/视口）用户实测“还是一样”。读了 20:14–20:53 的 dev 日志：`other+0/offFlag=0/无 offscreen`，无 Reset，唯一一次 `vtable: BeginScene slot replaced ... #1`（20:15:10 开局发牌时，vtRepair 之后保持 1）。说明两份面板不是 RT 恢复时机问题，而是**竞争**：合成原先跑在 SokuDirectXOptimizations 的 Present 线程（tid 30516），而游戏线程（tid 15692）同一时刻也在用同一个 D3D9 设备渲染——包括 SokuLib/PracticeEx 在 EndScene 钩子里画的 ImGui 面板；日志里 begin/compose = 2:1（平时，游戏 1 段 + SokuLib ImGui 自己的 BeginScene 1 段）和 3:1（战斗）也印证 SokuLib ImGui 走的是 vtable BeginScene。合成线程把 RT 切到后缓冲/改视口期间，游戏线程的 ImGui 正好落在其中 → 画进后缓冲左上角 640×480 → 小面板。
> - 修复（`window_hook.cpp`）：**合成改到游戏线程执行**。`MyPresent`/`MySwapPresent`（Present 线程）不再调 `SafeComposeFrame`，只 `InterlockedExchange(&s_composeRequested, 1)` 后调原 Present；`MyBeginScene` 开头若 `s_composeRequested` 被置位则 `SafeComposeFrame(dev)`（此时无打开的 scene，设备只在游戏线程手里），合成里完成后会恢复 RT=s_gameRT/深度/640×480 视口，然后 MyBeginScene 继续原来的设 RT/视口并 BeginScene。现在全部 device 调用都在游戏线程，Present 线程只调 swapchain Present。
> - 重编 dev（sha 7a65b983…）/release，重打包 `dist\SokuStreamCard-v0.1.0.zip`（sha256 `21577ea6…c79494c`）；部署目录更新为含修复的 dev。日志行为：`tid beg == comp`（同一线程）可验证。
# SokuStreamCard 交接文档（2026-12-23 20:20 追加：训练场面板残影根因已确认并修复）

> **2026-12-23 20:20 更新（残影根因 + 修复）**
> - 用户截图确认：PracticeEx 菜单出现**两份**——4:3 内容区里一份正常大小的（经 s_gameRT StretchRect 放大），屏幕左上角还有一份 640×480 物理像素大小的小面板（压在左侧卡片上）= “叠起来了”。
> - 根因：`ComposeFrameImpl` 在 Present 线程合成（`SetRenderTarget(0, s_backBuffer)` + Clear + StretchRect + 画卡片）之后**没有把设备的当前 RenderTarget / Viewport / DepthStencil 还原**，设备被留在 2408×1433 的 backbuffer 上、视口全屏。游戏线程随后调用 EndScene 时，SokuLib（PracticeEx）的 EndScene 钩子会在其中渲染 ImGui——ImGui 自己把 viewport 设为 DisplaySize(640×480)，于是面板被直接画进后缓冲左上角 640×480 区域 → 屏幕左上角出现第二份小面板；游戏线程同一窗口里的绘制也可能落到后缓冲上。
> - 修复（`window_hook.cpp` `ComposeFrameImpl` 末尾）：画完卡片/EndScene 之后，把设备恢复为游戏期望状态——`s_origSetRenderTarget(dev, 0, s_gameRT)`、`s_origSetDepthStencil(dev, s_gameDepth)`、viewport 640×480（`curRT->Release()` 挪到恢复之后）。
> - 已重编 dev/release，重新打包 `dist\SokuStreamCard-v0.1.0.zip`（sha256 `f0ce184d…87481b7d`），部署目录更新为含修复的 dev（sha `ee29e71d…`，带日志）。待用户再次在训练场验证面板只剩一份。
# SokuStreamCard 交接文档（2026-12-23 20:05 追加：等级分 N/A 闪现修复 + 训练场残影排查）

> **2026-12-23 20:05 更新**
> - 用户反馈 1：等级分「多次先显示 N/A 然后才出现等级分」。根因 3 点，均已修：
>   1. `rating_client.cpp` `Rating_PresentNamesEx`：首次查询时 `s_pub.hasAttempt==false`，不标 pending → 进对局/选人后卡片直接显示 `N/A` 直到首包返回。改为只要名字变化且（!hasAttempt 或 names 不同）就清快照并置 pending（卡片显示 `...`）。
>   2. worker 请求失败（超时/断网/HTTP 错）时立即清 pending → 闪 N/A；5s/10s 退避重试成功后才显示等级分。改为失败且 streak<3 时保留 pending（needLeft/needRight 对应侧），连续失败 3 次才清 pending → N/A。
>   3. 默认 `ApiTimeoutMs` 3000ms 与线上正常 1–3s 响应冲突 → 默认改 8000；项目 ini 与部署目录 ini 都改成 `ApiTimeoutMs=8000`。README 表格/示例/名称状态段落同步。
>   - 测试：`tests/test_logic.cpp` 同步（kIniFull/默认值 8000、首次 pending 断言、timeout 用例改为“第1次超时 pending 保留→连续3次失败约17s后清 pending、必须<20s”以证明硬超时仍生效、http500 用例覆盖 streak 1/2 保留 pending、第3次才 N/A）。结果 **171 checks, 0 failures**（约 42s）。
> - 用户反馈 2：训练场 PracticeEx 面板出现残影。已做的静态排查（尚未定位到根因）：
>   - PracticeEx（SokuLib）在 `PracticeEx-original.dll` 里 hook 设备 vtable 的 **slot 16 (Reset, 0xA0/0x40? 见下) 与 slot 42 (EndScene, 0xA8)**（代码地址 0x1003483B 读 [0x8A0E30]=g_pd3dDev 的 vtable，取 [vt+0x40]=Reset、[vt+0xA8]=EndScene 装上 0x100347A0/0x10034760 两个钩子），ImGui 在**游戏 EndScene 钩子里**（原 EndScene 调用之前）把面板画进当前渲染目标（我们的 s_gameRT 640x480，viewport 640x480）。它没有 hook 我们打补丁的 slot 41/37/17，SwapChain Present 也不碰。
>   - 我们的模组把游戏 RT 重定向为常驻 640x480 离屏 RT + StretchRect 合成；目前只靠静态分析还无法确定残影具体来自哪一步（怀疑方向：ImGui 半透明面板在常驻 RT 上的帧间叠加/暂停时不重绘、或 Reset 钩子链、或 offscreen RT 分支）。
>   - 已把 **dev 版（带日志，功能/性能同 release）** 部署到主游戏目录 `modules\SokuStreamCard\SokuStreamCard.dll`（sha 24f81c12…），等下次在训练场复现后看 `SokuStreamCard.log` 里的 `hb/rtdbg/vtable/offscreen RT/compose: using game offscreen RT` 等记录定位。release 包为 `dist\SokuStreamCard-v0.1.0.zip`（sha256 066ab183…f78ba4，release dll sha 43238112…）。
# SokuStreamCard 交接文档（2026-12-23 01:46 CST，19:45 追加性能优化记录）

> **2026-12-23 19:45 更新（性能优化，后台完成，不动前台）**
> - 新增基准：`test_render.cpp` 末尾 `[bench]`（`CardRenderer_Draw` 120 帧平均）/ `test_logic.cpp` `BenchState()`（`State_Sample` 5000 次平均）。
> - 优化前：默认布局 0.242 ms/帧，超长名字 0.706 ms/帧，`State_Sample` 0.29 µs/次 → 优化后：0.12 ms/帧、0.065 ms/帧、0.30 µs/次。
> - 改动：`card_renderer.cpp`（顶点批处理 BatchQuadUV/BatchAppendQuad/BatchFlush、测量 DC+HFONT 缓存、标题名字布局 `s_headerMemo[2]` 记忆化、`GetText`/图片缓存哈希前置比较 + `const wchar_t*` 路径、`DestroyCache` 释放字体/DC/记忆化）；`window_hook.cpp`（`MyPresent`/`MySwapPresent` 的窗口维护抽成 `MaintainWindowThrottled()`，200ms 一次，其余帧零 Win32 窗口调用）。
> - 正确性：优化后 12 场景 PNG 与优化前 25 张 PNG 逐字节 SHA256 全同；`test_logic` 162/162、`test_render` 12/12；dev/release 重编成功；release 已重新部署主游戏目录并重打 zip/sha256（见 dist 的 .sha256）。
> - 注意：`tests\build\render_out_before\` 是优化前截图备份（25 张），用于逐像素比对。

> **2026-12-23 19:35 更新（全功能白盒+黑盒测试、5 个 bug 修复、release 重打、部署 release）**
> - 白盒审查全部源码后确认并修复 5 个 bug（全部有测试覆盖）：
>   1. `config.cpp`：`Font.Scale` 边界原 `>0.1 && <10.0` 拒绝端点 → 改为 `>=0.1 && <=10.0`（README 合法范围含端点）。
>   2. `state.cpp` `State_DecodeGameName`：中文/UTF-8 机签名会被 CP936 强解成“干净乱码”而得分相同不切换 → 新增：strict UTF-8 解码成功且含高位字节且其余候选中最高分 ≤0 时直接采用 UTF-8 结果。
>   3. `state.cpp` `ReadDeck`：牌库抽空（nRem==0）但读到手牌（nHand>0）时，原逻辑把 19 张未占用槽位标成 state1（牌库）而不是 state3（已消耗）→ 改为 `if (nRem>0) 加 rem; else if (nHand==0) 全部标 1; 其余落最终 loop 标 3`。
>   4. `rating_client.cpp` worker：网络失败（无缓存可命中）原本 ~1.2s 无限重试 → 增加失败退避（5/10/20/40/80s 封顶，force 刷新时重置）。
>   5. `rating_client.cpp` 超时：实测同步 WinHTTP 的 `WinHttpSetTimeouts` 对“已连接但响应慢”不生效（见 `tests/test_winhttp_timeout.cpp`）→ 把单次查询放进独立线程 `QueryThreadProc`，worker 用 `WaitForSingleObject(job->done, apiTimeoutMs)` 硬超时；超时 job 记入 `s_orphan`，下轮 `WaitForSingleObject(thread,0)` 回收，未结束则本轮不发新查询；只对 needLeft/needRight 侧取 job 输出，避免覆盖缓存侧。
> - 测试基础设施（`tests\`）：`test_logic.cpp`（162 checks，0 failures，配 `mock_rating_server.py` 本地 mock；`SSC_RATING_HOST/PORT` 与 `state.cpp` 的地址覆盖宏仅 `MOD_DEBUG` 生效）、`test_render.cpp`（D3D9 离屏 12 场景 PNG 全过）。构建脚本 `tests\build_logic_tests.bat` / `tests\build_render_tests.bat` / `tests\build_w4.bat`（/W4 无实质告警）。完整说明见 README「自动化测试」。
> - release 已重打（19:28，364544 字节，已确认不含任何 `SSC_RATING_HOST`/`rtdbg`/log 字符串）→ `build\pkg\SokuStreamCard\` → `dist\SokuStreamCard-v0.1.0.zip`（根目录 `SokuStreamCard/`，507 files，sha256 `fdb91d0e5b4c1ded7605c67ad29295e774c61525137b297afea07ba5cc370db1`，见 .sha256 文件）；已复制 release DLL 到主游戏部署目录并删除 dev 日志。
> - 实机冒烟（19:22–19:25，dev 版）：启动正常，`window 2500x1488 → CreateDevice windowed wide backbuffer 2408x1433`、`vtable patches ...`、`vt41==want41`、`begin+124/2s`（约 60fps）、场景 0→2、无 SEH/无崩溃；只到标题/菜单层，**交互式对战流程未走**（用户 19:26 要求“别影响我电脑操作，这些后台整”→ 已关闭测试用 th123 进程，之后不再做前台键鼠注入/截屏）。
> - 文档：README 配置表默认值/语义已对齐代码（`BorderlessFullscreen` 默认 0 且语义=是否接管窗口样式与全屏热键；`CacheSeconds` 默认 180、钳制 ≥180；`ApiTimeoutMs` 描述改为硬超时；卡片布局/已验证/未验证段落更新）；`mod.json` description 改为宽屏窗口口径。
> - 注意：`tests\build\w4\` 是我加的 /W4 中间产物；`build\pkg\` 是打包暂存目录。

> **2026-12-23 02:05 更新（根因已证实，已修复）**：用户用 01:57 dev 版实测（01:59:24–02:02:16，日志即部署目录当前 `SokuStreamCard.log`）**没有再卡**，原因：
> - 新加的 vtable slot 41 监控两次抓到“被还原成原始函数”并立即重打补丁：`01:59:54.230 vtable: BeginScene slot replaced by D3D9.DLL+0x66540, re-patched ours #1`、`02:01:27.696 ... #2`；之后 `vt41 == want41`，`rtdbg` 里 `begin+248/2s` 一直正常，画面不再冻结。
> - 即：旧版冻结根因 = 设备虚表 slot 41（BeginScene）在天气激活/带耗材符卡等时机会被**写回 d3d9 原始 BeginScene 指针（D3D9.DLL+0x66540）**，旧版只在 CreateDevice 时打一次补丁、之后再不检查 → 游戏调用绕过 `MyBeginScene`（begin+0），`ComposeFrame` 又持续把旧 `s_gameRT` StretchRect 到后台缓冲 → 画面定格但逻辑继续。新版每帧在 `ComposeFrameImpl` 开头检查并重打补丁，所以不卡了（治标但有效；写入者尚未最终坐实）。
> - 线程证据：`begin: BeginScene caller changed -> th123.exe+0x101F tid=27644`（BeginScene 在游戏主线程），`present: SwapChain::Present caller changed -> SokuDirectXOptimizations.dll+0x46CB tid=7072`（Present 在 Tweak 的线程）→ `SokuDirectXOptimizations`（Tweak）确实把 Present 放到独立线程；写入 `D3D9.DLL+0x66540` 的最大嫌疑也是它（待用“禁用 Tweak 看是否还出现 replaced”验证）。
> - 本 session `begin` 约 248/2s（是 compose 124/2s 的两倍）——也说明 Tweak 参与渲染调用。

> **2026-12-23 01:58 更新**：已用当前源码重新构建 dev 并部署到主游戏（01:57:43，`build\dev\SokuStreamCard.dll`，SHA256 与部署文件一致）；旧实机日志备份在 `build\logs\SokuStreamCard-20261223-0149.log`，部署目录旧日志已清空。本轮在 `window_hook.cpp` 额外加了：
> - `DescribeAddr()`：把地址解析成 `模块名.dll+偏移`；
> - `vtable: BeginScene slot replaced by ...` 现在会写替换者的模块+偏移；
> - `begin: BeginScene caller changed -> ... tid=` / `present: SwapChain::Present caller changed -> ... tid=`（`_ReturnAddress()`，调用方变化时各打一次）；
> - `rtdbg` 末尾新增 `tid beg=<BeginScene线程> comp=<ComposeFrame线程> tcl=<TestCooperativeLevel>`，`vt41/want41/vtRepair`。

## 1. 项目与构建

- 工程：`D:\My_Documents\dsh_workspace\则mod`
- 参考库：`D:\galwork\xinze\SokuMods-dev`
- 主游戏：`D:\galwork\xinze\th123`
- 模组部署目录：`D:\galwork\xinze\th123\modules\SokuStreamCard`
- 调试实例：`D:\My_Documents\dsh_workspace\rl_th123\game\instances\g0`（注意：g0 由 `rlbridge.dll` 通过共享内存控制输入，普通键盘注入无效）
- 编译：MSVC x86 32 位，C++23 (`/std:c++latest`)：
  - `cd D:\My_Documents\dsh_workspace\则mod`
  - `cmd /c build\build.bat dev`
  - `cmd /c build\build.bat release`
- 部署前必须杀掉所有 `th123.exe`，否则 DLL 被占用。
- 日志（仅 dev 写）：
  - `D:\galwork\xinze\th123\modules\SokuStreamCard\SokuStreamCard.log`
  - 新增 VEH 崩溃日志：同目录 `SokuStreamCard_crash.log`（只有真正未处理异常才生成）

## 2. 当前已实现功能（用户需求）

- 左右侧栏卡片贴靠无外边距，不显示 P1/P2、不显示角色名；顶部显示游戏内机签名（8～9 字自动缩小/截断，不显示“(无名字)”以外的多余文字）。
- 立绘区下方显示 RATING、WIN/LOSE 预测分两行；WIN/LOSE 数字独立列对齐。
- 必杀区两列多行（4 槽 2×2，帕秋莉 5 槽 3 行）；Lv1 绿 / Lv2 深蓝 / Lv3 橘黄 / Lv4 大红；必杀图标按 `skillMap` 直接读取的 `variant` 选择 `bc1/bc2/bc3`。
- 卡组 4×5 贴满宽度无间隙；手牌金黄色粗框高亮（第二遍统一绘制）；已消耗变暗。
- 等级分接口：`POST https://soku.cleista.cc/api/v1/ratings/players`，body `{"names":[...]}`；缓存 180 秒；战斗结束回选人清缓存。
- 宽屏窗口比例 `2500/1488`；支持窗口拖拽等比缩放；保留 WindowResizer 的移动/记忆位置/黑边逻辑。
- 用户硬性偏好：
  - 不轮询输入；
  - 不要阻止用户 Alt+Tab / 切窗 / 抢前台（此前实现过，被用户明确否决，已撤掉行为，只保留记录）；
  - 全屏/Alt+Enter 要正常退出、保持原窗口尺寸位置、4:3 不压缩、左右卡片可见、不变糊；
  - 必杀/卡组间距合理，字体随侧栏宽度缩放；
  - 尽量不耗流量。

## 3. 原 bug（2026-12-23 02:05 已定位，vtable 自动重打补丁后未再复现）

> 结论：设备虚表 slot 41 被写回 `D3D9.DLL+0x66540`（原始 BeginScene）导致 `MyBeginScene` 不再被调用；新版每帧检查并重打补丁已在实机验证有效（两次 replaced 均被当帧修复）。以下为原始调查记录。

用户最新反馈：
- 最初以为“开卡就崩/冻结”；
- 补充：“只要开必杀卡、系统卡没事，开带耗材的卡就崩”；
- 再补充：“这次是天气激活就卡住了”；
- 用户还怀疑“一次性把多张卡变暗的时候卡死”。

### 关键日志证据（2026-12-23 01:43:40–01:45:05 用户实机 session）

1. 战斗正常开始，`BeginScene` 约 60fps，`rtdbg` 正常：
   - `01:44:06.752 deck[0]: ... hand=1 ... hand=205`
   - `01:44:07.122 rtdbg: begin+124 set+0 main+0 off+0 compose+124 other+0 curRT=gameRT...`
2. **01:44:08.687 出现 `render-halt`**（此时游戏仍在前台！）：
   ```
   render-halt: no BeginScene for 813 ms fg=001D0FBC class='th123_110a'
   keys before render-halt: D(vk=4C) U ... D(vk=41) D(vk=57) D(vk=4C) ...（L、A+W+L 等移动键，没有 Alt+Tab）
   ```
   - 即：游戏还在前台、没有失活，`MyBeginScene` 已经停止被调用。
3. 之后 `rtdbg` 持续显示：`begin+0 set+0 main+0 off+0 compose+124`，即：
   - `Present/MySwapPresent` 仍以 ~60fps 被调用（124 次/2 秒）；
   - 我们的 `ComposeFrame` 心跳、`SafeComposeFrame` 正常执行；
   - 但游戏不再调用 `BeginScene`（我们 hook 的 BeginScene 计数为 0）；
   - `SetRenderTarget` 计数为 0、离屏 RT 计数为 0（不涉及切换 RenderTarget）。
4. 游戏逻辑线程仍在运行（不是全局卡死）：
   - `01:44:25.622 deck[1]: hand 2`
   - `01:44:29.527 deck[1]: hand 0`（AI 使用卡）
   - `01:44:38.009 deck[1]: hand 1`
   - `01:44:48.203 deck[0]: hand 2`（左侧自动抽牌）
   - `01:44:50.348 skillMap changed: ... lvls=04 04 04 04 ...`
5. 用户在 01:44:12.380 之后才开始出现 `WM_ACTIVATEAPP=0`，且 `keys before WM_ACTIVATEAPP=0` 末尾是 `D(vk=A4) D(vk=09)`（Alt+Tab）——这是**卡住之后用户尝试切窗**，不是卡住原因。
6. 没有 SEH 记录，没有 `SokuStreamCard_crash.log`，进程存活且 `Responding=True`；因此不是崩溃/异常，而是游戏渲染链路停止产出新帧，模组又持续把旧的 `s_gameRT` `StretchRect` 到后台缓冲，导致屏幕画面定格。

### 当前判断（尚未最终证实）

- 在天气激活/符卡发动（带耗材符卡）时，游戏的渲染路径进入了一个不再调用我们 hook 的 `BeginScene` 的状态；
- `Present` 仍被调用，逻辑也继续，但主画面不再写入 `s_gameRT`，我们的合成层每帧用旧 `s_gameRT` 覆盖后台缓冲 → 画面冻结；
- 最可疑方向：**另一个 mod 或游戏代码覆盖/替换了设备 vtable 的 `BeginScene`（slot 41）**，或者游戏在天气/符卡过场切换到了另一套渲染路径/设备；也可能是设备状态丢失或游戏 render 子步骤提前返回。
- 已排除/不再作为原因：
  - 失焦导致暂停（render-halt 发生时 fg 是游戏本身，无 `WM_ACTIVATEAPP=0`）；
  - 用户主动 Alt+Tab（Alt+Tab 发生在 render-halt 之后）；
  - SetRenderTarget 被劫持到 640×480（`set+0 off+0`，符卡未调用 `SetRenderTarget`）；
  - 未处理异常导致崩溃（VEH 无记录、进程存活）；
  - 纯游戏逻辑死锁（deck 和 skillMap 在 render-halt 后仍持续变化）。

## 4. 当前源码状态（重要）

**当前部署到主游戏的 DLL 已是 19:28 的 release 版**（364544 字节，不含 dev 日志；上一轮 01:43 dev 版为历史记录）。以下是 01:43 时点源码又改过的几处（现均已进 release）：

1. `window_hook.cpp`
   - 新增 `s_dbgVtableRepairCount`、`s_dbgVt41`；
   - 在 `ComposeFrameImpl` 开头检查设备 vtable slot 41（`BeginScene`）是否仍指向 `MyBeginScene`；如果被替换，立即 `PatchVtableSlot` 重打补丁并记录 `vtable: BeginScene slot replaced by ...`；
   - `rtdbg` 日志新增 `vt41=%p want41=%p vtRepair=%ld`；
   - 注意：`MyBeginScene` 名称在 `ComposeFrameImpl` 前应有定义（构建前确认编译通过）。
2. `card_renderer.cpp`
   - `StateGuard` 增加保存/清空/恢复 `IDirect3DVertexShader9` 和 `IDirect3DPixelShader9`（防止符卡过场残留 shader 干扰固定管线绘制）。Lv1 构建已包含此改动。
3. `window_hook.cpp` 键盘钩子目前是**只记录不拦截**：
   - `LowLevelKeyboardProc` 只 `RecordKeyEvent`，不再吞 Win 键/Apps 键；
   - `KeyboardHookThreadProc` 仅在 `g_cfg.borderlessFullscreen` 才注册 Alt+Enter/1/2/3 热键；
   - `SccWndProc` 在 `WM_ACTIVATEAPP wp=0` 或 `WM_ACTIVATE WA_INACTIVE` 时调用 `LogKeyRing` 记录最近按键；
   - **之前所有抢前台/吞 WM_ACTIVATEAPP/注入 ESC/阻止 Alt+Tab 的代码行为已撤掉**：`SccWndProc` 不再吞失活消息，`StallCheck` 不再对瞬态前台自动 reactivate（`IsTransientForeground`/`ForceGameForeground` 函数还在但无调用），不要再加回来，用户明确反对。

## 5. 构建/测试注意

- 部署 dev 前杀掉 `th123.exe`、复制 `build\dev\SokuStreamCard.dll` 到主游戏，删除旧 `SokuStreamCard.log` 和 `SokuStreamCard_crash.log`。
- 不要在工具中反复用子 PowerShell 进程 `powershell -File` 抢焦点；会触发 `WM_ACTIVATEAPP 0/1`，且 PracticeEx 会在失焦时自动暂停，污染训练场测试。
- 主游戏可用 `keybd_event`/SendInput 扫描码控制菜单（标题 D=scan 0x20，确认 Z=0x2C，方向键 extended：上48/下50/左4B/右4D）；战斗内输入可能受窗口/暂停状态影响。
- g0 实例由 `rlbridge.dll` 控制，普通键盘注入不起作用，不要用它做输入测试。
- 用户实机测试是最可靠复现来源；开一次天气变化/带耗材符卡即可复现 `render-halt`。

## 6. 建议下一步（按优先级）

1. 重新构建 dev 并部署当前源码（含 vtable slot 41 监控/自动重打补丁 + rtdbg vt41 字段）。
2. 用户在天气激活/耗材符卡卡住后，立刻看日志：
   - 若出现 `vtable: BeginScene slot replaced by ...` 或 `vt41 != want41` → 找到替换模块（在日志中通过地址/模块判断，必要时用 `GetModuleHandleEx`/`GetModuleFileNameW` 记录替换者），修成兼容/链式调用或在每次 Present 之前稳定重打补丁；
   - 若 `vt41` 始终等于 `want41` 且 `begin+0` → 游戏自己跳过 BeginScene；下一步 hook/记录 `EndScene`、`Present` 返回码、`TestCooperativeLevel`、以及检查是否存在第二个 D3D9 device/swapchain（在 `Direct3DCreate9`/`CreateDevice` 日志里记录所有 device/swapchain 指针）。
3. 如果确认是游戏渲染在其他 target/路径：在 `ComposeFrame` 中如果检测到长时间没有 BeginScene，避免无脑把旧 `s_gameRT` 当新帧覆盖（至少保留最后有效画面或显示提示），但根因仍需解决游戏渲染恢复。
4. 稳定后：
   - 清理调试代码/临时日志（或保留 dev/release 宏隔离）；
   - 重新构建 release，复制到主游戏和 g0；
   - 更新 `dist\SokuStreamCard-v0.1.0.zip`（源 `build\pkg`，zip 根目录 `SokuStreamCard/`，根配置不含本机 `[Window]`）和 `.sha256`；
   - 回归测试：选人/战斗/回放/联机、开必杀卡/系统卡/带耗材符卡/天气激活、Alt+Tab 切窗、Alt+Enter 全屏退出、拖拽等比缩放、RATING/WIN/LOSE 更新。

## 7. 关键文件

- `D:\My_Documents\dsh_workspace\则mod\window_hook.cpp`：D3D9 hook、ComposeFrame、RT trace、render-halt 日志、VEH、键盘记录、StallWatch。
- `D:\My_Documents\dsh_workspace\则mod\card_renderer.cpp`：卡片布局、StateGuard（含新 VS/PS 清除恢复）、图标缓存、文字缓存。
- `D:\My_Documents\dsh_workspace\则mod\state.cpp/.h`：内存读取（CharacterManager/skillMap/deck/hand）、State_Sample SEH、回放/名字。
- `D:\My_Documents\dsh_workspace\则mod\rating_client.cpp/.h`：等级分查询/缓存/RAII WinHTTP。
- `D:\My_Documents\dsh_workspace\则mod\config.cpp/.h`：ini 配置。
- `D:\My_Documents\dsh_workspace\则mod\main.cpp`：DLL 入口 Initialize/Shutdown。
- `D:\galwork\xinze\th123\modules\SokuStreamCard\SokuStreamCard.log`：最新用户实机日志（01:43–01:45 的关键证据，已在本文档摘录）。
- `D:\My_Documents\dsh_workspace\则mod\dist\SokuStreamCard-v0.1.0.zip`：19:35 重打的 release 包（含本轮全部修复）；`.sha256` 已同步。
- `D:\My_Documents\dsh_workspace\则mod\tests\`：逻辑单测 / D3D9 渲染黑盒 / mock 评级服务 / 超时探针，运行方式见 README「自动化测试」。
## 8. 2026-12-23 21:50 残影最终定位（已修复，release 已部署）

- 根因：PracticeEx/SokuLib 安装 EndScene 钩子时，从设备 vtable 读出当前 slot 42 的函数地址并对该地址做 **inline hook**（改函数开头 jmp），不是改 vtable 槽位。以前 slot 42 = d3d9 原版 EndScene → 我们 `ComposeFrameImpl` 画卡片段里的 `s_origEndScene(dev)` 也进入同一个被 hook 的函数，此时 RT=后缓冲+视口 640×480 → 每帧又画一份 ImGui 到 backbuffer 左上角（残影）。
- 修复：`MyCreateDevice` 时把设备 vtable slot 42 换成 `MyEndScene`（转调 `s_origEndScene`=d3d9 原版），release 也装。PracticeEx 安装时读到的是 MyEndScene → 它的 inline hook 落在我们函数上；我们合成里调的是未被 hook 的 d3d9 原版 → 无残影。正常链：游戏 → SokuLobbies(改游戏代码 0x40104C 调 100B3AA0，动态再读 vtable[42]) → (PracticeEx hook→) MyEndScene → d3d9 原版。另在合成 cards 段调用 s_origEndScene 前把 RT/视口切回 s_gameRT 作兜底。
- 配套 dev 日志探针：`MyEndScene`（dev 版打 RT/视口/调用方）、`devprobe`（每 2s 打 g_pd3dDev 与设备 vtable 槽位）、rtdbg 增加 `end+` 字段。
- 部署：主游戏为 release 版（sha256 2e4e7d5c…），zip sha256 afc2d58b…66c21。
## 9. 2026-12-23 22:00 开卡冻结回归修复

- 回归原因：合成挪到 MyBeginScene 后，slot41 vtable 自愈检查只在 ComposeFrameImpl 里跑 → slot41 一旦被写回 d3d9 原版 BeginScene，MyBeginScene 不再被调用 → 合成和自愈一起停 → 冻结。
- 修复：`EnsureDeviceVtablePatched("swap-present"/"present"/"compose")` —— MySwapPresent（Tweak 渲染线程每帧调用，不走 slot41）/MyPresent/ComposeFrameImpl 都检查 16/17/37/41/42 槽并重打；日志 `vtable: slot %d(%s) replaced by %s, re-patched ours #n [where]`。
- 部署 release sha256 2c5ba2b3…e2c02；zip sha256 5d3b9b1f…adb7。
## 10. 2026-12-23 22:20 全屏后左卡不渲染修复

- 根因：全屏后客户区 2560×1600、后缓冲仍 1672×995（DWM 拉伸）→ content 映射回后缓冲后 leftW=139 / rightW=140；minSideWidthPx=140 没乘 clientToBackbuffer(≈0.653) → 左跳过、右擦线画。
- 修复：CardRenderer_Draw 增加 clientToBackbuffer 参数，minSide 换成后缓冲像素再比较；test_render.cpp 三处调用补 1.0f，12/12 通过。
- 部署 release sha256 36d59101…397c；zip sha256 5593a03e…0ec3。
## 11. 2026-12-23 22:40 必杀格 “LV 0” 数字出格子

- 根因：徽章最小字号（tagPx>=8 / numPx>=14）按后缓冲像素写死；全屏 DWM 拉伸后 u≈0.77、徽章底板 infoW≈20px，最小字号下 LV+数字 比板宽 → 数字溢出。
- 修复：card_renderer.cpp 徽章处按 badgeAvail=infoW-3u 等比缩字号（最多 4 轮，下限 5px）重取文本。test_render 新增场景 13_fullscreen_stretched（1672x995, content=(139,0,1532,995), fx=0.653），13/13 [ok]。
- 部署 release sha256 d11df9e2…0c6a；zip sha256 fc705fd9…0d57。