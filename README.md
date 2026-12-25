# SokuStreamCard

适用于东方非想天则 12.3（`th123.exe`，32 位）的 SokuMods 模组：把游戏放进**可拖动等比缩放的宽屏窗口**（或 `BorderlessFullscreen=1` 的旧式无边框全屏）里，让 4:3 主画面居中、左右留出卡片区，并在左右区用 D3D9 原生渲染直播风格的对战卡片，显示：

- 玩家名与当前角色（玩家名叠在角色立绘底部，不显示 P1/P2，不显示角色名）
- 角色代表色的全高卡片（无外边距、贴靠屏幕边缘；上部约 30% 高度为角色立绘区；立绘取自 SokuStreaming 的 `static/img/characters`）
- 当前等级分（WHR Rating）
- 本局胜负预测分差（绿色 `WIN +x` / 红色 `LOSE -y`；Elo K=20 口径，均势约 ±10 分）
- 各必杀技的**技能卡缩略图**（取自 SokuStreaming 的 `static/img/cards`）与当前必杀等级（`Lv 1..4` + 进度点，不显示 236/214 等方向数字）
- 底部 **20 张卡组**（5 行 × 4 列、卡与卡无间隙；来源于战斗牌组/Profile 保存卡组）：手牌用**加粗亮黄框**，已消耗的牌**变暗**

不启动浏览器或网页 Overlay，不修改游戏对战逻辑、血量、灵力、帧数据或联机同步包。评级查询在独立后台线程异步执行，不阻塞渲染线程。

## 运行要求与兼容性

- 游戏：东方非想天则 12.3（`th123.exe`）；`CheckVersion` 会校验目标哈希，版本不符时拒绝加载。
- 已实测环境：Windows 11，2560×1600（150% 系统缩放），`WindowResizer` 1.0.0 与 `SokuDirectXOptimizations`（`use_d3d9ex=0`）同时启用；游戏以每显示器 DPI 感知（Per-Monitor V2）运行。默认 `BorderlessFullscreen=0` 时为宽屏窗口（启动时客户区约 2500×1488，后缓冲同大小），4:3 主画面居中，左右为卡片区。
- `WindowResizer`：兼容。本模组会接管窗口为无边框全屏并保持 4:3 居中。
- `SokuDirectXOptimizations`：在 `use_d3d9ex=0` 时兼容并已实测；若开启 `use_d3d9ex=1`，设备会被 9Ex 包装，本模组与其他 D3D9 窗口模组一样可能无法正确接管，建议保持 `use_d3d9ex=0`。
- **`DisplayManager`：冲突，请勿与其同时激活。** DisplayManager 自己的缩放管线与本模组的离屏 RT + 居中合成会互相覆盖（卡片会被画进 640×480 捕获目标再放大）。模组启动时会检测 DisplayManager 是否已接管 swapchain Present：
  - 若检测到它处于激活状态，本模组会**自动退让**：保留 DisplayManager 的全屏/4:3 缩放，不显示卡片，并且不破坏画面；
  - 若同时加载了 `WindowResizer`，DisplayManager 会自行停用（pass-through），此时本模组正常工作；
  - 想在 DisplayManager 环境下显示卡片，请在加载器里禁用 DisplayManager（或直接不勾选它）。
- 其他独占全屏/窗口缩放类模组（如 IntegerFullscreen、ExclusiveFullscreen）未测试，建议不要同时启用。

## 安装与卸载

### 安装

