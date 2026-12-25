# SokuMods Mod 开发模板

> **文档版本**：v1.1（2026-12-17）；第 5 章地址/行号以 `include/swrs.h`（503 行）为准，对应库基线 commit 用 0.2 的 `git rev-parse HEAD` 记录。
> **用法**：把本文档全文发给 AI（作为提示词/上下文），再提需求，AI 会自动按"问 → 环境自检 → spec → 实现 → 测试 → 发行"流程产出可测试、可发行的 mod。
> **自包含范围**：swrs.h 的地址、函数、结构体已全文收录（第 5 章），写简单 mod 不需另读头文件；复杂实现（文字渲染、ImGui、Detours 等）仍需对照第 8 节指出的上游模块源码。
> **适用库**：SokuMods（`github.com/SokuDev/SokuMods`）——东方非想天则 12.3 / Touhou Hisoutensoku 的 SWRSToys & SokuEngine 模组库。
> **占位符**：`<SokuMods库>`=库克隆目录；`<游戏根目录>`=游戏安装目录（含 `th123.exe`）；`<VS>`=Visual Studio 安装目录；`<工作区>`=模组开发目录。**真实本机路径只写进 build.bat，不进本文档、不进发行包。示例中的 `MyMod`（目录名、dll、ini、log、段名）都是占位符，落地时整体替换成 0.1 确认的 mod 名。**
> **目录**：0 工作流｜1 背景｜2 接口契约｜3 源码骨架｜4 交付规范｜5 技术手册（5.3-5.6 地址速查）｜6 构建与验证｜7 禁忌与常见坑｜8 模块索引

---

## 0. 工作流（严格按序）

### 0.1 开工四问（没答完不动手）

1. **做什么**：mod 的功能需求（含"不做什么"）。
2. **叫什么**：mod 名（决定目录名、`<名>.dll`、`mod.json` 的 `name`/`main`（及可选 `fileName`）、ini 名——确认后全程一致）。
3. **作者署名**：`mod.json` 的 `author` 填什么（如实署名；二次开发注明原作者）。
4. **游戏路径**（可在 0.5 测试阶段再问，不阻塞 0.2-0.4）：部署测试的目标目录。

### 0.2 环境自检（开工第一步，缺就先装）

先定位 VS 再验 vcvars32（`cl` 只有进了 vcvars 环境才在 PATH，新终端里直接 `where.exe cl` 必然查不到，不能作为判据）：

```powershell
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
$vs
Test-Path "$vs\VC\Auxiliary\Build\vcvars32.bat"     # True = 32 位工具链就绪（即 <VS>）
Test-Path "<SokuMods库>\include\swrs.h"              # True = 库已克隆
git -C "<SokuMods库>" rev-parse HEAD                 # 记录库基线 commit，写进 spec 风险项
```

**缺 VS 就先装**：① `winget install Microsoft.VisualStudio.2022.BuildTools --override "--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"`；② 或引导装 VS Community，勾选"使用 C++ 的桌面开发"（必须含 **x86 生成工具**）。**库缺失**：`git clone --recursive https://github.com/SokuDev/SokuMods.git <SokuMods库>`。装完重跑自检（`$vs` 有值且两个 `Test-Path` 均为 True）才进 0.3。

### 0.3 阶段一：先写 spec.md（未写不准动代码）

五要素：**功能描述** / **技术方案**（需求分类 → 5.2 表选 hook 模式 → 涉及地址，标"库内已有"或"**需逆向**"）/ **配置设计**（ini 键与默认值）/ **验收标准**（可执行：编译零错误、导出表完整、游戏内行为逐条）/ **风险点**（改哪些地址、最坏情况）。交用户确认后进阶段二。

> 例外：5.7 的逆向"最小实验"允许写一次性测试代码（单独放、不进正式源码），验证完把结论回写 spec 即可，不算违反"未写 spec 不准动代码"。

**spec.md 可填骨架**：

```markdown
# <mod名> spec
## 1. 功能描述
做什么：
不做：
## 2. 技术方案
- 分类：字节补丁 / hook / 读显示 / 换资源 / 网络
- hook 模式（模板 5.2 表）：
- 涉及地址：
  | 地址 | 来源（库内行号 / 需逆向） | 用途 |
## 3. 配置设计
  | ini 段 | 键 | 默认值 | 说明 |（无配置写"无"）
## 4. 验收标准
- [ ] 编译零错误 + dumpbin 导出 CheckVersion/Initialize
- [ ] 游戏内：（逐条可观察行为）
## 5. 风险点
- 改动地址：… 最坏情况：…
```

### 0.4 阶段二：实现

1. 分类：①改数值/行为 → 字节补丁；②拦截函数/事件 → hook；③读/显示信息 → 读全局 + 文字渲染；④换资源 → `IFileReader` 替换；⑤联网 → `g_pnetObject` 系。
2. 按第 8 节索引找最接近的现有模块照抄结构。
3. 查地址：第 5.3-5.6 节搜 → 仍缺标"需逆向"，**不瞎编**（回写 spec 风险项）。
4. 照第 3 节骨架写码；hook 选 5.2 表里最轻的模式（能改 call 目标就不动 opcode，能补丁就不 hook）。

### 0.5 阶段三：测试（含自动部署）

1. **编译测试**：跑 `<工作区>\build\build.bat`，验收 = 零错误 + `dumpbin /exports` 有 `CheckVersion`、`Initialize`。
2. 对照 spec 验收标准逐条核对；不过 → 修 → 重跑。
3. **部署测试**：用问到的游戏路径 → 创建 `<游戏根目录>\modules\<名>\`（不存在才建）→ 放入前先检查目标：若已存在同名 `<名>.dll`/`mod.json`/`<名>.ini`，先改名为 `.bak` 备份或停下问用户，**不删除用户原有文件** → 放 `<名>.dll` + `mod.json`（+ `<名>.ini`）→ 请用户启动游戏验证：行为符合 spec、无崩溃、日志无异常。
4. 交付说明：ini 配置项、启用方法、改动地址清单、测试结果。

### 0.6 阶段四：发行

1. **日志阉割**：开发版带完整日志（4.3）；发行前不定义 `MOD_DEBUG` 重新编译，日志变空宏。
2. **打包 ZIP**，逐项执行：
   - **命名**：`dist/<名>-v<版本号>.zip`（版本号与 `mod.json` 的 `version` 一致）。
   - **包内结构**：zip 顶层只有一层 `<名>/` 目录，其下平放 `<名>.dll`、`mod.json`、`<名>.ini`（有才放）、`README.md`；不要多套空目录，也不要把文件平铺在 zip 根。用户解压到 `<游戏根目录>\modules\` 即可直接用。
   - 只放**本机重新构建**的产物（dll/mod.json/ini/自写 README/独立素材）；**不要把本框架（模板/规范）整体放进 Mods**。
   - **排除**（唯一清单，4.5 与 6.4 只引用此处）：原版源码文件、游戏程序集（游戏 exe/dll）、编译器与工具二进制、指向完整私人作品工程的引用、原作者本机配置、发布确认记录、安装记录、临时目录、历史构建目录、备份文件（`.bak` 等）。
   - **保留**：独立的代码与素材。
   - **README 自写**，含：机制说明、接口、证据适用范围、**未验证边界**、本机配置示例、卸载方法；**不附作者实际路径**（写 `<游戏根目录>\modules\<名>\` 占位）。
   - **本地验证链接/证据**：若移除，明确标注"未随包附带"，**不伪造共享证据**。
   - 生成**外部 SHA256 校验文件** `dist/<名>-v<版本号>.zip.sha256`：内容一行 `<sha256小写hex>  <压缩包文件名>`（两个空格，兼容 `sha256sum -c`）。生成命令：
     ```powershell
     $z = "dist\<名>-v<版本号>.zip"
     "$((Get-FileHash $z -Algorithm SHA256).Hash.ToLower())  $(Split-Path $z -Leaf)" |
         Set-Content "$z.sha256" -Encoding ASCII
     ```
3. **格式全验证**（清单 6.4）。

**发行 README.md 可填骨架**（不附真实路径）：

```markdown
# <mod名> vX.Y.Z
一句话功能。
## 机制与接口
实现原理；hook/修改了哪些地址与函数（清单，文件:行号）。
## 安装
解压后将 <名>/ 目录放入 <游戏根目录>\modules\（或解压后把 <名>.dll、mod.json（及 <名>.ini）放进 <游戏根目录>\modules\<名>\），
在 SokuModLoader 模组页启用（改 ini 需重启游戏）。
## 卸载
在 SokuModLoader 模组页禁用，并删除 <游戏根目录>\modules\<名>\ 目录。
## 配置
ini 示例（键/默认值/说明；路径用占位符）。
## 证据适用范围与未验证边界
- 已验证：游戏版本 …、场景 …
- 未验证：…（明确列出）
- 未随包附带：本机验证链接/截图（如被移除，如实标注，不伪造）
## 许可与致谢
基于 github.com/SokuDev/SokuMods（LICENSE；discord_*/lib 部分见其许可）；原作者：…
```

### 0.7 工作区规范

- **只在 `<工作区>` 内读写**；`<SokuMods库>` 只读引用；`<游戏根目录>\modules` 仅 0.5.3 部署时写入。
- 文件：本文档（唯一规范文档）/ `spec.md`（每 mod 先建）/ `*.cpp` 源码 / `build/` / `dist/`。
- 改动本文档后重新打包 `dist/`；**测试通过才算完成**。

---

## 1. 背景速览

- 游戏：东方非想天则（th123），**32 位**，exe 的 MD5 决定 mod 是否可加载。
- 两套包：**SWRSToys**（文本 `SWRSToys.ini` 启用，推荐）；**SokuEngine**（游戏内 ModConfig 菜单，提供 `SokuEngine.dll` + `SokuLib.h` API）。
- 官方三步（README:225-229）：`modules/` 下建目录（**可复制现有模块改造**）→ 根 `CMakeLists.txt` 注册 → 启用后自动注入。
- 游戏目录走 **SokuModLoader** 时：根 `mod.json` + 每 mod 目录 `mod.json`（交付按第 4 节）。**SokuModLoader 是 SWRSToys 的上位替代（fork 修改版），模块接口契约（CheckVersion/Initialize）与 SWRSToys 相同，第 2 节流程同样适用。**

---

## 2. 模块接口契约（loader 如何调用你）

loader（`swrstoys/SWRSToys.cpp:87-147`）流程：
1. `getSWRSHash()`（`:47-85`）：读游戏 exe 全文件算 **16 字节 MD5**（CryptoAPI `CALG_MD5`）。
2. 定位配置（`:98-111`）：环境变量 `SWRSTOYS` → **仅检查 argv[1]** 是否含 "ini"（`:101`，不扫描全部参数）→ 默认 `<loader目录>\SWRSToys.ini`。
3. 枚举 `[Module]` 段所有键（`:115-117`），键值 = 相对 loader 目录的路径（`:119-121`），逐个 `LoadLibraryW`。
4. `GetProcAddress` 取 `CheckVersion` 和 `Initialize`，**两个都必须存在**（`:126-127`）。
5. 任一返回 false → `FreeLibrary`（`:128-129`）并弹 `MessageBoxW "Failed loading <值>!"`（`:137-143`；**键值含 "SokuEngine" 不弹**——SokuEngine 模块即使加载成功也走此分支）。

标准三件套（签名一字不差）：

```cpp
extern "C" __declspec(dllexport) bool CheckVersion(const BYTE hash[16]) {
    return (::memcmp(TARGET_HASH, hash, sizeof TARGET_HASH) == 0);
}
extern "C" __declspec(dllexport) bool Initialize(HMODULE hMyModule, HMODULE hParentModule) {
    // ... VirtualProtect + Tamper* ...
    return true;
}
extern "C" int APIENTRY DllMain(HMODULE, DWORD, LPVOID) {
    return TRUE;   // 保持空，真实逻辑全放 Initialize
}
```

- `hMyModule`：`GetModuleFileName + PathRemoveFileSpec + PathAppend` 定位自己的 ini。
- **hash 机制**：`#define SWRS_USES_HASH` 后 `#include "swrs.h"` 得 `TARGET_HASH[16]`（`swrs.h:64-67`）：

