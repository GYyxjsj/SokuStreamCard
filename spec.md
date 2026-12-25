# SokuStreamCard spec

> **状态**：v1.1 已实现（对应模组版本 `0.1.0`）  
> **模组名**：`SokuStreamCard`（目录、`SokuStreamCard.dll`、`SokuStreamCard.ini`、`SokuStreamCard.log`、`mod.json` 的 `name`/`main` 统一）  
> **作者署名**：`一切安好`  
> **适用模板**：SokuMods Mod 开发模板 v1.1（2026-12-17）  
> **适用游戏**：东方非想天则 12.3（`th123.exe`，32 位；`TARGET_HASH = DF 35 D1 FB C7 B5 83 31 7A DA BE 8C D9 F5 3B 2E`）  
> **基线库**：`SokuMods-dev`（`include/swrs.h`、`include/nlohmann/json.hpp`、`include/directx/*`，本地副本无 `.git`，未记录 commit）

---

## 1. 功能描述

### 做什么

1. **无边框全屏 + 4:3 居中留黑区**
   - 通过 IAT 钩住 `CreateWindowExA`，把窗口类 `th123_110a` 的窗口改为 `WS_POPUP | WS_VISIBLE` 并铺满主显示器。
   - 通过 `CreateDevice` 钩子把后缓冲设为窗口客户区大小（`Windowed=TRUE`），游戏本体仍渲染到 640×480 离屏 RT，然后在交换链 `Present` 中清黑、`StretchRect` 等比居中放大到后缓冲（左右自然形成 pillarbox 黑区）。
   - 启动时设置进程为 Per-Monitor V2 DPI 感知，避免 150% 缩放下逻辑分辨率被 DWM 拉伸。
2. **左右黑区原生 D3D9 卡片渲染**
   - 在交换链 `Present` 钩子中，用 D3D9 固定功能管线（预变换顶点 `DrawPrimitiveUP`）+ GDI 文字纹理缓存直接绘制，不依赖浏览器/网页 Overlay。
   - 左右两张全高竖卡，无左右外边距、贴靠屏幕边缘与上下边缘（仅黑区超过 420u 时限宽居中）：上部约 30% 高度的角色主题色渐变 + 角色立绘大区（PNG 按高度 cover 居中裁剪，右卡水平镜像；底部渐变压暗，只叠加玩家名，不显示 P1/P2 与角色名）→ `RATING` 大字 → 绿色 `WIN +x` / 红色 `LOSE -y` → 必杀等级区（左侧技能卡缩略图，右侧 `Lv N` 与 4 格进度点，帕秋莉 5 行；不显示方向数字）→ 底部 **20 张卡组 5 行 × 4 列无间隙**网格（手牌粗亮黄框，已消耗变暗）。
   - 图片资源取自 SokuStreaming 的 `static/img/characters`（20 张角色立绘）、`static/img/cards`（系统卡/技能卡/必杀卡全部 483 张卡图）与 `static/img/stats` 中调研口径，随模组放在 `assets/`，由 GDI+ 解码为 D3D9 纹理并缓存；资源缺失时回退为暗色占位/文字兜底。
   - 20 张卡组来源：优先战斗内 `CharacterManager` 的 `deckInfo.deckCopy/hand/deck`（`+0x59C/+0x5E8/+0x5B0`），读不到时回退到 `Profile` 的 `cards[角色][0]`（`Profile+0x1AC`，`Dequeue<unsigned short>`，每角色 4 套 20 张卡组）。
   - 卡片宽度 = 单侧黑区宽 − 2×边距，上限 420 个基准单位；`u = 屏高 / 1080 × Font.Scale`；单侧黑区宽低于 `MinSideWidthPx` 时隐藏。
3. **配置化控制**
   - `SokuStreamCard.ini` 控制无边框全屏、黑区最小宽度、选人/回放显示、卡片透明度、必杀等级/评级显示、字体/缩放、评级查询开关/超时/缓存。