1. 将发行包里的 `SokuStreamCard` 文件夹解压到 `<游戏根目录>\modules\SokuStreamCard\`，确保目录内有：
   - `SokuStreamCard.dll`
   - `SokuStreamCard.ini`
   - `mod.json`
   - `README.md`
   - `assets\characters\`（20 张角色立绘 PNG）
   - `assets\cards\`（系统卡、各角色技能卡/必杀卡缩略图 PNG，含 `system\` 子目录）
2. 用 SokuLauncher / SokuModLoader 启用 `SokuStreamCard`（或按你的加载器习惯在 `SWRSToys.ini` 的 `[Module]` 中登记 `modules/SokuStreamCard/SokuStreamCard.dll`，并在 `ModLoaderSettings.json` 中将其设为 `enabled: true`）。
3. 启动游戏。正常进入游戏后窗口为宽屏窗口，4:3 主画面居中，左右区域出现 P1 / P2 卡片（`BorderlessFullscreen=1` 时为无边框全屏占满主显示器）。

### 卸载

1. 在加载器中禁用 `SokuStreamCard`，或从 `SWRSToys.ini` / `ModLoaderSettings.json` 中移除对应条目。
2. 删除 `<游戏根目录>\modules\SokuStreamCard\` 文件夹即可。模组不写注册表，不修改游戏本体文件。

## 配置（`SokuStreamCard.ini`）

配置文件位于模组 DLL 同目录，采用 Windows INI 格式（当前文件为纯 ASCII 键值，不带中文注释，可直接用记事本编辑）。修改后重启游戏生效。

| 段落 | 键 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `Display` | `BorderlessFullscreen` | `0` | `0`（默认）=不接管窗口样式与全屏热键，游戏以可拖动等比缩放的宽屏窗口运行（拖拽窗口边缘等比缩放、记住窗口位置，D3D 合成与左右卡片照常工作）；`1`=旧的纯无边框全屏方式（`CreateWindowExA` 改 `WS_POPUP` 占满主显示器 + 低级键盘钩子接管 `Alt+Enter` / `1` `2` `3` 热键） |
| `Display` | `MinSideWidthPx` | `140` | 单侧黑区宽度低于该像素时隐藏卡片；16:9 的 1080p 约 240px，16:10 的 1600p 约 214px |
| `Display` | `ShowInSelect` | `1` | 选人场景（场景 3/8/9）是否显示卡片 |
| `Display` | `ShowInReplay` | `1` | 回放/观战（子模式 REPLAY、主模式 VSWATCH、BATTLEWATCH）是否显示卡片；普通对战始终显示 |
| `Display` | `CardOpacity` | `230` | 卡片底色不透明度，`0`–`255` |
| `Card` | `ShowSkillLevels` | `1` | 是否显示必杀技能区 |
| `Card` | `ShowRating` | `1` | 是否显示等级分与胜负预测（还需要 `[Rating] Enabled=1`） |
| `Font` | `FaceName` | `Microsoft YaHei` | 卡片文字字体名（系统已安装的字体名） |
| `Font` | `Scale` | `1.0` | 字号缩放倍率（基准为 1080p 高度，合法范围约 0.1–10.0） |
| `Rating` | `Enabled` | `1` | 是否启用等级分 HTTP 查询；`0` 时卡片显示 `N/A` |
| `Rating` | `ApiTimeoutMs` | `8000` | 单次查询的总超时（毫秒）。查询放在独立线程里执行，超时即判失败并在后台回收；限制在 500–60000。线上接口正常 1–3 秒返回，超时太短会在首次查询时先判失败 |
| `Rating` | `CacheSeconds` | `180` | 同一对玩家名的缓存时间（秒），**最小 180**（配置值低于 180 按 180 处理） |

示例：

```ini
[Display]
BorderlessFullscreen=0
MinSideWidthPx=140
ShowInSelect=1
ShowInReplay=1
CardOpacity=230

[Card]
ShowSkillLevels=1
ShowRating=1

[Font]
FaceName=Microsoft YaHei
Scale=1.0

[Rating]
Enabled=1
ApiTimeoutMs=8000
CacheSeconds=180
```

## 卡片布局

卡片宽度 = 单侧黑区宽度（无左右外边距，贴靠屏幕边缘与上下边缘；仅在黑区超过 420 个 1080p 基准单位时居中限宽，`u = 屏高 / 1080 × Font.Scale`）。整张卡片为全高竖卡，布局从上到下：

1. 角色立绘区（约占卡片高度 30%，贴边全宽）：角色 PNG 按高度 cover 铺满、水平居中裁剪（右卡水平镜像），顶部渐变压暗；**玩家名（机签名）**大字放在卡片最顶部居中，不显示 P1/P2，也不显示角色名
2. `RATING` 与等级分大数字
3. 胜负预测：绿色 `WIN +x.x` 与红色 `LOSE -y.y`
4. 必杀等级区：每个技能槽一行，左侧为放大的技能卡缩略图（帕秋莉为 5 行），右侧为 `Lv N` 或 `Lv —` 以及 4 格等级进度点；不显示方向数字
5. 20 张卡组区（**5 行 × 4 列、卡与卡无间隙、贴满卡片宽度**）：按 `SokuStreaming` 的 `getCardImage` 规则映射卡图；手牌排在最前并加**粗亮黄框**，已消耗的卡**变暗**

如果 `assets` 缺失或某张图未找到，会退回暗色占位框/文字兜底。直接跳转开局等读不到战斗手牌的测试路径下，会用卡组前 5 张演示手牌黄框。

## 等级分与胜负预测

### 数据来源

- 接口：`POST https://soku.cleista.cc/api/v1/ratings/players`
- 请求体：`{"names":["玩家名1","玩家名2"]}`（同名时去重为一个名字）
- 响应：JSON，含 `players: [{ query, name, rating, rd, games, characters, ... }]` 与 `notFound`
- 显示：`rating` 为 Whole-History Rating（WHR）等级分，卡片上显示整数等级分；`rd` 仅解析保留（当前预测公式不依赖 `rd`）
- 网络：WinHTTP 直连（`WINHTTP_ACCESS_TYPE_NO_PROXY`，失败时回退默认代理）；单次请求一般 1–2.5 KB，正常 1–3 秒返回。主线程只读快照，网络请求在工作线程中完成，名字变化后最多合并 200ms 再发起。