```cpp
#ifdef SWRS_USES_HASH
extern const BYTE TARGET_HASH[16];
__declspec(selectany) const BYTE TARGET_HASH[16] = {0xdf, 0x35, 0xd1, 0xfb, 0xc7, 0xb5, 0x83, 0x31,
    0x7a, 0xda, 0xbe, 0x8c, 0xd9, 0xf5, 0x3b, 0x2e};
#endif
```

游戏 exe 任何字节变化 → 所有 mod 拒载（防地址错位崩溃）。
- 变体：`MemoryPatch.cpp:5,115-116` 顶部自定义 `TARGET_HASH`，CheckVersion 用 `memcpy` 保存传入 hash 再与 ini 配置的 hash 比 → 按版本套补丁。`Autopunch.c:215` 直接 `return true`（不校验）——纯 C 模块不能 include `swrs.h`（C++ 头）。

---

## 3. 标准源码骨架（含日志开关）

```cpp
#include <windows.h>
#include <shlwapi.h>
#include <stdio.h>

#define SWRS_USES_HASH      // 必须在 include swrs.h 之前定义
#include "swrs.h"           // 地址宏 + Tamper* + 结构体（纯头文件，零链接依赖）

// ===== 日志开关：发行版不定义 MOD_DEBUG，日志全部变空宏 =====
#ifdef MOD_DEBUG
static char s_logPath[MAX_PATH];
static void LogInit(HMODULE h) {
    ::GetModuleFileNameA(h, s_logPath, MAX_PATH);
    ::PathRemoveFileSpecA(s_logPath);
    ::PathAppendA(s_logPath, "MyMod.log");
}
#define LOG(fmt, ...) do { \
    FILE *_f = fopen(s_logPath, "a"); \
    if (_f) { fprintf(_f, "[%llu] " fmt "\n", GetTickCount64(), __VA_ARGS__); fclose(_f); } \
} while (0)
#else
#define LogInit(h) ((void)0)
#define LOG(fmt, ...) ((void)0)
#endif

// ===== 可选：配置文件 =====
static char s_configPath[MAX_PATH];
static void LoadConfig(HMODULE hMyModule) {
    ::GetModuleFileNameA(hMyModule, s_configPath, MAX_PATH);
    ::PathRemoveFileSpecA(s_configPath);
    ::PathAppendA(s_configPath, "MyMod.ini");
    // ::GetPrivateProfileIntA("Section", "Key", 默认值, s_configPath);
}

// ===== 必须导出 =====
extern "C" __declspec(dllexport) bool CheckVersion(const BYTE hash[16]) {
    return (::memcmp(TARGET_HASH, hash, sizeof TARGET_HASH) == 0);
}

extern "C" __declspec(dllexport) bool Initialize(HMODULE hMyModule, HMODULE /*hParentModule*/) {
    LogInit(hMyModule);
    LoadConfig(hMyModule);

    DWORD old;
    ::VirtualProtect((PVOID)text_Offset, text_Size, PAGE_EXECUTE_WRITECOPY, &old);
    // ★ 补丁/hook 写这里（5.2 节选模式）
    ::VirtualProtect((PVOID)text_Offset, text_Size, old, &old);

    LOG("Initialize done");
    return true;
}

extern "C" int APIENTRY DllMain(HMODULE, DWORD, LPVOID) { return TRUE; }
```

> 示例里的 `MyMod`、`MyMod.ini`、`MyMod.log` 都是占位符，落地时整体替换成 `<名>`。骨架用的是 A 版 API（`GetModuleFileNameA`/`fopen` 等），路径或配置值含中文时按第 7 节第 2 条改用 W 版 API。

**给游戏持有的对象**（如 `IFileReader` 实现）必须游戏堆分配：

```cpp
struct MyReader : IFileReader {   // Read/GetReadLength/Seek/GetLength 四个虚函数
    static void *operator new(size_t s)   { return SWRS_new(s); }
    static void  operator delete(void *p) { SWRS_delete(p); }
};
```

**配置持久化**（开发期改配置写回 ini）：`WritePrivateProfileStringA`（`WindowResizer.cpp:150-166` 挂 `ExitProcess` 写回的先例）。

---

## 4. 交付规范（dll + mod.json + ini）

### 4.1 目录与文件

```
<游戏根目录>\modules\<名>\
├─ <名>.dll        # 主程序（mod.json 的 main，及可选 fileName）
├─ mod.json        # 元数据（见 4.2）
└─ <名>.ini        # 有配置才要（见 4.4）
```

### 4.2 mod.json（真实样例在 `<游戏根目录>\modules\DPadFix\mod.json`、`...\BGMChanger\mod.json`；注意：SokuMods 库的 `modules/` 下没有 mod.json，别去库里找）

**最小必填**（照 DPadFix / BGMChanger 的真实样例）：

```json
{
  "name": "MyMod",
  "author": "作者署名（0.1.3 问来的；二次开发注明原作者）",
  "priority": "0",
  "description": "中文描述，可用 markdown 链接",
  "descriptionI18n": [],
  "icon": null,
  "banner": null,
  "version": "1.0.0",
  "main": "MyMod.dll",
  "configFiles": ["MyMod.ini"]
}
```

**可选字段**（按需加，不需要的别抄）：`fileName`（与 `main` 相同，部分样例有）、`notes` / `notesI18n`（长说明，支持 markdown，如更新日志/注意事项）、`versionNumbers`（`["1.0.0"]`）、`repositories`（`[{"type":"github","owner":"...","repo":"..."}]`，**只填公开仓库**）、`updateWorkingDir`（`"."`）、`fromLocalArchive`、`compressed`。字段含义以 SokuModLoader 当前版本为准，拿不准就只写最小集。