4. **开发/发行双构建**
   - 开发版定义 `MOD_DEBUG`，写 `SokuStreamCard.log`；发行版不定义 `MOD_DEBUG`，`LOGF`/`LOG_ONCE` 编译为空。

### 不做什么

- 不启动 HTTP 服务、外部浏览器或网页 Overlay。
- 不修改对战逻辑、联机同步包、血量、灵力、帧数据或判定。
- 不在渲染线程做同步网络请求或每帧文件日志 IO。
- 不附带本机路径、游戏本体 exe/dll、编译器工具、未授权第三方素材或开发模板。

---

## 2. 技术方案（实现回填）

### 2.1 路线

- **接口基座**：SWRSToys / SokuModLoader 导出契约 `CheckVersion` / `Initialize`，`DllMain` 为空。
- **无 Detours**：本地 `SokuMods-dev` 无 Detours 头文件/库，全部使用 IAT patch、thunk 5 字节近跳、设备/交换链虚表 patch 自实现 hook；调用原函数前动态读取 IAT 槽以保留其他 mod 的钩子链。
- **上游对照**：
  - SokuLib 源码来自本地 `SokuLib/src/*.hpp` 与 `th123_disasm.txt`（用于核对偏移）；
  - 必杀等级读取方式与角色技能方向顺序对照 `SokuStreaming` 的 `updateOverlay.js`；
  - 等级分接口从本地 `TrueRelative.dll` / `SokuLobbiesMod.dll` 提取并联网验证。

### 2.2 实际地址与数据来源清单

| 数据 / 能力 | 实际地址 / 来源 | 用途 |
| --- | --- | --- |
| 目标 exe 哈希 | `TARGET_HASH[16]`（`swrs.h`） | `CheckVersion` 校验 |
| 代码段/只读段范围 | `text=0x00401000/0x00456000`，`rdata=0x00857000/0x0002B000` | 虚表补丁 `VirtualProtect` |
| `Direct3DCreate9` thunk | `0x0081F6B8`（`ff 25 a0 72 85 00`），IAT 槽 `0x008572A0` | 5 字节近跳；动态取 `[0x8572A0]` 作为原函数 |
| `IDirect3D9::CreateDevice` | `Direct3DCreate9` 返回对象虚表 slot 16 | 改后缓冲为窗口客户区大小并安装设备钩子 |
| `CreateWindowExA` IAT | `0x008571E4` | 改 `th123_110a` 为无边框全屏 |
| `GetWindowInfo` IAT | `0x008571F8` | 返回固定 640×480 客户区 |
| 场景 ID | `g_sceneIdNew = 0x008A0040` | 3/8/9 选人；5/13/14/15 对战/观战 |
| 主/子模式 | `0x00898690` / `0x00898688` | 回放/观战判定 |
| 联机名指针 | `g_pnetObject = 0x008986A0`，P1/P2 在 `+0x04` / `+0x24` | 联机名优先 |
| 本地 profile 名 | `profile1=0x00898868`、`profile2=0x00899054`，名字 `VC9STRING` 在 `+0xB4` | 离线/兜底名字（已反汇编确认，`swrs.h` 注释里的 `0x885848` 已失效，未使用） |
| 左右角色 ID | `0x00899D10` / `0x00899D30` | 0–19 角色，20=随机；角色表 21 项（名称/简称/主题色/技能方向） |
| 必杀等级/角色 | `CBattleManager` 的左右 `CharacterManager*` 在 `+0x0C`/`+0x10`；角色 ID `+0x34C`、score `+0x573`、`skillLevels[16] +0x6A4`、`skillMap[16] +0x6C4` | `skillMap[i]` bit0–6=等级、bit7=未使用；只取 level>0，按 `i % moveCount` 槽位覆盖；`skillLevels` 仅调试日志 |
| 渲染虚表 | `CBattleManager` 虚表 `+0x38` Render、`CSelectSV`/`CSelectCL` 虚表 `+0x08` Render（`swrs.h` 常量） | 仅日志/保留回调，不在此绘制 |
| D3D9 设备虚表 | index 16 Reset、17 Present、34 StretchRect、37 SetRenderTarget、39 SetDepthStencilSurface、41 BeginScene、42 EndScene、47 SetViewport | 保存原指针后覆盖 Reset/Present/SetRenderTarget/BeginScene |
| 交换链 Present | 设备 `GetSwapChain(0)` 的 `IDirect3DSwapChain9` 虚表 slot 3（offset `+0x0C`） | 游戏不调设备 Present，`0x401078` 调交换链 Present，故必须钩此槽 |
| 评级 API | `POST https://soku.cleista.cc/api/v1/ratings/players` | 请求 `{"names":[...]}`，解析 `players[].query/rating/rd` 与 `notFound` |
| 评级别名/导出 API | `/api/names/profiles?name=`；`/api/v1/ratings/export.json`（约 3.5MB） | 仅调研确认，未在模组中使用（避免流量） |