### 胜负预测分差公式（本模组口径）

上游 `SokuLobbyAssist / TrueRelative` 0.8.0 只显示等级分/相对等级，**没有公开胜负预测公式**，因此本模组采用透明、可复现的近似算法，不冒充上游原式：

- 期望胜率（Bradley-Terry / Elo 比例）：
  \[
  p = \frac{1}{1 + 10^{(r_{\text{opp}} - r_{\text{self}})/400}}
  \]
- 固定 K=20 的预期分差（同水平约 ±10 分，稍强方赢约 +8~9 / 输约 -11~12）：
  \[
  \Delta_{\text{win}} = 20 \times (1-p),\qquad \Delta_{\text{lose}} = 20 \times p
  \]
- 显示保留 1 位小数。只使用双方 `rating`，不依赖 `rd`。对手未查到（如 AI 名）或网络失败时预测显示 `—`。该公式是本模组的公开近似口径，不是 soku.cleista.cc 或第三方插件的未公开公式。

### 名称与状态

- 回放/联机/观战优先读取联机 profile 名（回放也走同一套名字），本地模式优先读取本地 `profile1` / `profile2` 玩家名（偏移见下）。
- 名字编码同时准备 CP932 / CP936 / UTF-8 候选发给接口，任一候选命中即显示该侧评分；命中后卡片优先显示接口返回的玩家名，兼容中文/日文机签。AI 名（如“AI｣ｨﾇ…”）通常查不到，属正常现象，显示占位符而不影响对局。
- 查询中保留旧结果并标记 pending（卡片显示 `...`，包括进程启动后的第一次查询）；接口明确查不到时显示 `N/A`；请求超时/失败时前两次仍保持 pending 并在后台按 5s/10s 退避重试，连续失败 3 次才显示 `N/A`，不会崩溃或卡帧。

## 实现机制与地址清单

### 导出契约

- `CheckVersion(const BYTE hash[16])`：与 `swrs.h` 的 `TARGET_HASH`（`0xDF35D1FBC7B583317ADABE8CD9F53B2E`）比较。
- `Initialize(HMODULE hMyModule, HMODULE)`：加载 INI、启动评级工作线程、安装窗口/D3D9 钩子与场景渲染钩子。
- `DllMain`：保持空实现。

### th123.exe 12.3 实际地址