- `priority`：字符串，加载/排序优先级，一般 `"0"`。
- `configFiles`：**有 ini 才写**，无配置写 `[]` 或省略。
- **version 规范**：semver `主.次.修`——修 bug bump 修订号；加功能 bump 次版本；改 ini 键/地址等不兼容变更 bump 主版本；升级 mod 时同步 bump（loader 与用户靠它识别版本）。
- **编码**：**UTF-8 无 BOM**。Windows PowerShell 5.1 的 `Set-Content -Encoding UTF8` 会写 BOM，要用 pwsh 7 或 `[IO.File]::WriteAllText($p, $t, [Text.UTF8Encoding]::new($false))`。
- **格式验证**：JSON parse 必须通过；`name`、`main`（及 `fileName`，如写）与实际文件名一致。

### 4.3 日志规范

- **开发版**：`MOD_DEBUG` 开启，`<名>.log` 落模块目录，含时间戳；关键一次性路径都打（Initialize、每个 hook 安装、配置读取值、异常分支）。
- **禁止在每帧调用的路径里打日志**：渲染/Process/按键轮询等 hook 内不要 `LOG`——每次 `fopen/fclose` 会严重掉帧，只打一次性事件。
- **正式版**：**日志阉割**——不定义 `MOD_DEBUG` 重编译，`LOG` 空宏零开销；日志文件不进发行包。
- 开 `MOD_DEBUG` 时 `fopen` 会报 C4996 警告：build 加 `/D_CRT_SECURE_NO_WARNINGS`（或改用 `fopen_s`）。

### 4.4 ini 配置规范（照 `modules/DPadFix/DPadFix.ini`）

```ini
[SectionName]
; 注释说明用途（GetPrivateProfile 语义：; 开头为注释）
Enabled=1
Threshold=200
```

读取用 `GetPrivateProfileIntA/StringA`，段/键与源码一致；注释自写。

- **编码**：`GetPrivateProfile*A` 按系统 ANSI（中文 Windows = GBK）解释文件，ini 按 ANSI/GBK 保存，别写 UTF-8 中文；源码用 `/utf-8` 时窄字符串字面量是 UTF-8，传给 A 版 API 会乱码（见第 7 节第 2 条）。
- `WritePrivateProfileStringA` 写回会重排段落、丢注释：只适合开发期小配置，发行逻辑别依赖写回。

### 4.5 版权标准

1. `author` 如实署名；二次开发注明原作者与来源。
2. **SokuMods 库自带许可细分**（README License 节，发行 README 需按此声明）：
   - `include/directx/` 下文件：按其**文件头自带的 license**；
   - `bin/discord_*`、`lib/discord_*`、`DiscordSDK/`：**版权归 Discord**；
   - `lib/` 下其它文件：**Microsoft 版权的预编译库**；
   - 其余所有源码：按库的 **LICENSE 文件**。
3. 基于以上源码的 mod：README 注明来源 `github.com/SokuDev/SokuMods`，第三方许可随包保留。
4. **不打包**：游戏本体资源/程序集、他人 mod 的源码或二进制（无明确许可时）、编译器、私人工程文件等（完整排除清单只在 0.6，此处不重复）。
5. 引用他人代码片段注明出处（文件:行号）。

---

## 5. 技术手册（swrs.h 全量收录）

### 5.1 内存写入规则 + Tamper 函数实现原文

所有 `Tamper*` 是裸内存写，**不改页保护，VirtualProtect 全靠调用者**：

| 写入区域 | 要 VirtualProtect？ | 保护常量 | 说明 |
|---|---|---|---|
| `.text` 改代码 | **必须** | `PAGE_EXECUTE_WRITECOPY` | `text_Offset/text_Size` 整段包 |
| `.rdata` 改虚表/只读 | **必须** | `PAGE_WRITECOPY` 或 `PAGE_EXECUTE_WRITECOPY` | `rdata_Offset/rdata_Size` |
| `.data` 改全局 | 通常不用 | — | 页面本就可写 |

范式（整段一次性包，别逐地址调——`th123edll.cpp:54` 注释说逐个调 "horribly inefficient"）：

```cpp
DWORD old;
::VirtualProtect((PVOID)text_Offset, text_Size, PAGE_EXECUTE_WRITECOPY, &old);
// ... 一串 Tamper* ...
::VirtualProtect((PVOID)text_Offset, text_Size, old, &old);   // 必须恢复
::FlushInstructionCache(GetCurrentProcess(), NULL, 0);         // 改代码后建议调用
```

**Tamper 函数实现原文**（`swrs.h:69-112`）：

```cpp
__inline BYTE TamperByte(DWORD addr, BYTE target) {              // :69 改 1 字节，返回旧值
    BYTE old = *reinterpret_cast<PBYTE>(addr);
    *reinterpret_cast<PBYTE>(addr) = target;
    return old;
}
__inline WORD TamperWord(DWORD addr, WORD target) {              // :75 改 2 字节，返回旧值
    WORD old = *reinterpret_cast<PWORD>(addr);
    *reinterpret_cast<PWORD>(addr) = target;
    return old;
}
__inline DWORD TamperDword(DWORD addr, DWORD target) {           // :82 改 4 字节，返回旧值
    DWORD old = *reinterpret_cast<PDWORD>(addr);
    *reinterpret_cast<PDWORD>(addr) = target;
    return old;
}
__inline DWORD TamperDwordAdd(DWORD addr, DWORD delta) {         // :89 DWORD 加法，返回旧值
    DWORD old = *reinterpret_cast<PDWORD>(addr);
    *reinterpret_cast<PDWORD>(addr) += delta;
    return old;
}
__inline DWORD TamperNearJmpOpr(DWORD addr, DWORD target) {      // :96 只改 E8/E9+rel32 的 rel32
    DWORD old = *reinterpret_cast<PDWORD>(addr + 1) + (addr + 5);   // 返回旧的绝对目标（回链用）
    *reinterpret_cast<PDWORD>(addr + 1) = target - (addr + 5);
    return old;
}
__inline void TamperNearJmp(DWORD addr, DWORD target) {          // :103 写 0xE9 跳板（覆盖首字节）
    *reinterpret_cast<PBYTE>(addr + 0) = 0xE9;
    TamperNearJmpOpr(addr, target);
}
__inline void TamperNearCall(DWORD addr, DWORD target) {         // :109 写 0xE8 调用（覆盖首字节）
    *reinterpret_cast<PBYTE>(addr + 0) = 0xE8;
    TamperNearJmpOpr(addr, target);
}
```

要点：`TamperNearJmpOpr` **不碰首字节**，对既有 call/jmp 指令安全，返回值存作原函数回链；`TamperNearJmp/Call` 覆盖首字节，原指令须正好 5 字节；`TamperNearJmp(区间起, 区间终)` = 跳过整段。

其它工具原文（`swrs.h:216-228,338-339`）：

```cpp
template<typename TDest, typename TSrc> __forceinline TDest union_cast(TSrc src) {   // :216
    static_assert(sizeof(TDest) == sizeof(TSrc), "size_mismatch");
    union { TDest dst; TSrc src; } c;
    c.src = src;
    return c.dst;
}
class C {};                                                                          // :227
#define Ccall(p, f, r, T) (((C *)p)->*union_cast<r(C::*) T>(f))                      // :228 thiscall 调裸地址
#define SWRS_new(t)  reinterpret_cast<void *(__cdecl *)(size_t)>(ADDR_NEW_FUNCTION)(t)   // :338 游戏堆 new
#define SWRS_delete(p) reinterpret_cast<void(__cdecl *)(void *)>(ADDR_DELETE_FUNCTION)(p) // :339 游戏堆 delete
```

### 5.2 hook/patch 模式速查（完整可编译代码 + 仓库实例）

