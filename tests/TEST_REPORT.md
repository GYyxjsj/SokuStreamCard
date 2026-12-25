# SokuStreamCard 全功能测试报告（2026-12-23）

范围：对 `则mod` 全部源码（`main.cpp` / `config.cpp` / `state.cpp` / `rating_client.cpp` / `card_renderer.cpp` / `window_hook.cpp`）做白盒审查，并对其全部功能做黑盒测试；确认的 bug 全部修复后回归。

## 一、白盒审查发现并修复的 bug（5 个）

| # | 位置 | 现象/风险 | 修复 |
|---|------|-----------|------|
| 1 | `config.cpp` `Config_Load` | `Font.Scale` 用 `scale > 0.1 && scale < 10.0`，把 README 写明的合法端点 0.1 / 10.0 拒掉（回落 1.0） | 改为 `>= 0.1 && <= 10.0` |
| 2 | `state.cpp` `State_DecodeGameName` | UTF-8 中文机签名会被 CP936 强解成“三个干净汉字”，得分与 UTF-8 候选相同而不切换，导致名字乱码 | strict UTF-8 解码成功、含高位字节且其余候选最高分 ≤0 时直接采用 UTF-8 结果 |
| 3 | `state.cpp` `ReadDeck` | 牌库抽空（剩余 0）但仍有手牌时，19 张未占用槽位被标成 state1（还在牌库）而不是 state3（已消耗） | `nRem>0` 才补 rem；`nRem==0 && nHand==0` 才全部标 1；其余落入最终循环标 3 |
| 4 | `rating_client.cpp` worker | 网络失败且无缓存可命中时 ~1.2s 无限重试，持续耗流量/线程 | 失败退避 5→10→20→40→80s 封顶；`force` 刷新（对局结束）时重置 |
| 5 | `rating_client.cpp` 查询超时 | 实测同步 WinHTTP 的 `WinHttpSetTimeouts` / `RECEIVE_RESPONSE_TIMEOUT` 对“已连接但响应慢”不生效，`ApiTimeoutMs` 形同虚设，worker 会被拖住 | 单次查询放入独立线程 `QueryThreadProc`，worker `WaitForSingleObject(job->done, apiTimeoutMs)` 硬超时；超时 job 挂入 `s_orphan`，下轮先非阻塞回收，未结束则本轮不发新查询；只对需要查询的侧（needLeft/needRight）取 job 输出 |

另外为测试加了**仅 `MOD_DEBUG` 生效**的隔离点（release 已核对不含相关字符串）：`SSC_RATING_HOST` / `SSC_RATING_PORT` 指向本地 mock；`state.cpp` 的 `SSC_ADDR_PROFILE1/PROFILE2/INPUTMGR` 地址宏默认值与原值一致。

`/W4` 全量编译无实质告警（只剩库头文件未使用参数、个别未用局部变量等噪音）。

## 二、白盒审查过、判定为预期行为/不作改动的点

- `State_Sample` 的 SEH 包裹、`GetSideCharId` 非法 id 回退 CharacterManager、`CardOpacity` 钳制 0–255、`ApiTimeoutMs` 钳制 500–60000、`CacheSeconds` 钳制下限 180。
- `window_hook.cpp`：vtable slot 41 每帧重打补丁（上轮根因修复）为有意设计；`SyncBackbufferToClient` / `SyncWindowFullscreenState` / `WatchThreadProc` 等无调用遗留代码继续保留（不改变行为，避免动大文件引入回归）。
- 渲染状态：`StateGuard` 保存/恢复 RT、视口、shader、采样器等已在渲染测试中实际跑通。

## 三、黑盒测试

### 1. 逻辑单元测试 `tests/test_logic.cpp`（配合 `tests/mock_rating_server.py`）

结果：**162 checks, 0 failures**（日志 `tests/build/test_logic.log`，mock 请求记录 8 条）。