| 用途 | 地址/方式 | 说明 |
| --- | --- | --- |
| `Direct3DCreate9` thunk | `0x0081F6B8`（`jmp dword ptr [0x008572A0]`） | 改写 thunk 为 5 字节近跳，动态读取 IAT 槽 `[0x008572A0]` 调原函数，保留其他 mod 的钩子链 |
| `CreateWindowExA` IAT | `0x008571E4` | IAT 替换；窗口类名 `th123_110a` 时改为 `WS_POPUP` 全屏并置为显示器矩形 |
| `GetWindowInfo` IAT | `0x008571F8` | 返回固定 `640×480` 客户区，保证游戏内部逻辑分辨率不变 |
| 场景 ID | `0x008A0040` | 3/8/9=选人；5/13/14/15=对战/观战 |
| 主模式/子模式 | `0x00898690` / `0x00898688` | 判断回放/观战 |
| 联机对象 | `0x008986A0`，P1/P2 名字指针在 `+0x04` / `+0x24` | 联机名优先 |
| 本地 profile | `profile1=0x00898868`、`profile2=0x00899054` | 名字为 `VC9STRING`，字符串对象在 `+0xB4` |
| 左右角色 ID | `0x00899D10` / `0x00899D30` | 角色 ID 0–19，20=随机；角色表 21 项（含中文名/简称/主题色/技能方向） |
| 对战管理器 | `CBattleManager` 实例，左右 `CharacterManager*` 在 `+0x0C` / `+0x10` | 仅对战场景存在 |
| 角色结构偏移 | 角色 ID `+0x34C`、`score +0x573`、`skillLevels[16] +0x6A4`、`skillMap[16] +0x6C4` | 必杀等级与 SokuStreaming 同口径：`skillMap[i]` 的 bit0–6 为等级、bit7 为未使用；取等级 >0 的项并按技能槽取最后一个 |
| 渲染虚表钩子 | `CBattleManager` 虚表 `+0x38`、`CSelectSV`/`CSelectCL` 虚表 `+0x08` | 仅日志与保留回调；真正绘制在 Present 钩子完成 |
| D3D9 设备/交换链 | `Direct3DCreate9` → `IDirect3D9` 虚表 slot 16 `CreateDevice`；设备虚表 index 16 Reset、34 StretchRect、37 SetRenderTarget、41 BeginScene；`GetSwapChain(0)` 的 `IDirect3DSwapChain9` 虚表 slot 3 `Present` | 游戏不调用 `IDirect3DDevice9::Present`，而是 `0x401078` 调交换链 Present，故必须钩 swapchain Present |

### 合成流程

1. `CreateDevice` 钩子把后缓冲改为窗口客户区大小（`Windowed=TRUE`，保留游戏请求的格式），并创建一块 `640×480` 离屏 RT（+ D24S8 深度）。
2. 游戏的所有 `BeginScene` / `SetRenderTarget` 被重定向到这块 640×480 RT，游戏仍按原始 640×480 渲染。
3. 在交换链 `Present` 钩子中：
   - 切回真实后缓冲，清为黑色；
   - 用 `StretchRect(..., D3DTEXF_LINEAR)` 把 640×480 RT 等比放大并居中到后缓冲（左右黑边由清屏自然形成）；
   - 开启/结束一次场景，用固定功能管线 + GDI 生成文字纹理 + `DrawPrimitiveUP`（预变换顶点）在黑区内绘制卡片；
   - 保存/恢复 D3D9 状态与视口，然后调用原 Present。
4. `Reset` 钩子会重建离屏 RT、深度与文字纹理缓存。
5. 默认宽屏窗口模式（`BorderlessFullscreen=0`）下：`WndProc` 子类化接管窗口拖拽/缩放，保持宽屏横向比例等比缩放，并把窗口位置与大小记到 `SokuStreamCard.ini` 的 `[Window]` 段，下次启动恢复；`BorderlessFullscreen=1` 时由低级键盘钩子处理 `Alt+Enter` / `1` `2` `3` 热键在无边框全屏与窗口间切换（该旧路径的 50ms 守护线程当前未启用）。
6. 进程启动时调用 `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`（失败回退 `SetProcessDPIAware`），使高 DPI 下后缓冲为物理分辨率。
7. 兼容检测：在 `CreateDevice` 后检查交换链 Present 原指针是否落在 `DisplayManager.dll`；若是则判定 DisplayManager 已激活，本次不覆盖设备虚表，退让给 DisplayManager（无卡片）。

## 构建

- 仅支持 MSVC x86（32 位），在已安装 Visual Studio（含 x86 工具链）并配置 SokuMods 库头文件（`swrs.h`、`nlohmann/json.hpp`、`directx/d3d9.h`）的机器上，用 `vcvars32.bat` 初始化环境后运行 `build\build.bat dev` 或 `build\build.bat release`。
- 开发版（`dev`）定义 `MOD_DEBUG`，向模块目录写 `SokuStreamCard.log`；发行版（`release`）不定义 `MOD_DEBUG`，日志宏编译为空，不产生 `.log` 文件。
- 发行包目录结构：
  ```text
  SokuStreamCard-v0.1.0.zip
  └── SokuStreamCard/
      ├── SokuStreamCard.dll
      ├── SokuStreamCard.ini
      ├── mod.json
      ├── README.md
      └── assets/
          ├── characters/*.png
          └── cards/<角色>/*.png
  ```
  压缩包外另附 `SokuStreamCard-v0.1.0.zip.sha256`。