| 模式 | 写法 | 实例 |
|---|---|---|
| **虚表 hook**（改 rdata） | `orig = TamperDword(vtbl_X + off, union_cast<DWORD>(handler))` | `NetBattleCounter.cpp:186-193`；`ReplayDnD.cpp:106-108`（+0x04） |
| **改 call 目标**（不碰 opcode） | `origFn = TamperNearJmpOpr(caller, (DWORD)MyHandler)` 存回链 | `BGMChanger.cpp:213-214`、`NetBellChanger.cpp:34-37`（不留回链） |
| **近跳转 hook** | `TamperNearJmp(游戏指令地址, MyHandler)` | `NetProfileView.cpp:205-206` |
| **跳过整段代码** | `TamperNearJmp(区间起, 区间终)` | `NetProfileView.cpp:205` |
| **改指令字节/操作数** | `TamperByte/TamperDword(addr, v)` | `ReplayInputView+:987`；`FixMeiling236/main.cpp:10-15` |
| **改对象分配大小** | 写 Size 立即数；批量 `max(CSelectSV_Size,CSelectCL_Size)+4` | `swrs.h:480/492`；`NetBattleCounter.cpp:178-180` |
| **扩对象挂自定义成员** | `TamperDwordAdd(&CBattleManager_Size, sizeof(MyMember))`，访问 `(char*)This + 原大小` | `NetProfileView.cpp:88,201` |
| **Detours hook** | 五步 `DetourRestoreAfterWith → TransactionBegin → UpdateThread → Attach → Commit` | `WindowResizer.cpp:191-200`、`DPadFix.cpp:97-102` |
| **THMemPatcher** | `mem.ApplyDetourJump(jmp)` / `mem.Nop(addr,len)` / `mem.Restore()` | `THMemPatcher.hpp:34-90`；`CharactersInForeground.cpp:338-345` |
| **文字渲染** | 建：`SWRFont_Create → SetIndirect(SWRFONTDESC) → CTextureManager_CreateTextTexture`；画：虚表 Render hook 内（上位层已 Begin/End，无需自调）`SetTexture → DrawPrimitiveUP(FVF=XYZRHW|DIFFUSE|TEX1)`；析构 `CTextureManager_Remove` | `NetProfileView.cpp:64-74,96-107,119-144`，字体 ini 化 `:147-174`——**完整实现线上看** `github.com/SokuDev/SokuMods/tree/master/modules/NetProfileView` |
| **渲染回调轮询按键** | 虚表渲染 hook 内 `GetAsyncKeyState` | `LabTool.cpp:110-128,152-159` |
| **窗口钩子** | `SetWindowsHookEx` / `SetWindowLongPtr` | `SokuStreaming/Utils/InputBox.cpp:169,202-207` |
| **调游戏函数** | `Ccall(obj, addr, ret, (args))(…)` 或 `reinterpret_cast<fn>(addr)(…)` | 5.4 节宏 |
| **命令行参数** | `__argc/__argv`（5.6 节）+ `stat` + `FindFirstFile` | `ReplayDnD.cpp:31-33,116-137` |

> ⚠️ 该库**没有 IAT hook 先例**（grep `IMAGE_IMPORT_DESCRIPTOR` 零命中）——拦 DLL 导入函数优先改 call 目标。
> ⚠️ **虚表偏移按类而异**：`CSelectSV/CL` = +0x00 析构 / +0x08 渲染；`CBattleManager` = +0x00 析构 / +0x0c Process / +0x38 Render（`ReplayInputView+:992-994`）；`ReplayDnD` 用 +0x04。**用前先核对目标类实际偏移。**
> ⚠️ **装与拆对称**：hook 装在 `Initialize`；SWRSToys 进程退出自然回收，但 **SokuEngine 支持热卸载（Eject）**——热卸载须在卸载回调还原 `Tamper*` 返回的原值、释放纹理（`CTextureManager_Remove`），否则游戏崩。
> ⚠️ **为什么 handler 能用 `__fastcall`**：32 位 MSVC 下成员函数是 `__thiscall`（this 走 ecx，其余参数从右向左入栈），自由函数 `__fastcall` 的前两个参数恰好是 ecx、edx——所以只有 this 的成员写成 `void __fastcall Hook(void *This)`；带其它参数的成员写成 `void __fastcall Hook(void *This, void *edx, int a, int b)`（`void *edx` 占位不能删，否则参数错位），`__thiscall` 不允许直接用于自由函数。`Ccall` 的 `class C {}` 技巧同理（5.1）。

**① 虚表 hook 完整写法**（`NetBattleCounter.cpp:11,31,137-142,186-193`）：

```cpp
static DWORD s_origRender;                                    // 回链槽
#define OrigRender(p) Ccall(p, s_origRender, int, ())()        // 调原函数
int __fastcall OnRender(void *This) { /* 自定义 */ return OrigRender(This); }
// 安装：
::VirtualProtect((PVOID)rdata_Offset, rdata_Size, PAGE_EXECUTE_WRITECOPY, &old);
s_origDestruct = TamperDword(vtbl_CSelectSV + 0x00, union_cast<DWORD>(OnDestruct));
s_origRender   = TamperDword(vtbl_CSelectSV + 0x08, union_cast<DWORD>(OnRender));
::VirtualProtect((PVOID)rdata_Offset, rdata_Size, old, &old);
::FlushInstructionCache(GetCurrentProcess(), NULL, 0);
```

**② 改 call 目标 + 回链 + ini 读取**（`BGMChanger.cpp:155,167-179,199-215`）：

```cpp
static bool(__fastcall *GetPackagedBGM)(IFileReader **pp, int unknown, LPCSTR entory_name);  // :155 回链指针
bool __fastcall OnGetPackagedBGM(IFileReader **pp, int, LPCSTR n) {                         // :167 handler
    int i = GetEntryIndex(n);
    if (i < 0) return GetPackagedBGM(pp, 0, n);      // :170 未命中回链原函数
    if (*pp) { delete *pp; *pp = NULL; }
    *pp = new CFileReader(s_entries[i].custom_path); // :177 换成自定义读取器
    return true;
}
// Initialize：
::GetModuleFileName(hMyModule, profilePath, 1024);                          // :200 定位 ini
::PathRemoveFileSpec(profilePath);  ::PathAppend(profilePath, _T("BGMChanger.ini"));
::GetPrivateProfileStringA(name, "Path", "", buf, _countof(buf), profilePath); // :206 读配置
DWORD old_protect;
::VirtualProtect((LPVOID)text_Offset, text_Size, PAGE_EXECUTE_WRITECOPY, &old_protect);  // :212
*reinterpret_cast<DWORD *>(&GetPackagedBGM) =
    TamperNearJmpOpr(GetPackagedBGMCaller, reinterpret_cast<DWORD>(OnGetPackagedBGM));    // :213 改 call + 存回链
::VirtualProtect((LPVOID)text_Offset, text_Size, old_protect, &old_protect);             // :215
```

**③ 改 call 目标、不留回链**（`NetBellChanger.cpp:10-16,34-37`）：

```cpp
void OnPlayNetBell(int id) {
    if (s_bellPath[0]) ::PlaySound(s_bellPath, NULL, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
    else PlaySEWaveBuffer(id);            // 未命中走原逻辑
}
::VirtualProtect((LPVOID)text_Offset, text_Size, PAGE_EXECUTE_WRITECOPY, &dwOld);
TamperNearJmpOpr((DWORD)PlayNetBell, (DWORD)OnPlayNetBell);
::VirtualProtect((LPVOID)text_Offset, text_Size, dwOld, &dwOld);
```

**④ 最小字节补丁全文**（`FixMeiling236/main.cpp:1-21`，21 行即完整 mod）：

```cpp
#include <windows.h>
extern "C" __declspec(dllexport) bool CheckVersion(const BYTE hash[16]) { return true; }
extern "C" __declspec(dllexport) bool Initialize(HMODULE hMyModule, HMODULE hParentModule) {
    DWORD old;
    ::VirtualProtect((PVOID)0x00724316, 4, PAGE_EXECUTE_WRITECOPY, &old);
    *(unsigned char *)(0x00724316) = 0x66;
    *(unsigned char *)(0x00724317) = 0xB9;
    *(unsigned char *)(0x00724318) = 0x0F;
    *(unsigned char *)(0x00724319) = 0x00;
    ::VirtualProtect((PVOID)0x00724316, 4, old, &old);
    return true;
}
extern "C" int APIENTRY DllMain(HMODULE, DWORD, LPVOID) { return TRUE; }
```

**⑤ THMemPatcher**（`THMemPatcher.hpp:6-11,34-90`：`jmp_t<addr,func,len>` + `PatchMemory/Nop/DetourJump/ApplyDetourJump/Restore`，自动存原字节可还原）：

```cpp
THMemPatcher mem;                                                    // cpp:13
jmp_t<GAME_DrawUpperHud, DRAW_UPPER_HUD, 6> draw_upper_hud;          // cpp:35 声明 detour
// Initialize (cpp:338-345)：
mem.ApplyDetourJump(draw);
mem.Nop(0x0047A8D6, 5);   // 禁用背景
```

**⑥ MemoryPatch 式数据驱动补丁**（`MemoryPatch.cpp:80-141`）：ini 里"键=hex 地址、值=hex 字节串"通用补丁——`[General]` 段 `Hash` 按版本匹配，每段 `Enabled=1`，`GetPrivateProfileString(NULL, NULL, ...)` 枚举全部段/键，`decodeHexArray` 解码后逐条 VirtualProtect + FlushInstructionCache。**适合"多选项补丁合集"类 mod。**

**⑦ 渲染回调里轮询按键**（`LabTool.cpp:110-128,152-159`）：