### 2.3 模块划分（实际文件）

- `common.h`：`swrs.h`、日志宏（`MOD_DEBUG` 写 wchar 路径 `SokuStreamCard.log`、`LOG_ONCE`）、UTF-8→Wide 等小工具。
- `config.h/cpp`：`GetPrivateProfile*W` 读取全部 INI 键并做范围钳制。
- `state.h/cpp`：`State_Sample()` 输出只读 `MatchSnapshot`；场景可见性逻辑；网络/本地名字读取与 CP932→UTF-8 解码；技能解析；角色表。调试版支持 `SSC_TEST_NAMES` / `SSC_TEST_SKILLS` 环境变量覆盖（仅 `MOD_DEBUG`，发行版不包含）。
- `rating_client.h/cpp`：后台线程 + WinHTTP 直连（失败回退默认代理）+ `nlohmann::json` 解析 + 缓存 + 预测计算；`Rating_PresentNames` / `Rating_GetSnapshot` 通过临界区发布快照。
- `card_renderer.h/cpp`：D3D9 卡片绘制、GDI 文字纹理缓存（managed texture）、GDI+ PNG 立绘/技能卡缩略图加载与纹理缓存、状态保存恢复、`CardRenderer_OnDeviceReset` 清缓存。`state` 的 `CharInfo` 增加 `assetName` / `skillPrefix` 映射到资源路径。
- `window_hook.h/cpp`：IAT patch、thunk patch、DPI 感知、`CreateDevice`/`Reset`/`Present`/`SetRenderTarget`/`BeginScene`/swapchain Present 钩子、640×480 离屏 RT 与 4:3 合成、DisplayManager 检测退让、无边框守护线程。
- `main.cpp`：日志实现（仅 `MOD_DEBUG`）、`CheckVersion`/`Initialize`/`DllMain`、`CBattleManager`/`CSelectSV`/`CSelectCL` 虚表渲染钩子。
- `build/build.bat`：MSVC x86 构建脚本（`dev` / `release`），输出到 `build/dev` 或 `build/release`。

### 2.4 预测公式（实现回填）

上游 `TrueRelative 0.8.0` 只显示等级分/相对等级，**没有公开的胜负预测公式**，故本模组自定透明近似并在 README 中如实说明：

1. Bradley-Terry 期望胜率：\( p = 1 / (1 + 10^{(r_{opp} - r_{self})/400}) \)，钳制到 `[1e-6, 1-1e-6]`。
2. 固定 K=20：\( \Delta_{win} = 20(1-p) \)，\( \Delta_{lose} = 20p \)（同水平约 ±10 分，稍强方赢约 +8~9 / 输约 -11~12）。
3. 显示保留 1 位小数（`+%.1f` / `-%.1f`），不依赖 `rd`；对手未查到或网络失败时预测显示 `—`，评级显示 `N/A`。

### 2.5 兼容处理