覆盖用例：
- config：出厂 ini 默认值、空文件默认值、文件缺失默认值、各类越界钳制、`Font.Scale` 端点与非法值、FaceName 回退；
- 名字解码：CP932 日文、CP936 中文、UTF-8、trim/控制字符/空串；
- 可见性：选人/对战/回放/观战各场景与开关；
- 名字来源：离线 profile 优先、联机名优先、回放文件名解析、非法回放路径回退 profile；
- 角色与必杀：4 槽角色 skillMap、随机角色 / 非法 id 回退、初始全 0 skillMap；
- 牌库/手牌：手牌+牌库+已消耗分配、重复卡匹配、牌库抽空后未占用应标已消耗（本次修复点）、无战斗牌组回退 profile 并演示前 5 张手牌、非对战场景不高亮；
- 评级：首次查询与 WIN/LOSE 预测、部分缓存命中只查新名字、全命中不发请求、notFound 缓存、对局结束强刷、慢服务器硬超时（500ms 超时）、HTTP 500 后失败退避。

### 2. D3D9 渲染黑盒测试 `tests/test_render.cpp`

结果：**12/12 场景通过**，输出 `tests/build/render_out/*.png`（已目视与像素回读核对）：

| 场景 | 覆盖点 |
|------|--------|
| 01_battle_default | 2408×1433 默认对战：双卡、立绘、评级、WIN/LOSE、必杀等级、20 张卡组、手牌黄框、消耗变暗 |
| 02_longname_missing_rating | 长名截断、无名字占位、pending、N/A、随机/非法角色兜底 |
| 03_no_rating_no_skill | 关闭 Rating / 必杀等级显示 |
| 04/05_scale_0.8 / 1.25 | `Font.Scale` 缩放 |
| 06_1920x1080 | 16:9 1080p |
| 07_1840x1080_narrow | 窄侧栏（压缩但不隐藏） |
| 08_1680x1080_too_narrow | 侧栏低于 `MinSideWidthPx` → 不绘制 |
| 09_opacity_90 | `CardOpacity` 生效 |
| 10_deck_all_used | 牌库全消耗变暗 |
| 11_very_long_names | 超长中/英文名缩小 + `…` 截断 |
| 12_eight_hand_cards | 8 张手牌全部高亮 |

### 3. 实机冒烟（th123 主游戏，dev 版）

- 19:22 启动 → `config` 读取正常、`window 2500x1488`、`CreateDevice windowed wide backbuffer 2408x1433`、vtable 补丁 `Reset/Present/SetRT/Begin` 全部成功；
- 运行 ~3 分钟（标题界面、按 Z 进入菜单）：`vt41==want41`、`vtRepair=0`、`rtdbg begin+124/2s`（≈60fps），`scene=0→2`，无 SEH、无 render-halt、无崩溃日志；
- 19:25 已关闭测试进程。交互式流程（选人→对战→开卡/天气→回放、Alt+Tab、Alt+Enter、拖拽等比缩放）未在本次完成——用户要求“别影响我电脑操作，这些后台整”，之后不再做前台键鼠注入与截屏。

## 四、回归结果与产物

- 逻辑单测：162/162 通过；渲染黑盒：12/12 通过；`/W4` 编译检查通过；实机冒烟通过。
- release 构建：`build/release/SokuStreamCard.dll`（364544 字节，x86，导出 `CheckVersion`/`Initialize`，无 debug 字符串）→ 已部署到 `D:\galwork\xinze\th123\modules\SokuStreamCard\SokuStreamCard.dll`（部署目录保留原 `SokuStreamCard.ini` 的 `[Window]` 段，旧 dev 日志已清）。
- 发行包：`dist/SokuStreamCard-v0.1.0.zip`（11,239,525 字节，根目录 `SokuStreamCard/`，含 mod.json、README.md、dll、ini、503 张 assets；最终版为性能优化后的 release），`dist/SokuStreamCard-v0.1.0.zip.sha256` = `804975d159f9f04961055612f6a3c412623a68ef01da4123b289c13a85c7cd8d`；zip 内 DLL 与部署到主游戏的 DLL SHA256 一致（`4e5a5b90…a071`）。
- 文档：README 配置表/默认值/机制说明/已验证未验证边界已对齐代码并新增「自动化测试」一节；`mod.json` description 更新；`HANDOFF.md` 追加 19:35 记录。

## 五、性能（2026-12-23 追加，后台测量与优化）

针对“格斗游戏不能占用太多性能”，新增基准（`test_render.cpp` 中 `[bench]` 段、`test_logic.cpp` 中 `BenchState` 段）：