```cpp
void toggleFunction(UINT *key, bool *functionBool, bool *held_key) {
    if (GetAsyncKeyState(*key) & 0x8000) {
        if (!*held_key) { *functionBool = !*functionBool; *held_key = true; }
    } else *held_key = false;
}
void __fastcall CBattleManager_OnRender(void *This) {
    if (labToolMgr.isValidMode()) applyKeyboardInputs(); /* ... */
}
```

### 5.3 地址宏全表（`swrs.h:6-62` 原值，按用途分组）

**内存管理/分配器**：
| 宏 | 值 | 用途 |
|---|---|---|
| `ADDR_NEW_FUNCTION` | `0x0081FBDC` | 游戏 `operator new`（`SWRS_new` 用） |
| `ADDR_DELETE_FUNCTION` | `0x0081F6FA` | 游戏 `operator delete`（`SWRS_delete` 用） |
| `ADDR_ALLOCATE_FUNCTION` | `0x004026A0` | `CHandleManager` 句柄分配（裸 thunk 调用，`:254`） |
| `ADDR_DEALLOCATE_FUNCTION` | `0x00402810` | `CHandleManager` 句柄释放（`:259`） |

**PE 段**（VirtualProtect 范围）：
| 宏 | 值 |
|---|---|
| `TEXT_SECTION_OFFSET/SIZE` | `0x00401000` / `0x00456000` |
| `RDATA_SECTION_OFFSET/SIZE` | `0x00857000` / `0x0002B000`（虚表都在这） |
| `DATA_SECTION_OFFSET/SIZE` | `0x00882000` / `0x00021000` |

**渲染/纹理/D3D9**：
| 宏 | 值 | 用途 |
|---|---|---|
| `ADDR_TEXTURE_MANAGER` | `0x0089F9F8` | 纹理管理器对象（`CHandleManager<IDirect3DTexture*>`，不解引用） |
| `ADDR_D3D9_DEVICE` | `0x008A0E30` | `IDirect3DDevice9*` 的地址（需解引用） |
| `ADDR_TEXTURE_MANAGER_LOAD_TEXTURE` | `0x00405030` | `LoadTexture(ret, path, unk1, unk2)` |
| `ADDR_TEXTURE_MANAGER_CREATE_TEXT` | `0x004050A0` | 文字转纹理 |
| `ADDR_TEXTURE_MANAGER_REMOVE` | `0x00405110` | 释放纹理句柄 |
| `ADDR_TEXTURE_MANAGER_SET_TEXTURE` | `0x00405190` | 绑定纹理阶段 |
| `ADDR_TEXTURE_MANAGER_GET_SIZE` | `0x00405200` | 查询纹理尺寸 |
| `ADDR_RENDERER` | `0x00896B4C` | `CRenderer` 对象 |
| `ADDR_RENDERER_BEGIN/END` | `0x00401000` / `0x00401040` | `CRenderer::Begin()/End()` 入口 |

**场景/模式/对战/输入**：
| 宏 | 值 | 用途 |
|---|---|---|
| `ADDR_BATTLE_MANAGER` | `0x008985E4` | `CBattleManager*` 的地址（解引用） |
| `ADDR_CHECK_KEY_ONESHOT` | `0x0043DE30` | `bool(key, mod1, mod2, mod3)` 一次性按键检测 |
| `ADDR_COMM_MODE` | `0x00898690` | 主对战模式 `SWRSMODE` |
| `ADDR_SUB_MODE` | `0x00898688` | 子模式（含回放标记） |
| `ADDR_MENU_MODE` | `0x00882A94` | 当前菜单 |
| `ADDR_VTBL_BATTLE_MANAGER` | `0x008588EC` | `CBattleManager` 虚表 |
| `ADDR_BATTLE_MANAGER_CREATER` | `0x004396C0` | BattleManager 创建代码点 |
| `ADDR_BATTLE_MANAGER_SIZE` | `0x004396A2` | 分配大小立即数（读写 DWORD 改对象大小） |
| `ADDR_INPUT_MANAGER_READ_REPLAY` | `0x0042EAC0` | 读回放输入 `bool(char*)` |
| `ADDR_INPUT_MANAGER` | `0x00898718` | 输入管理器对象 |
| `ADDR_INPUT_MANAGER_CLUSTER` | `0x0089A248` | 输入管理器簇（P1/P2/AI） |
| `ADDR_SET_BATTLE_MODE` | `0x0043E9A0` | `void SetBattleMode(int comm, int sub)` |
| `ADDR_VTBL_LOGO` | `0x00857740` | Logo 场景虚表 |
| `ADDR_VTBL_BATTLE` | `0x008574A0` | 对战场景虚表 |
| `ADDR_SCENE_ID_NEW` | `0x008a0040` | 当前场景 ID（新） |
| `ADDR_SCENE_ID` | `0x008a0044` | 场景 ID（旧） |
| `ADDR_PNETOBJECT` | `0x008986A0` | `CNetworkServer/CNetworkClient*` |
| `ADDR_LCHARID` / `ADDR_RCHARID` | `0x00899D10` / `0x00899D30` | 左/右角色 ID |

**选人场景**：
| 宏 | 值 |
|---|---|
| `ADDR_SELECT_SV_SIZE` / `ADDR_SELECT_CL_SIZE` | `0x0041E622` / `0x0041E6CD`（分配大小立即数） |
| `ADDR_SELECT_SV_CREATER` / `ADDR_SELECT_CL_CREATER` | `0x0041E644` / `0x0041E6EF`（创建点） |
| `ADDR_VTBL_SELECT_SV` / `ADDR_VTBL_SELECT_CL` | `0x008574DC` / `0x00857534`（虚表） |

**字体**：
| 宏 | 值 |
|---|---|
| `ADDR_SWR_FONT_CREATE` | `0x004116D0` |
| `ADDR_SWR_FONT_DESTRUCT` | `0x00411760` |
| `ADDR_SWR_FONT_SET_INDIRECT` | `0x00411840` |
| `ADDR_DEFAULT_FONT_NAME` | `0x00858764`（默认字体名，rdata） |

**音效/BGM**：
| 宏 | 值 | 用途 |
|---|---|---|
| `ADDR_PLAY_SE_WAVE_BUFFER` | `0x0043E1E0` | 播放音效 `void(int id)` |
| `ADDR_PLAY_NET_BELL` | `0x00446D9A` | 网络提示音（`NetBellChanger` 当 call 补丁点用） |
| `ADDR_GET_PACKAGED_BGM_CALLER` | `0x00418BE1` | 读打包 BGM 的 **call 调用点** |
| `ADDR_GET_PACKAGED_SFL_CALLER` | `0x00418F41` | 读 SFL（循环信息）调用点 |

**网络 profile 名打印**：
| 宏 | 值 |
|---|---|
| `ADDR_PROFILENAME_PRINT_CODE1` / `_END` | `0x0047D857` / `0x0047D9EE`（代码区间 1） |
| `ADDR_PROFILENAME_PRINT_CODE2` / `_END` | `0x0047D9FE` / `0x0047DB95`（代码区间 2） |

用法：`TamperNearJmp(ProfileNamePrintCode1, ProfileNamePrintCode1End)` = 起点跳终点 = **整段跳过**（`NetProfileView.cpp:205-206`）。

### 5.4 函数/宏全集（`swrs.h` 原文，按用途分组）

**Ccall 系——thiscall 调游戏成员函数**（`Ccall(p, addr, 返回类型, (参数))(...)`，`p` 即 `this`）：