## 性能

格斗游戏对帧时间敏感，本模组每帧只做三件轻量的事：一次全屏 `StretchRect` 合成、在左右卡片区绘制卡片（仅选人/对战/回放等可见场景才画）、采样一次游戏状态（只读几十字节内存，约 0.3 µs）。没有额外进程、没有输入轮询线程，评级只在名字变化时由后台线程发起；图片/文字纹理首次使用时解码并常驻缓存，之后不再读盘。

2026-12-23 优化与实测（基准在 `tests/test_render.cpp`，直接调用 `CardRenderer_Draw`，2408×1433 双卡）：

| 项目 | 优化前 | 优化后 |
| --- | --- | --- |
| 卡片渲染 CPU（默认布局） | 0.24 ms/帧 | ~0.12 ms/帧（约 16.7ms 帧预算的 0.7%） |
| 卡片渲染 CPU（超长名字，逐帧 GDI 缩字号） | 0.71 ms/帧 | ~0.06 ms/帧 |
| `State_Sample` 每帧采样 | 0.3 µs/次 | 0.3 µs/次 |

优化内容：

- 顶点批处理：同一纹理/采样状态的相邻四边形合并成一次 `DrawPrimitiveUP`（原来每块底色/边框/文字各一次 draw call + 一次 `SetTexture`），D3D 调用数明显减少；输出与优化前逐像素一致（12 场景 PNG 哈希全同）。
- 标题玩家名布局记忆化 + 测量 DC/字体缓存：不再每帧 `CreateCompatibleDC` / `CreateFontW` 反复测文本宽度。
- 文字纹理缓存、图片缓存加哈希索引，图片查找改传 `const wchar_t*`，免去每帧临时 `std::wstring` 分配。
- 窗口维护（记录窗口矩形、纠正 4:3 窗口等十几个 Win32 调用）节流到 5 次/秒，其余帧不调窗口 API。
- 非可见场景（标题/菜单、关闭显示时）`CardRenderer_Draw` 在进入状态保存/绘制前直接返回。

## 自动化测试