| 项目 | 优化前 | 优化后 |
| --- | --- | --- |
| `CardRenderer_Draw` CPU（2408×1433 双卡默认布局） | 0.242 ms/帧 | 0.119–0.125 ms/帧 |
| `CardRenderer_Draw` CPU（超长名字，逐帧缩字号） | 0.706 ms/帧 | 0.063–0.065 ms/帧 |
| `State_Sample`（可见对战场景） | 0.29 µs/次 | 0.30 µs/次 |

改动（`card_renderer.cpp` / `window_hook.cpp`）：

1. 顶点批处理：同纹理、同采样状态的相邻四边形合并为一次 `DrawPrimitiveUP`（TRIANGLELIST），纹理/采样状态只在切换时设置。
2. `MeasureTextW` 复用同一个 HDC 与按 (px,weight) 缓存的 HFONT；标题名字布局（字号收缩 + 截断）按 (名字, 宽度, 字号范围) 记忆化，不再每帧反复测量。
3. `GetText` 与图片缓存加 64 位哈希前置比较；图片查找路径改为 `const wchar_t*`，去掉每帧的临时 `std::wstring` 构造。
4. `MyPresent`/`MySwapPresent` 中的窗口维护逻辑（`RememberNormalWindow` / `ApplySavedWindowRect` / `ApplyPendingWindowRestore` / `KeepFullscreenOnTop` / `IsFullScreenWindow` / `EnsureWideWindow`）节流到 200ms 一次，其余帧零窗口 API 调用。
5. 缓存资源在 `CardRenderer_OnDeviceReset` 时统一释放（含字体/DC 与标题记忆化表）。

正确性回归：优化后 12 场景 PNG 与优化前 25 张截图（含 prev_*）逐字节 SHA256 完全一致；逻辑单测 162/162 通过；渲染 12/12 通过；dev/release 重新构建成功并重新部署 release。

## 六、尚未覆盖 / 已知限制

- 20 个角色未逐一实机；多显示器/超宽屏未实机；`SokuDirectXOptimizations` 的 `use_d3d9ex=1` 路径未验证。
- 交互式实机对战流程（见上）未在本次回归中完成。
- `rating_client` 的网络行为用本地 mock 验证（HTTPS 线上接口仅在上轮实测过正常返回）；超时/退避逻辑与线上共用同一代码路径。
## 七、2026-12-23 追加：等级分先闪 N/A 的修复

现象：进对局/选人后卡片先显示 `N/A`（可能多次），过一会儿才出现等级分。根因与修复：

1. `Rating_PresentNamesEx`：进程启动后第一次查询（`s_pub.hasAttempt==false`）不会标 pending → 卡片直接显示 `N/A` 直到首包返回。现在只要名字变化且（首次 或 与上次结果名字不同）就清快照并置 pending（显示 `...`）。
2. worker：请求失败（超时/断网/HTTP 错）时立即清 pending → 闪 `N/A`，退避重试成功才显示等级分。现在连续失败 <3 次保留 pending（对应侧），连续失败 3 次后才显示 `N/A`。
3. 默认 `ApiTimeoutMs` 3000ms 对线上 1–3s 的响应过于紧，首次查询容易硬超时 → 默认和 ini 改为 8000ms。

测试：`test_logic.exe` 更新并新增断言（首次查询立即 pending、超时第 1 次失败 pending 保留且 3 次失败<20s 清 pending、HTTP 500 退避期间 pending 保留至第 3 次失败），结果 **171 checks / 0 failures**。README 同步（ApiTimeoutMs 默认 8000、查询中/失败时显示语义）。

训练场 PracticeEx 面板残影：静态确认 PracticeEx/SokuLib 通过 hook 设备 vtable slot 16(Reset)/42(EndScene) 在游戏 EndScene 前把 ImGui 画进当前渲染目标；根因未定位，已部署带日志 dev 版待复现（见 HANDOFF 20:05 条目）。
## 八、2026-12-23 追加：训练场 PracticeEx 面板“叠起来/残影”根因与修复

截图确认屏幕上有两份面板：4:3 内容区一份正常大小（由 640×480 s_gameRT 经 StretchRect 放大），左上角一份 640×480 物理像素的小面板。