```cpp
// 字体（:230-232）
#define SWRFont_Create(p) Ccall(p, ADDR_SWR_FONT_CREATE, void, ())()
#define SWRFont_Destruct(p) Ccall(p, ADDR_SWR_FONT_DESTRUCT, void, ())()
#define SWRFont_SetIndirect(p, pdesc) Ccall(p, ADDR_SWR_FONT_SET_INDIRECT, void, (void *))(pdesc)
// 纹理管理器（:235-241）
#define CTextureManager_LoadTexture(p, ret, path, unk1, unk2) \
    Ccall(p, ADDR_TEXTURE_MANAGER_LOAD_TEXTURE, int *, (int *, LPCSTR, void *, void *))(ret, path, unk1, unk2)
#define CTextureManager_CreateTextTexture(p, ret, str, pdesc, width, height, p1, p2) \
    Ccall(p, ADDR_TEXTURE_MANAGER_CREATE_TEXT, int *, (int *, LPCSTR, void *, int, int, int *, int *))(ret, str, pdesc, width, height, p1, p2)
#define CTextureManager_Remove(p, id) Ccall(p, ADDR_TEXTURE_MANAGER_REMOVE, void *, (int))(id)
#define CTextureManager_SetTexture(p, id, stage) Ccall(p, ADDR_TEXTURE_MANAGER_SET_TEXTURE, void, (int, int))(id, stage)
#define CTextureManager_GetSize(p, w, h) Ccall(p, ADDR_TEXTURE_MANAGER_GET_SIZE, void, (int *, int *))(w, h)
// 句柄管理器继承（:243-245）
#define CTextureManager_Get(p, id) ((IDirect3DTexture9 **)CHandleManager_Get(p, id))
#define CTextureManager_Allocate(p, id) ((IDirect3DTexture9 **)CHandleManager_Allocate(p, id))
#define CTextureManager_Deallocate(p, id) CHandleManager_Deallocate((void *)p, id)
// 裸 thunk——游戏函数用 edi/eax 传参，MSVC 内联汇编（:252-261），MinGW 编不过
__declspec(naked) static void **Thunk_CHandleManager_Allocate(void *p, int *ret) {
    __asm push edi __asm mov edi, [esp + 8] __asm push[esp + 12] __asm mov eax, ADDR_ALLOCATE_FUNCTION __asm call eax __asm pop edi __asm retn
}
#define CHandleManager_Allocate(p, ret) Thunk_CHandleManager_Allocate(p, ret)
__declspec(naked) static void Thunk_CHandleManager_Deallocate(void *p, int id) {
    __asm mov eax, [esp + 4] __asm push[esp + 8] __asm mov ecx, ADDR_DEALLOCATE_FUNCTION __asm call ecx __asm retn
}
#define CHandleManager_Deallocate(p, id) Thunk_CHandleManager_Deallocate(p, id)
// 渲染（:264-265）
#define CRenderer_Begin(p) Ccall(p, 0x00401000, bool, ())()
#define CRenderer_End(p) Ccall(p, 0x00401040, void, ())()
// 输入（:276）
#define CInputManager_ReadReplay(p, name) Ccall(p, ADDR_INPUT_MANAGER_READ_REPLAY, bool, (char *))(name)
```

**直调函数指针**（非 thiscall）：

```cpp
#define CheckKeyOneshot  reinterpret_cast<bool (*)(int, int, int, int)>(ADDR_CHECK_KEY_ONESHOT)   // :296
#define PlaySEWaveBuffer reinterpret_cast<void (*)(int id)>(ADDR_PLAY_SE_WAVE_BUFFER)            // :308
#define PlayNetBell      reinterpret_cast<void (*)(int id)>(ADDR_PLAY_NET_BELL)                  // :310
#define SetBattleMode    reinterpret_cast<void(__cdecl *)(int comm, int sub)>(ADDR_SET_BATTLE_MODE) // :319
```

**别名/常量**：

```cpp
#define GetPackagedBGMCaller 0x00418BE1    // :328
#define GetPackagedSFLCaller 0x00418F41    // :329
#define ProfileNamePrintCode1    ADDR_PROFILENAME_PRINT_CODE1      // :332
#define ProfileNamePrintCode1End ADDR_PROFILENAME_PRINT_CODE1_END  // :333
#define ProfileNamePrintCode2    ADDR_PROFILENAME_PRINT_CODE2      // :334
#define ProfileNamePrintCode2End ADDR_PROFILENAME_PRINT_CODE2_END  // :335
```

**注释掉但可用的备用宏**（`swrs.h` 注释块，取消注释即可用）：
`CHandleManager_Get(t,p,id)`(`0x00402770`,`:249`)、`CSelectEffectManager_Create/Free`(`0x420CE0/0x4221F0`,`:269-270`)、`Profile_RefleshStringTexture(p,r,g,b)`(`0x00433FF0`,`:280`)、`NetObject_CreateProfileStringTexture(p)`(`0x00453760`,`:284`)、`Vector_Create/Destruct`(`0x00811B8B/0x00811B28`,`:289-292`)、`LoadPackagePalette(pflag,name,pal,bpp)`(`0x00408B40`,`:299`)、`LoadPackageFile(ppfile,name)`(`0x0040CD90`,`:303`)、`GetCharacterAbbr`(`0x0043E5E0`,`:314`)、`DegreeCosine(deg)`(`0x00409210`,`:323`)。

### 5.5 结构体与枚举（`swrs.h` 原文）

```cpp
// :115-135 字体描述符（文字渲染用，字段可全部 ini 化）
#pragma pack(push, 4)
struct SWRFONTDESC {
    char FaceName[0x100];      // 字体名
    BYTE R1, R2, G1, G2, B1, B2;  // 双色渐变
    LONG Height, Weight;       // 高度/粗细
    BYTE Italic, Shadow, UseOffset;
    DWORD BufferSize, OffsetX, OffsetY, CharSpaceX, CharSpaceY;
};
#pragma pack(pop)

// :138-155 游戏 std::string 布局（MSVC VC9，SSO=16），与游戏字符串互操作
struct VC9STRING {
    enum { _BUF_SIZE = 16 };
    void *alloc;
    union { char buf[16]; char *ptr; } body;
    size_t size, res;
    operator char *()             { return _BUF_SIZE <= res ? body.ptr : body.buf; }
    operator const char *() const { return _BUF_SIZE <= res ? body.ptr : body.buf; }
};

// :158-164 特效管理器接口
struct __declspec(novtable) IEffectManager {
    virtual ~IEffectManager() {}
    virtual void LoadPattern(LPCSTR fileName, int) = 0;
    virtual void ClearPattern() = 0;
    virtual void AppendRegion(int arg_0, float arg_4, float arg_8, char arg_c, char arg_10, int arg_14) = 0;
    virtual void ClearRegion() = 0;
};

// :167-173 文件读取器接口（替换 BGM/文件读取就实现它）
struct __declspec(novtable) IFileReader {
    virtual ~IFileReader() {}
    virtual bool  Read(LPVOID lpBuffer, DWORD nNumberOfBytesToRead) = 0;
    virtual DWORD GetReadLength() = 0;
    virtual LONG  Seek(LONG lDistanceToMove, DWORD dwMoveMethod) = 0;
    virtual DWORD GetLength() = 0;
};

// :182-200 场景枚举
enum SWRSSCENE {
    SWRSSCENE_LOGO = 0, SWRSSCENE_OPENING = 1, SWRSSCENE_TITLE = 2, SWRSSCENE_SELECT = 3,
    SWRSSCENE_BATTLE = 5, SWRSSCENE_LOADING = 6, SWRSSCENE_SELECTSV = 8, SWRSSCENE_SELECTCL = 9,
    SWRSSCENE_LOADINGSV = 10, SWRSSCENE_LOADINGCL = 11, SWRSSCENE_LOADINGWATCH = 12,
    SWRSSCENE_BATTLESV = 13, SWRSSCENE_BATTLECL = 14, SWRSSCENE_BATTLEWATCH = 15,
    SWRSSCENE_SELECTSENARIO = 16, SWRSSCENE_ENDING = 20, SWRSSCENE_MAX,
};
// :201-211 模式枚举（注释编码：0:1=story 1:0=arcade 2:1=vscom 3:1=vsplayer 5:1=Player 6:2=Watch 8:0=practice 0-3:2=Replay）
enum SWRSMODE {
    SWRSMODE_STORY = 0, SWRSMODE_ARCADE = 1, SWRSMODE_VSCOM = 2, SWRSMODE_VSPLAYER = 3,
    SWRSMODE_VSCLIENT = 4, SWRSMODE_VSSERVER = 5, SWRSMODE_VSWATCH = 6, SWRSMODE_PRACTICE = 8
};
// :213 子模式（REPLAY=2 判回放）
enum SWRSSUBMODE { SWRSSUBMODE_UNKNOWN1 = 0, SWRSSUBMODE_UNKNOWN2 = 1, SWRSSUBMODE_REPLAY = 2 };
```

### 5.6 全局指针与虚表/Size 全表（`swrs.h:342-500` 原文）

**全局指针/变量**：

```cpp
#define g_defaultFontName reinterpret_cast<const char *>(ADDR_DEFAULT_FONT_NAME)      // :342
#define g_textureMgr (reinterpret_cast<void *>(ADDR_TEXTURE_MANAGER))                 // :346 对象地址本身，不解引用
#define g_pd3dDev (*reinterpret_cast<IDirect3DDevice9 **>(ADDR_D3D9_DEVICE))          // :349 需解引用
#define g_renderer reinterpret_cast<void *>(ADDR_RENDERER)                            // :352
#define g_pnetObject (*reinterpret_cast<char **>(ADDR_PNETOBJECT))                    // :355 解引用
#define g_pprofP1 reinterpret_cast<char *>(g_pnetObject + 0x04)                       // :358 P1 profile 名
#define g_pprofP2 reinterpret_cast<char *>(g_pnetObject + 0x24)                       // :359 P2 profile 名
#define g_pnetUdp (g_pnetObject + 0x3BC)                                              // :362 UDP 网络基址
#define g_psvClients (g_pnetUdp + 0x10C)                                              // :365 对端客户端表
#define g_ptoAddr (g_pnetUdp + 0x3C)                                                  // :368 服务器 in_addr
#define g_pbattleMgr (*reinterpret_cast<void **>(ADDR_BATTLE_MANAGER))                // :371 解引用
#define g_mainMode (*reinterpret_cast<DWORD *>(ADDR_COMM_MODE))                       // :382
#define g_subMode (*reinterpret_cast<DWORD *>(ADDR_SUB_MODE))                         // :383
#define g_menuMode (*reinterpret_cast<DWORD *>(ADDR_MENU_MODE))                       // :384
#define g_sceneIdNew (*reinterpret_cast<DWORD *>(ADDR_SCENE_ID_NEW))                  // :387
#define g_sceneId (*reinterpret_cast<DWORD *>(ADDR_SCENE_ID))                         // :388
#define g_inputMgr reinterpret_cast<void *>(ADDR_INPUT_MANAGER)                       // :399
#define g_inputMgrs reinterpret_cast<void *>(ADDR_INPUT_MANAGER_CLUSTER)              // :402
#define g_leftCharID (*reinterpret_cast<int *>(ADDR_LCHARID))                         // :405
#define g_rightCharID (*reinterpret_cast<int *>(ADDR_RCHARID))                        // :406
```