- `CreateDevice` 原函数返回后检查交换链 Present 原指针是否位于 `DisplayManager.dll`；若是则判定 DisplayManager 激活，**不覆盖设备虚表**、释放交换链引用并退出 D3D 合成（由 DisplayManager 完成缩放，本模组不显示卡片，避免卡片被画进 640×480 捕获 RT 的破图）。若 DisplayManager 因加载 `WindowResizer` 自动停用，则其不接管 swapchain，本模组正常工作（已实测 `WindowResizer` + `SokuDirectXOptimizations`）。
- `WindowHook_Install` 最先设置 DPI 感知（`SetProcessDpiAwarenessContext(-4)`，失败回退 `SetProcessDPIAware`）。

---

## 3. 配置设计（`SokuStreamCard.ini`）

实现使用 W 版 API（`GetPrivateProfile*W`），随包 INI 保持纯 ASCII 键值（无中文注释），避免编码差异。

| 段 | 键 | 默认值 | 实际说明 |
| --- | --- | --- | --- |
| Display | BorderlessFullscreen | 1 | 1=启用窗口接管与 D3D 合成；0=不接管 |
| Display | MinSideWidthPx | 140 | 单侧黑区宽度低于该值时隐藏卡片 |
| Display | ShowInSelect | 1 | 选人场景（3/8/9）是否显示 |
| Display | ShowInReplay | 1 | 回放/观战（REPLAY / VSWATCH / BATTLEWATCH）是否显示 |
| Display | CardOpacity | 230 | 卡片底色透明度 0–255 |
| Card | ShowSkillLevels | 1 | 是否显示必杀等级区 |
| Card | ShowRating | 1 | 是否显示等级分与预测（仍需 Rating Enabled=1） |
| Font | FaceName | Microsoft YaHei | 字体名 |
| Font | Scale | 1.0 | 字号倍率（相对 1080p） |
| Rating | Enabled | 1 | 评级查询开关；0 时显示 N/A |
| Rating | ApiTimeoutMs | 3000 | 各网络阶段超时，钳制 500–60000 |
| Rating | CacheSeconds | 60 | 同名查询缓存秒数，钳制 ≥0 |

---

## 4. 验收记录

### 4.1 编译与产物

- [x] MSVC x86 零错误编译：`build.bat dev` 与 `build.bat release` 均通过（`/LD /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS`）。
- [x] `dumpbin /headers` 输出 `14C machine (x86)`。
- [x] `dumpbin /exports` 同时含 `CheckVersion` 与 `Initialize`。
- [x] `mod.json` 为 UTF-8 无 BOM，`name=SokuStreamCard`、`main=SokuStreamCard.dll`、`author=一切安好`、`version=0.1.0`、`configFiles=["SokuStreamCard.ini"]`。
- [x] 发行版不定义 `MOD_DEBUG`，`SokuStreamCard.log` 不会生成；zip 内无 `.log`。

### 4.2 游戏内行为（已实测，g0 测试实例）