根因：`ComposeFrameImpl` 在 Present 线程合成后把设备留在 `s_backBuffer`（2408×1433）+ 全屏视口 + 无深度。游戏线程之后在 EndScene 调用时，PracticeEx/SokuLib 的 ImGui 钩子（hook 设备 vtable slot 42）用 ImGui 自己的 viewport=DisplaySize(640×480) 把面板画进当前 RT —— 此时当前 RT 是后缓冲，于是面板在左上角又画了一份 640×480 的。

修复：`ComposeFrameImpl` 末尾（cards/EndScene 之后）恢复 `SetRenderTarget(0, s_gameRT)`、`SetDepthStencilSurface(s_gameDepth)`、viewport 640×480，然后才 Release curRT。dev/release 重编、重打包（zip sha256 f0ce184d…87481b7d），部署目录为含修复的 dev。
## 九、2026-12-23 追加：残影真正根因（跨线程 D3D9 设备竞争）与修复

仅还原 RT 的修复不够（用户复测仍出现）；读 dev 日志确认无 offscreen RT、无 Reset、无其他异常，begin/compose≈2:1/3:1 且 SokuLib ImGui 使用 vtable BeginScene（其自己的 scene）。真正根因：合成原在 SokuDirectXOptimizations 的 Present 线程执行，与游戏线程（其中 SokuLib/PracticeEx 的 EndScene 钩子在渲染 ImGui）并发操作同一 D3D9 设备，互相改写 RenderTarget/视口 → ImGui 有一份画进了后缓冲左上角。

修复：合成挪到游戏线程——Present 线程只置 `s_composeRequested` 并调原 Present；`MyBeginScene` 开头消费请求执行 `SafeComposeFrame`。设备变为单线程访问。dev 重部署（sha 7a65b983…），zip sha256 21577ea6…c79494c。
## 十、2026-12-23 追加：残影最终根因（PracticeEx inline hook 了 d3d9 的 EndScene）与修复

诊断 dev 版在设备 vtable slot 42 装了 `MyEndScene`（只转调 d3d9 原版 EndScene，再加 dev 日志）并在 21:36 会话实测：残影消失；日志确认 `g_pd3dDev == s_dev`（SokuDirectXOptimizations 这次没有包装设备）、EndScene 调用方为 `SokuLobbiesMod.dll+0xB3AD4`。

根因：PracticeEx/SokuLib 的钩子不是改 vtable 槽位，而是**从 vtable 读出当前 slot 42 的函数地址后对该函数做 inline hook（改函数开头 5 字节 jmp）**。
以前我们不占 slot 42 → 它把 d3d9 的 EndScene 原函数 inline hook 了 → 我们 `ComposeFrameImpl` 画卡片的 `s_origBeginScene/s_origEndScene` 段也调用同一个被 hook 的函数，此时 RT=后缓冲、视口 640×480 → 每帧合成时又触发一遍 PracticeEx 的 ImGui 绘制 → 小面板被烙在后缓冲左上角（大面板则是正常 pass 的 EndScene 在 s_gameRT 里画的）。这也解释了前两轮“还原 RT/视口”“合成挪到游戏线程”都没用的原因。

修复：`MyCreateDevice` 时用 `MyEndScene`（转调保存的 d3d9 原版）抢占 slot 42（release 也装）。PracticeEx 安装时从 vtable 读到的是 `MyEndScene` → inline hook 落在我们函数上；我们合成里调的是 d3d9 原版 EndScene（不再被 hook）→ 残影消失。正常 pass 链：游戏 → SokuLobbies → (PracticeEx hook →) MyEndScene → d3d9 原版，面板照常显示。另在合成 cards 段的 `s_origEndScene` 调用前把 RT/视口切回 s_gameRT(640×480) 做兜底（防别的 mod 直接 inline hook d3d9 原版 EndScene）。
dev/release 重编；zip 重打（sha256 `afc2d58b2323431b76fba881438fa670995cc6dc4040aa3fa73f8df058b66c21`）；部署 release（sha256 `2e4e7d5c666bacc4f637e64e043475c5f52b598da65fcd48b7f1043361a2a305`）到主游戏。
## 十一、2026-12-23 追加：开带耗材符卡冻结回归（自愈检查被挪进 MyBeginScene 导致死锁）与修复