**注释备用全局**：`g_pinfoMgr`(`0x008855C8`)、`g_profP1`(`0x00885848`)、`g_profP2`(`0x00886034`)、`g_useCVxData`(`0x0088D028`)、`g_paletter`(`0x00883B88`)、`__argc`(`0x00887B38`)、`__argv`(`0x00887B3C`，`ReplayDnD` 拖放用)。

**虚表**（启用的）：`vtbl_CLogo`=0x00857740、`vtbl_CBattle`=0x008574A0、`vtbl_CSelectSV`=0x008574DC、`vtbl_CSelectCL`=0x00857534、`vtbl_CBattleManager`=0x008588EC。

**虚表**（注释备用，全量）：
| 虚表 | 地址 |
|---|---|
| `vtbl_Opening` / `vtbl_CLoading` / `vtbl_CTitle` | `0x008467D4` / `0x0084665C` / `0x00846FA4` |
| `vtbl_CSelect` / `vtbl_CSelectScenario` / `vtbl_Ending` | `0x00846D18` / `0x00846DD0` / `0x0084660C` |
| `vtbl_CLoadingSV` / `vtbl_CBattleSV` | `0x008464EC` / `0x00846508` |
| `vtbl_CLoadingCL` / `vtbl_CBattleCL` | `0x00846544` / `0x00846560` |
| `vtbl_CLoadingWatch` / `vtbl_CBattleWatch` | `0x00847178` / `0x0084657C` |
| `vtbl_CBattleManagerArcade` / `vtbl_CBattleManagerStory` | `0x0084799C` / `0x00847934` |
| `vtbl_CInfoManager` / `vtbl_CInfoManagerStory` | `0x0084A520` / `0x0084A6BC` |

**场景创建点 Creater**（启用的）：`CSelectSV_Creater`=0x0041E644、`CSelectCL_Creater`=0x0041E6EF、`CBattleManager_Creater`=0x004396C0。
**Creater**（注释备用）：`CLogo`=0x0041DB07、`Opening`=0x0041DB41、`CLoading`=0x0041DB7B、`CTitle`=0x0041DBB5、`CSelect`=0x0041DBEF、`CSelectScenario`=0x0041DC29、`CBattle`=0x0041DC60、`Ending`=0x0041DC9A、`CLoadingSV`=0x0041DD0E、`CBattleSV`=0x0041DD45、`CLoadingCL`=0x0041DDB9、`CBattleCL`=0x0041DDF0、`CLoadingWatch`=0x0041DE26、`CBattleWatch`=0x0041DE59。

**对象大小立即数 Size**（启用的，`*reinterpret_cast<DWORD*>` 读写可改 new 分配量）：`CSelectSV_Size`=0x0041E622、`CSelectCL_Size`=0x0041E6CD、`CBattleManager_Size`=0x004396A2。
**Size**（注释备用）：`CLogo`=0x0041DAE5、`Opening`=0x0041DB1F、`CLoading`=0x0041DB59、`CTitle`=0x0041DB93、`CSelect`=0x0041DBCD、`CSelectScenario`=0x0041DC07、`CBattle`=0x0041DC41(**BYTE**)、`Ending`=0x0041DC78、`CLoadingSV`=0x0041DCEC、`CBattleSV`=0x0041DD26(**BYTE**)、`CLoadingCL`=0x0041DD97、`CBattleCL`=0x0041DDD1(**BYTE**)、`CLoadingWatch`=0x0041DE08、`CBattleWatch`=0x0041DE3E(**BYTE**)。

**段别名**（`swrs.h:495-500`）：`text_Offset/text_Size`、`rdata_Offset/rdata_Size`、`data_Offset/data_Size`。

**asm.h JUMP/CALL**（自己代码里生成跳转/调用；clang-cl 对 `jmp [addr]` 有相对寻址 bug 故分两支）：

```cpp
#ifdef __clang__
#define JUMP(X)  __asm push X  __asm ret
#define CALL(X)  _asm mov eax, X  _asm call eax
#else
#define JUMP(X)  __asm jmp X
#define CALL(X)  __asm call X
#endif
```

### 5.7 地址逆向与验证（缺地址时）

1. **先查库**：5.3-5.6 全表 + grep `modules/` 现有用法（很多地址已有）。
2. **静态**：x64dbg/OllyDbg 或 IDA/Ghidra 打开 th123.exe（32 位），从字符串交叉引用（BGM 文件名、菜单文本）定位函数；特征码扫描定位（版本变化后特征要重找）。
3. **动态**：Cheat Engine 改数值回溯代码；x64dbg 下断点观察谁读写该地址。
4. **验证三步**（不验证不写码）：① 断点打在候选地址，确认命中时机符合预期；② 改 1 个字节做最小实验，确认效果与副作用；③ 记录进 spec：地址、依据（怎么找到的）、验证方式。
5. **只写验证过的地址**；拿不准标"需逆向"并停下问用户。

### 5.8 两条技术路线

| | `swrs.h` 路线（推荐起步） | `SokuLib.h` 路线（SokuEngine） |
|---|---|---|
| 依赖 | 纯头文件，零链接依赖 | 需链 `lib/SokuEngineLib.lib` + 运行时 `SokuEngine.dll` |
| 能力 | 原始地址 + Tamper* 补丁工具（本文档 5.1-5.6 全部） | `Soku::CPlayer/CWeatherManager/CBattleManager` 封装、`SubscribeEvent` 事件、`AddFile` 注入、ImGui、纹理/图像 |
| 典型用户 | 大多数 SWRSToys 模块 | `InGameHostlist/dllmain.cpp:176` |
| 注意 | 含 MSVC 内联汇编，仅 MSVC/clang-cl | 全部 `SOKU_API = dllimport`；枚举多 `SUBMENU=21`、`REPLAY=9`、`NONE=10` |

⚠️ 易混淆：`modules/SokuStreaming`、`DiscordIntegration` 用的 `SokuLib.hpp`（命名空间 `SokuLib::`，外部经典 SokuLib）**不是** `include/SokuLib.h`（命名空间 `Soku::`）。

---

## 6. 构建与验证

### 6.1 库内正式构建（有子模块时）

**前置**（README Building 节）：`git clone --recursive https://github.com/SokuDev/SokuMods.git`；已克隆未拉子模块则 `git submodule update --init --recursive`。安装 **Visual Studio（或 CMake + Visual C++ Build Tools）**。

**构建方式**：
- VS 2017+：直接把目录 import 进 Visual Studio，工程自动识别；
- VS 2015 及更早（或纯命令行）：`cmake -A Win32 .`（**必须指定 Win32**——游戏是 32 位）再 build；
- **MinGW 和 Cygwin 不支持**（`__thiscall` 只有 Visual C++ Build Tools 支持，README:251）；
- 构建后跑 **install target**，产出 `install/` 目录（含全部成品文件）。

```cmake
module(MyMod)
target_sources(MyMod PRIVATE modules/MyMod/MyMod.cpp)
# 额外库：target_link_libraries(MyMod shlwapi user32)
```

`module()` 自动给：`DIRECTINPUT_VERSION`、`include/` 与 `include/directx/` 头路径、`shlwapi user32 advapi32` 链接、install 到两套包。可选参数：`Default` / `SokuEngine` / `Binary`。命令行：`cmake --build . --target MyMod` → `cmake --install .`。

### 6.2 独立快速验证（build.bat 模板，路径用占位符）

```bat
@echo off
call "<VS>\VC\Auxiliary\Build\vcvars32.bat" >nul
if errorlevel 1 ( echo vcvars32 failed & exit /b 1 )
cd /d "<工作区>\build"
cl /nologo /LD /O2 /MT /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS /I "<SokuMods库>\include" /Fe:MyMod.dll "..\MyMod.cpp" /link shlwapi.lib
if errorlevel 1 exit /b 1
echo === exports ===
dumpbin /exports MyMod.dll | findstr /C:"CheckVersion" /C:"Initialize"
if errorlevel 1 ( echo MISSING EXPORTS & exit /b 1 )
echo === machine ===
dumpbin /headers MyMod.dll | findstr /C:"machine"
```