源码树 `tests\` 下有可直接重复运行的测试（需要 MSVC x86 工具链，路径写在批处理里）：

- `tests\build_logic_tests.bat` → `tests\build\test_logic.exe`：逻辑单测（config 解析与钳制、玩家名编码解码、`State_Sample` 假内存各场景、评级客户端缓存/去重/失败退避/硬超时）。评级段需要一个本地 mock 服务：用 Python 运行 `tests\mock_rating_server.py 18231 <日志路径>`，再设环境变量 `SSC_RATING_HOST=127.0.0.1`、`SSC_RATING_PORT=18231`、`SSC_MOCK_LOG=<日志路径>` 后运行 `test_logic.exe`（不设 `SSC_RATING_HOST` 时评级段自动跳过）。`SSC_RATING_HOST/PORT` 与 `state.cpp` 的地址覆盖宏只在 `MOD_DEBUG` 构建里生效，发行版不受影响。
- `tests\build_render_tests.bat` → `tests\build\test_render.exe`：D3D9 离屏渲染黑盒测试，直接把 12 个场景画到 2408×1433 等尺寸的 RT 并回读像素，输出 `tests\build\render_out\*.png`。

## 已验证与未验证边界

### 已验证

- 2560×1600（150% DPI）下的宽屏窗口（客户区默认 2500×1488 / 后缓冲 2408×1433）、4:3 居中、左右卡片渲染（`WindowResizer` + `SokuDirectXOptimizations` 开启，`DisplayManager` 关闭）；旧式无边框全屏（`BorderlessFullscreen=1`）同样验证过。
- `DisplayManager` 激活时自动退让：游戏画面仍由 DisplayManager 正确 4:3 缩放，无破图/崩溃；此组合不显示卡片。
- 角色立绘：已实测 800×800（灵梦、蕾米莉亚）与 513×513（琪露诺、帕秋莉）PNG 的 GDI+ 解码与 D3D9 纹理绘制；卡片贴边无外边距，右卡镜像与底部玩家名正常，不显示 P1/P2 / 角色名。
- 技能卡缩略图：已实测灵梦/蕾米莉亚/琪露诺（4 行）与帕秋莉（5 行）的技能卡缩略图放大显示，不显示方向数字，`Lv N` 与进度点同步显示。
- 20 张卡组：已实测按 Profile 卡组（如灵梦/蕾米莉亚/琪露诺/帕秋莉）渲染 **5 行 × 4 列无间隙**卡图网格，手牌槽位带加粗亮黄框；跨角色/系统卡/必杀卡映射正常。真实对局中的消耗变暗按战斗牌组/手牌与 Profile 卡组比对实现（RL 直接开局路径读不到战斗手牌时以卡组前 5 张显示黄框）。
- 预测分差：实测 uuz(1086) vs liu(1041) 显示 `WIN +8.7 / LOSE -11.3` 与 `WIN +11.3 / LOSE -8.7`，幅度符合常规对局。
- 选人/战斗切入阶段（场景 3）与对战场景（场景 5）均能正确显示玩家名、角色、立绘、主题色卡片与布局，左右对称不遮挡主画面。
- 必杀等级：通过调试注入等级值 1–4 验证了 `Lv N` 金色文字与 4 格进度点的渲染；实战中技能升级时读取自 `CharacterManager.skillMap` 的同口径逻辑。
- 等级分：在线查询 `uuz` / `liu` 返回 1092 / 1048，并显示预测 `WIN +74.9 / LOSE -96.8` 与 `WIN +139.8 / LOSE -108.3`（WHR 数据实时计算）。
- 断网/查不到名字/请求超时：保留旧快照或显示 `N/A`/`—`，无崩溃，渲染线程无网络 IO。
- `CheckVersion`/`Initialize` 导出与 `machine=14C (x86)` 检查通过；发行版无日志输出。
- 2026-12-23 自动化回归：`tests/test_logic.cpp` 逻辑单元测试 162 项全过（配置边界、名字解码、牌库/手牌状态采样、评级缓存/失败退避/硬超时，配合本地 mock 评级服务）；`tests/test_render.cpp` D3D9 渲染黑盒 12 个场景全过（默认布局、长名/无名字/缺评分、关闭开关、0.8/1.25 缩放、1080p、1840 窄、1680 太窄、透明度、牌库全消耗、超长名截断、8 手牌高亮）。

### 未验证 / 已知限制

- 16:9、21:9、超宽屏、多显示器、竖屏/副屏仅按同一比例公式自适应，渲染黑盒测试覆盖了 1920×1080 / 1840×1080 / 1680×1080 及 2408×1433 离屏场景，未逐一实机截图验证。
- 实机交互（选人→对战→开卡/天气→回放、Alt+Tab、Alt+Enter、窗口拖拽等比缩放）在 2026-12-23 回归中只做了启动冒烟（初始化、2408×1433 合成、60fps、vtable 补丁稳定、无 SEH），完整交互流程未重新走完（按用户要求改为后台测试，不再向前台窗口注入键鼠）。
- 20 个角色的立绘/技能卡图未逐一对局截图，仅实测了灵梦、蕾米莉亚、琪露诺、帕秋莉 4 名角色；资源缺失时会退回文字兜底。
- Alt+Tab 长时间切换、多局连续对战的长期内存/帧率稳定性未做系统性压力测试。
- 游戏内实际升级必杀技的实时刷新未走完整对局验证（仅通过调试注入等级和源码口径核对）。
- `SokuDirectXOptimizations` 的 `use_d3d9ex=1` 路径、其他独占全屏/窗口缩放模组、覆盖层/录屏软件叠加未验证。
- 预测分差为本模组自定的公开近似公式（见上），与任何未公开的第三方预测算法可能不同；仅等级分与 `rd` 来自 `soku.cleista.cc` 的 WHR 数据。
- 模组自身仅读取 INI 并向 `soku.cleista.cc` 发 HTTPS 查询；发行版不写任何日志或临时文件（开发版才会在模块目录写 `SokuStreamCard.log`）。
## 许可协议

- 本模组的**代码**以 [MIT 协议](LICENSE) 发布：可以自由使用、修改、分发（保留版权声明即可）。
- `assets/` 目录中的角色立绘与技能卡图片素材取自 SokuStreaming，其版权归原作者及东方 Project 原作者（上海アリス幻樂団 / 黄昏フロンティア）所有，**不在 MIT 许可范围内**，仅作为本模组界面展示素材随仓库附带。