- [x] 2560×1600（150% 系统缩放）无边框全屏；`WindowResizer` + `SokuDirectXOptimizations` 开启时后缓冲为物理分辨率 2560×1600，4:3 主画面居中 2133×1600，左右黑区约 213px。
- [x] 左右卡片对称、贴边全高；上部约 30% 为角色立绘大区（已实测灵梦/蕾米莉亚 800×800 与琪露诺/帕秋莉 513×513 PNG，右卡镜像、底部只叠玩家名正常），技能区显示放大的技能卡缩略图（灵梦/蕾米莉亚/琪露诺 4 行、帕秋莉 5 行）与 `Lv`/进度点，不显示方向数字；底部 20 张卡组显示为 5 行 × 4 列无间隙网格，手牌带粗亮黄框；整体不遮挡主画面。
- [x] 玩家名/角色/`RATING`/`WIN +x`/`LOSE -y`/等级分显示正常（测试时通过调试版 `SSC_TEST_NAMES` 指定 `uuz`/`liu` 以便查询真实评级；正式版直接读游戏内名字）。
- [x] 选人/切入阶段（scene=3）与对战场景（scene=5）均正常出卡；左右名字、角色、主题色随对局更新。
- [x] 必杀等级渲染：调试版注入等级 1–4 验证 `Lv N` 金色文字与 4 格进度点；读取口径与 SokuStreaming 一致（初始 `00 00 00 00 FF...` 时显示 `Lv —`）。
- [x] 等级分查询成功（`uuz`=1092、`liu`=1048）并显示预测 `+74.9/-96.8` 与 `+139.8/-108.3`；查询为后台线程，单次约 1.2–2.5s、响应约 2.1–2.2KB。
- [x] 查询失败/未找到/超时：保留旧快照或显示 `N/A`/`—`，无崩溃、不阻塞渲染（`WINHTTP_ACCESS_TYPE_NO_PROXY` 直连避免代理自动探测卡 3s 超时）。
- [x] DisplayManager 激活时自动退让：游戏画面由 DisplayManager 正常 4:3 缩放，无破图、无卡片；关闭 DisplayManager 后卡片恢复。
- [ ] 真实对局中技能升级后实时刷新（仅代码口径核对 + 调试注入验证）。
- [ ] Alt+Tab 切出切回、多局长时间稳定性（未做系统压力测试）。
- [ ] 16:9 / 21:9 / 多显示器 / 非 2560×1600 分辨率的逐一实机截图（公式自适应，但未逐一验证）。

### 4.3 部署与打包

- [x] 打包前备份目标目录同名文件；部署到 `<游戏根目录>\modules\SokuStreamCard\`，不删除用户原配置。
- [x] 发行包 `dist/SokuStreamCard-v0.1.0.zip` 顶层仅一层 `SokuStreamCard/`（dll/mod.json/ini/README/assets），外部 `dist/SokuStreamCard-v0.1.0.zip.sha256` 校验一致。
- [ ] 20 个角色立绘/技能卡图逐一对局验证（当前实测 4 名角色，其余资源文件已按同名规则打包并存在）。
- [x] README 写清机制、地址清单、配置、卸载、已验证/未验证边界、预测口径，不含本机绝对路径。

---

## 5. 风险点与未验证边界

1. **DisplayManager 冲突**：两者同时激活时本模组自动退让（无卡片），不会尝试同时接管；README 已明确要求禁用其一。若未来需要共存，需改为在 DisplayManager 完成合成后的最终后缓冲上叠加绘制（如内联 hook d3d9 真实 Present），本次未实现。
2. **D3D9Ex / 包装设备**：`SokuDirectXOptimizations` 的 `use_d3d9ex=1` 会把设备包装为 9Ex 对象，虚表钩子可能作用在包装层，未验证；建议 `use_d3d9ex=0`。
3. **窗口与输入**：无边框全屏改变了窗口矩形；在现有 2560×1600 单主显示器上测试无点击偏移，但多显示器/非主屏全屏、Alt+Tab 后焦点行为未系统验证。
4. **D3D 状态**：卡片绘制在 `BeginScene/EndScene` 内部保存并恢复 D3D9 状态（纹理、FVF、采样、混合、剔除、Z、Viewport 等），Reset 时销毁字体纹理缓存重建。
5. **网络与隐私**：仅在看到玩家名时向 `https://soku.cleista.cc` 发送玩家名数组（约 2KB 以内），不发送任何本机信息；Alias/export 接口未使用。若网络不可用，显示 `N/A`/`—`。
6. **预测口径差异**：WHR 等级分是真实数据；预测分差为文档化的近似公式，不是第三方未公开的公式。
7. **版本校验**：`th123.exe` 任一字节变化都会导致 `CheckVersion` 拒绝加载。
8. **编码**：源码统一 UTF-8 + `/utf-8`；路径与配置 API 全部使用 W 版；玩家名按 CP932 解码后再转 UTF-8；AI 名查不到评级属正常。