- **首次使用把占位符换成本机实际路径；真实路径只存在于本脚本，不进模板/发行包。**
- **必须 `/utf-8`**：`swrs.h` UTF-8 无 BOM，否则按 GBK 解析日文注释炸语法（C2065/C2059）。
- `/MT` 静态运行库（与库一致）；`/LD` 出 DLL。
- **验收脚本化**：`if errorlevel 1` 兜住编译失败；`dumpbin /exports` 缺导出时也返回 0，必须靠 `findstr` 判 `CheckVersion` + `Initialize` 两条都在；`machine` 行应为 `14C (x86)`，出现 `8664` 说明编成 64 位了（常见于漏掉 vcvars32 用了 x64 环境）。
- `/D_CRT_SECURE_NO_WARNINGS` 压掉开发版 `fopen` 的 C4996 警告。
- **开发版**加 `/DMOD_DEBUG`（日志开）；**正式版**不加（日志阉割）。

### 6.3 测试部署（SokuModLoader）

按 0.5.3：`<游戏根目录>\modules\<名>\` 放 `<名>.dll` + `mod.json`（+ ini）→ 启动游戏 → 看日志与行为。改 ini/`mod.json` 需重启游戏。

### 6.4 发行包验证清单

- [ ] JSON parse 通过（UTF-8 **无 BOM**），`name`、`main`（及 `fileName`，如写）与文件一致
- [ ] dll 为 32 位：`dumpbin /headers <名>.dll | findstr /C:"machine"` 显示 `14C (x86)`
- [ ] 导出完整：`dumpbin /exports <名>.dll` 含 `CheckVersion`、`Initialize`
- [ ] ini 段键与源码一致，且编码与读取 API 匹配（4.4）
- [ ] 逐文件核对：zip 顶层只有 `<名>/`，其下只有产物 + 自写 README + 素材（0.6 排除清单全过）
- [ ] SHA256 校验文件（`<名>-v<版本号>.zip.sha256`）内容为 `<hex>  <包名>.zip`，解压后核对一致
- [ ] README 含机制/接口/证据范围/未验证边界/配置示例/卸载方法，无真实本机路径
- [ ] 被移除的本地验证链接标注"未随包附带"
- [ ] 正式版无日志（`MOD_DEBUG` 未定义重编译）

### 6.5 测试排障与游戏版本变更

**游戏闪退排查顺序**：
1. 看 `<名>.log` 最后一条——崩在哪个 hook 安装/哪次调用；
2. 对照常见崩溃原因：

| 症状 | 原因 |
|---|---|
| Initialize 后立即崩 | 地址错 / 没 VirtualProtect / 虚表偏移按错类 |
| 进某个场景才崩 | handler 签名或参数布局错、回链丢参 |
| 用自建对象崩 | 没用 `SWRS_new` 分配，游戏 `delete` 堆损坏 |
| 编译过但行为诡异 | 64 位假设（指针截断成 int/DWORD） |
| 弹 "Failed loading" | CheckVersion hash 不匹配（见下） |

3. 最小二分：注释一半 hook 重编译定位；
4. 仍不行：x64dbg 附加，看崩溃地址落在哪个模块。

**游戏更新（TARGET_HASH 变更）应对**：
- 现象：弹 `Failed loading`——exe MD5 与 `TARGET_HASH` 不匹配（防地址错位的保护机制）。
- 流程：① 确认游戏版本确实变了 → ② 先看上游 SokuMods 的 `swrs.h` 是否已更新到新版本（有就直接同步基线）→ ③ 否则重新核对 5.3-5.6 **全部地址**（可能整体移位，走 5.7 逆向重验）→ ④ 更新 `TARGET_HASH`（取新 MD5：`certutil -hashfile th123.exe MD5`，输出是带空格的分组十六进制，去掉空格后每字节写成 `0xNN` 填进 16 字节数组）→ ⑤ 全量回归测试。
- 需同时兼容新旧版本时，参考 `MemoryPatch.cpp:115-116` 的多 hash 方案。

### 6.6 多文件工程与资源打包

- **拆分**：`modules/<名>/` 下放多个 .cpp（如 `main.cpp` + `hooks.cpp` + `config.cpp`），根 CMakeLists 里 `target_sources` 逐个加；独立 build.bat 直接列多个源文件（`cl ... a.cpp b.cpp`）。
- **资源**（png/字体/图标）打包进 dll：加 `<名>.rc` 资源脚本（参考 `modules/ReplayInputView+/ReplayInputView.rc`），运行时 `FindResource/LoadResource` 读；要随包分发的素材才放独立文件。
- **多编译单元注意**：`swrs.h` 的 `selectany` 允许多 TU 包含；全局状态用 `static` 或独立命名空间防跨文件冲突。

---

## 7. 禁忌与常见坑

1. **不用 MinGW/Cygwin/GCC**：5.4 的 `__asm push...` 裸 thunk、`asm.h` `JUMP/CALL`、`__declspec(novtable/selectany/naked)`、`union_cast` 的 `static_assert`（GCC 成员函数指针 8 字节 vs 4 字节）全是 MSVC 专属。README:251 明说。
2. **MSVC 必带 `/utf-8`**（swrs.h 无 BOM）。同时注意 `/utf-8` 会把窄字符串字面量定为 UTF-8：`GetPrivateProfile*A`、`fopen`、`CreateFileA`、`MessageBoxA` 等 A 版 API 在中文 Windows 按 GBK 解释，含中文的路径/ini/文本会乱码或读不到文件——要改用 W 版 API（或 `MultiByteToWideChar` 转换），ini 本身按 ANSI 存（4.2/4.4）。
3. **`DllMain` 保持空**，逻辑全放 `Initialize`。
4. **`SWRS_USES_HASH` 必须在 `#include "swrs.h"` 之前**。
5. **VirtualProtect 必须恢复**；改 `.rdata` 虚表也要包；改代码后 `FlushInstructionCache`。
6. **handler 签名与原函数一致**（`__fastcall`、参数布局；为什么 `__fastcall` 能接 `__thiscall`、多参数成员怎么加占位见 5.2 警告块），回链不丢参（`BGMChanger.cpp:167` 范例）。
7. **给游戏的对象用 `SWRS_new` 分配**，否则游戏 `delete` 会堆损坏。
8. **地址写错 = 崩溃**：先查 5.3-5.6；新地址需逆向确认；虚表偏移按类核对（5.2 警告）。
9. **32 位**：任何 64 位假设都挂。
10. **SokuEngine 注入子 DLL 的坑**：SokuEngine detour 了 `LoadLibraryW`，注入子 DLL 须用 `LoadLibraryExW` 否则被卸载（`Autopunch.c:192`）。
11. **不动库文件**（除根 `CMakeLists.txt` 注册）；不擅自重构现有模块；不改游戏库与他人 mod。
12. **版权**：见 4.5——署名、注明来源、不打包他人资源与程序集。

---

## 8. 现有模块参考索引

> 完整实现**线上看**：`github.com/SokuDev/SokuMods/tree/master/modules/<名>`——本文档只给要点、模式与行号；写复杂模块（UI 绘制、完整工程）时直接读上游源码照抄。

| 需求类型 | 参考模块 |
|---|---|
| 纯字节补丁（最小示例） | `FixMeiling236/main.cpp`（21 行） |
| 多选项 ini 数据驱动补丁 | `MemoryPatch`（hex 地址→字节串，按版本套补丁） |
| 改 call 目标 + ini + IFileReader | `BGMChanger` |
| 虚表 hook | `NetBattleCounter`、`ReplayDnD` |
| 扩对象挂成员 / 文字渲染 | `NetProfileView` |
| 跳过整段代码 | `NetProfileView` |
| 改 call（不留回链） | `NetBellChanger` |
| Detours hook / 窗口子类化 | `WindowResizer`、`DPadFix` |
| 内存补丁工具头 | `CharactersInForeground/THMemPatcher.hpp` |
| D3D 绘制/ImGui/UI | `ReplayInputView+`、`LabTool` |
| 渲染 hook + 热键轮询 | `LabTool` |
| 窗口钩子 | `SokuStreaming/Utils/InputBox.cpp`；SkipIntro 源码在未检出子模块（`CMakeLists.txt:284`，需 `git submodule update`） |
| 命令行拖放 | `ReplayDnD` |
| SokuEngine 事件订阅 | `InGameHostlist/dllmain.cpp` |
| 模块内再加载子 DLL | `DiscordIntegration/Loader.c` |
| 网络/COM | `UPnPNat`、`Autopunch`（纯 C，LoadLibraryExW 坑） |

---

*本文档由库内源码综合生成（行号/地址/函数体经逐一核对并全文收录）；以 `include/swrs.h`、`modules/` 源码为准。*