用户反馈“之前开卡崩的 bug 变回来了”。原因：上一轮为修残影把合成从 Present 线程挪到 `MyBeginScene`，同时 slot 41 的 vtable 自愈检查也只剩 `ComposeFrameImpl`（= 只在 MyBeginScene 里）会跑。开带耗材符卡/天气时 slot 41 被写回 d3d9 原版 BeginScene → `MyBeginScene` 不再被调用 → 合成不跑 → 自愈也永远跑不到（旧版合成在 Present 线程所以还能自愈）→ 画面冻结。

修复：`EnsureDeviceVtablePatched(where)` 检查并重打 16/17/37/41/42 五个槽（记录替换者模块+偏移）；除 `ComposeFrameImpl` 外，在 `MySwapPresent`（Tweak 渲染线程每帧调，不依赖 slot 41）和 `MyPresent` 里也调用。dev+release 重编，部署 release（sha256 `2c5ba2b3ac34d982f119a98800419ae98379ade2559c52071f31e97ea4fe2c02`），zip sha256 `5d3b9b1f1744690e8222996616889fbb930881138631c3412bea07b23ba1adb7`。
## 十二、2026-12-23 追加：全屏后“右边闪一下、左边不渲染”（minSide 阈值没按 DWM 拉伸系数换算）

现象：全屏后左边卡片不渲染，右边闪一下。

根因：全屏（WindowResizer/窗口铺满显示器，或最大化）后客户区变成 2560×1600，但后缓冲还是 1672×995（被 DWM 拉伸显示）。合成时把 4:3 内容区按窗口客户区算好后再映射回后缓冲坐标：content=(139,0,1532,995) → leftW=139、rightW=140（取整差 1px）。`CardRenderer_Draw` 的 `minSide = cfg.minSideWidthPx(140)` 是“屏幕像素”阈值却直接和后缓冲坐标的 leftW/rightW 比较 → 左 139<140 被跳过不画；右 140>=140 勉强画出来（布局突变看起来闪一下）。

修复：`CardRenderer_Draw` 增加 `clientToBackbuffer` 参数（=后缓冲宽/客户区宽，窗口 1:1 时为 1，全屏拉伸时≈0.653），把 minSideWidthPx 乘上它换算到后缓冲像素再比较（140*0.653≈91 → 139/140 都 ≥阈值，双侧都画）。tests/test_render.cpp 调用补 1.0f；test_render 12/12 通过、bench 不变（0.121 / 0.066 ms）。
部署 release sha256 `36d59101625129a43908868f3c1da5f60b81147d8991addb9673f90b6a0c397c`；zip sha256 `5593a03eebcc316013886474866e4727d320c0eeebce8b44388bffa135610ec3`。
## 十三、2026-12-23 追加：必杀卡“LV 0”数字出格子（固定最小字号超过徽章宽度）

现象：必杀等级格子里，徽章右侧的大号“0”溢出徽章底板（全屏/窄侧栏时最明显）。

根因：徽章字号 `tagPx=max(8, 9u)`、`numPx=max(14, 23u)` 的最小值是按后缓冲像素写死的；全屏被 DWM 拉伸后布局单位 u≈0.77，格子内的徽章底板 infoW 只有 ~20px，而最小字号下 “LV”+数字总宽 > infoW，数字被画到板外。

修复：测量出 tagW/numW 后按 `badgeAvail = infoW - 3u` 等比缩字号（最多 4 轮，下限 5px）再重取文本纹理，保证 LV+数字总落在徽章底板内。新增渲染测试 13_fullscreen_stretched（1672×995, content=(139,0,1532,995), fx=0.653）模拟全屏拉伸：修复前“0”明显出格，修复后左右两侧的 LV 0 均完整落在板上；13 个场景全 [ok]，bench 不变（~0.12 / 0.06 ms）。
部署 release sha256 `d11df9e29e1ba64df2c094881403509e61727d1164be622e41f2d89e76d90c6a`；zip sha256 `fc705fd97686580cba8a628dbb7bf26df007fd0388ece9c296785f894fbb0d57`。