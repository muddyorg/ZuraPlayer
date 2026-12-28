# ZuraPlayer

一个对标 Windows 本地视频播放器，目标只有两个：**不卡顿**、**好看**。

技术栈刻意保持纯原生 C++，不引入 Qt、不引入任何 Web 运行时（无 HTML/CSS/JS/浏览器内核）。

## 架构

```
┌──────────────── DirectComposition 合成树 ────────────────┐
│                                                          │
│  Visual[0]  视频层    ← 独立 composition swapchain        │
│  Visual[1]  界面层    ← 独立 composition swapchain（预乘） │
│                                                          │
└──────────────── DWM 以显示器刷新率合帧 ────────────────────┘
        视频按视频帧率更新 · UI 按动画帧更新 · 互不等待
```

视频与 UI 是**同级视觉节点**，由 DWM 合成，而不是父子窗口叠加。这样 UI 动画不会被视频帧率拖累，全屏切换也不会闪。

| 层 | 实现 |
|---|---|
| 窗口 | 原生 Win32，无边框自绘标题栏，Per-Monitor V2 DPI |
| GPU | 单一 D3D11 device |
| 合成 | DirectComposition：两条 `CreateSwapChainForComposition` |
| 2D | Direct2D 1.1 + DirectWrite |
| 播放 | `IPlayer` 适配层；`MpvPlayer`（libmpv，必需，缺失时启动报错退出；`NullPlayer` 仅作为无解码模拟保留，不再被使用） |
| 视频 | **libmpv D3D11 render backend → 直接渲染进我们的 `ID3D11Texture2D`（零拷贝）**，`d3d11va` 硬解 |

视频零拷贝链路：

```
mpv 解码(d3d11va) → MPV_RENDER_API_TYPE_D3D11 → ID3D11Texture2D
  → D2D bitmap 包装 → 视频层 swapchain → DirectComposition → Present
```

## 目录

```
src/
  main.cpp              入口（多文件/文件夹参数、--register/--unregister）
  app/                  App：窗口、消息循环、交互、全屏、播放列表、设置
  gfx/                  Renderer：D3D11 + DComp 合成、视频纹理包装、HDR 检测
  ui/                   Ui：自绘标题栏 / 控制栏 / 时间轴 / 播放列表 / 设置 / 右键菜单
  player/               IPlayer 接口、NullPlayer、MpvPlayer、工厂
  core/                 VideoFrame、Config、FileAssoc、MediaProbe
scripts/
  vs.ps1                configure + 打开解决方案
  fetch-mpv.ps1         下载 libmpv、头文件与 Vulkan 加载器
  make-icon.ps1         生成 assets/zuraplayer.ico（多尺寸）
assets/
  zuraplayer.ico        应用图标（16/24/32/48/256，嵌入 exe）
  zuraplayer.rc         图标资源脚本
installer/
  ZuraPlayer.iss        Inno Setup 打包脚本
third_party/mpv/        libmpv 落地位置（见其 README）
```

## 构建

需要 Visual Studio 2026（含「使用 C++ 的桌面开发」工作负载）。

```powershell
# 一键：配置 + 打开 VS2026
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/vs.ps1

# 配置 + 编译 Debug 后打开
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/vs.ps1 -Build
```

手动方式（CMake 需 4.x，VS2026 自带）：

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Debug
```

产物：`build/bin/Debug/ZuraPlayer.exe`（Release 目录同时包含 `libmpv-2.dll` 与 `vulkan-1.dll`）

### 运行依赖

Release 是绿色目录，共三个文件：

```
ZuraPlayer.exe     主程序（静态链接 C/C++ 运行库，不需要 VC++ 2015-2022 Redistributable）
libmpv-2.dll       播放后端（FFmpeg 等已静态链接进这个 DLL）
vulkan-1.dll       Vulkan 加载器（libmpv 加载时是硬依赖，脚本会随包带上）
```

- 系统要求 **Windows 10 1703+**（用到 D3D11 / Direct2D / DirectComposition）
- `vulkan-1.dll` 只用于让 `libmpv` 成功加载；实际解码走 D3D11VA，没有 Vulkan 设备也能播放
- 目标机若已有 1.1+ 的 Vulkan 加载器，可以删掉随包的 `vulkan-1.dll`
- 若 `libmpv` 加载失败（例如缺 DLL），启动时会弹窗说明原因并退出，不会打开无法播放的空壳窗口

### 解决方案文件

CMake 的 VS18 生成器**直接产出 `.slnx`**：

- `build/ZuraPlayer.slnx` —— CMake 自动生成
- `ZuraPlayer.slnx`（仓库根）—— 指向生成项目的便捷入口，已用 MSBuild 验证可构建

首次打开前必须先 configure 一次（`scripts/vs.ps1` 会自动做）。

## 启用真实播放

libmpv 是必需的播放后端，首次构建前需先拉取头文件与运行时（Windows 上缺失头文件会在 configure 阶段直接报错）。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/fetch-mpv.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/vs.ps1 -Build
```

脚本会：

1. 从 [shinchiro/mpv-winbuild-cmake](https://github.com/shinchiro/mpv-winbuild-cmake) 下载 `mpv-dev-x86_64-*.7z`
2. 安装头文件到 `third_party/mpv/include/mpv/`、运行时到 `third_party/mpv/bin/`
3. 补齐 `render_d3d11.h`（dev 包未附带时按构建 commit 拉取）
4. 确保一个 **Vulkan 1.1+ 加载器**（`vulkan-1.dll`）：优先打包系统加载器，没有时从已安装的 Chrome/Edge 中取一个，随产物目录一起分发

CMake 检测到 `include/mpv/client.h` 后自动开启 `ZURA_WITH_MPV`。

> **Vulkan 说明**：libmpv 的 Windows 构建静态依赖 `vulkan-1.dll`。部分机器 System32 里仍是 1.0.x 加载器，会导致 `LoadLibrary` 报 `vkGetPhysicalDeviceProperties2` 找不到。脚本会把系统里 1.1+ 的加载器打包到 `third_party/mpv/bin` 并随产物分发；系统不满足时再从已安装的 Chrome/Edge 取一个 1.1+ 版本；都没有时会提示到 <https://vulkan.lunarg.com/> 安装运行时。

## 使用

```powershell
ZuraPlayer.exe "D:\videos\movie.mkv" "D:\videos\next.mkv"
ZuraPlayer.exe "D:\videos"          # 打开文件夹 → 收集视频进播放列表并播放第一个
```

也可以把文件/文件夹拖进窗口，或按 `O` 打开。

> 打开单个文件时，会自动把同目录下**同系列**的文件加入播放列表：先去掉 `S01E02`、`第1集`、`[01]`、`1080p`、`x264` 等集数/分辨率/编码标记，再比较剩余名称；纯数字命名的文件按文件夹归组。结果用资源管理器式自然排序（`E02` 在 `E10` 前），拖入的文件作为当前项。
>
> 把文件/文件夹直接拖到右侧播放列表上会**追加**到末尾（按大小写不敏感去重，单个文件同样会展开同系列），当前播放不受影响；拖到视频画面则替换当前列表。

| 输入 | 行为 |
|---|---|
| 拖入文件 / `O` | 打开并播放（支持多选/批量拖入） |
| 拖入文件夹 / `Ctrl+O` | 递归收集视频进播放列表并播放第一个 |
| 拖入字幕 | 外挂字幕（`.srt` / `.ass` / `.ssa` / `.vtt` / `.sub`） |
| 双击标题栏 | 最大化 / 还原 |
| 双击画面 | 播放 / 暂停 |
| `空格` | 播放 / 暂停（中止后重新打开当前项） |
| `←` / `→` | 后退 / 前进 5 秒 |
| `X` / `Backspace` | 中止播放，回到空状态 |
| `PageUp` / `PageDown` | 上一集 / 下一集 |
| `Ctrl+←` / `Ctrl+→` | 后退 / 前进 30 秒 |
| `Home` / `End` | 跳到开头 / 结尾 |
| `0`–`9` | 跳到 0%–90% |
| `[` / `]` | 减速 / 加速（0.5x–2x） |
| `\` | 恢复 1x 速度 |
| `Ctrl+M` | 静音 |
| `Ctrl+W` | 关闭当前文件 |
| `Ctrl+Q` | 退出 |
| `F1` | 关于 |
| `F3` | 打开文件 |
| `F4` | 关闭当前文件（清空播放列表） |
| `F5` | 设置面板 |
| `F6` | 显示 / 隐藏播放列表 |
| `F7` | 显示 / 隐藏控制栏 |
| `Ctrl+F1` | 属性（文件 / 编码 / 解码器信息） |
| `F11` | 全屏切换 |
| `F2` | 截图（保存到 `图片\ZuraPlayer`） |
| `Ctrl+D` | 收藏当前文件 |
| `Ctrl+Enter` | 全屏+（全屏并隐藏控制栏 / 标题栏） |
| `Z` / `Shift+Z` | 字幕延迟 -0.1s / +0.1s |
| `C` / `Shift+C` | 音轨延迟 -0.1s / +0.1s |
| `↑` / `↓` / 滚轮 | 音量（播放列表上滚轮为滚动） |
| `F` / `Enter` | 全屏切换 |
| `Esc` | 关闭菜单 / 属性 / 设置，或退出全屏 |
| `A` | 切换下一条音轨 |
| `S` | 切换下一条字幕轨 |
| `V` | 显示 / 隐藏字幕 |
| `N` / `P` | 下一条 / 上一条 |
| `.` | 单帧步进（需要 libmpv 后端） |
| `L` | 显示 / 隐藏右侧停靠的播放列表 |
| `Ctrl+,` | 打开设置面板 |
| `Delete` | 删除播放列表中的项 |
| 拖动列表项 | 调整播放顺序 |
| `Ctrl` + 点击列表项 | 多选（移开即拖出文件） |
| `Shift` + 点击列表项 | 范围选择 |
| `Ctrl+A` | 全选播放列表 |
| `Ctrl+↑` / `Ctrl+↓` | 选中项上移 / 下移 |
| `Delete` | 删除选中项（无选中时删当前/悬停项） |
| 单击列表项 | 选中（不播放） |
| 双击列表项 | 播放该项 |
| 拖动列表项 | 调整播放顺序（多选时整组移动） |
| `Ctrl` + 拖动列表项 | 把文件拖出到资源管理器或其他应用 |
| 右键列表项 | 播放 / 上移 / 下移 / 移除选中 (N) / 全选 / 取消选择 / 在资源管理器中显示 / 清空播放列表 |
| 右键画面 / 控制栏 | 完整菜单（见下） |

### 右键菜单

菜单结构，支持任意层级子菜单、快捷键提示与勾选状态：

| 一级菜单 | 内容 |
|---|---|
| 打开 / 工具栏 / 收藏 / 关闭 | 打开文件（F3）、打开文件夹（Ctrl+O）、最近播放；控制栏（F7）/ 标题栏 / 播放列表（L）；收藏当前文件（Ctrl+D）与收藏列表；关闭当前文件（F4） |
| 播放 | 播放暂停、停止、上下集、±5s / ±30s、开头结尾、单帧步进、**章节**（显示时间与当前章勾选）、播放速度、循环、随机 |
| 字幕 | 显示/隐藏、加载、字幕轨道、延迟（±0.1s~±1s）、样式（字号 / **字体子菜单** / 颜色 / 背景 / 描边） |
| 视频 | 画面比例、旋转、水平/垂直翻转、去隔行、HDR、锐化、降噪、**解码方式（自动 / D3D11VA 硬解 / 软件）**、画面调节（亮度 / 对比度 / 饱和度 / 伽马） |
| 声音 | 静音、音量、音轨、**音频设备（输出设备列表）**、音轨延迟、声道（立体声 / 仅左 / 仅右） |
| 皮肤 | 主题色（紫罗兰 / 海蓝 / 琥珀 / 薄荷 / 玫红）、重置界面布局 |
| 配置/语言/其他 | 打开配置目录、重置所有设置、语言、关于（F1） |
| 帧位 / 屏幕 | 窗口九宫格定位；最前端显示、全屏（Enter）、全屏+（Ctrl+Enter）、选择显示器 |
| 选项 / 属性 / 退出 | 对应 F5 / Ctrl+F1 / Alt+F4 |

> 播放列表（F6）和控制栏（F7）没有单独的一级菜单项，快捷键仍然有效；截图仍使用 `F2`。

> 翻转、画面调节、锐化 / 降噪、声道等能力依赖 libmpv，在无 mpv 的环境下程序无法启动。

内嵌字幕和外挂字幕由 libmpv 直接混入视频纹理；`sub-auto=fuzzy` 会自动加载同名外挂字幕。

视频内嵌章节（MKV/MP4 等容器）通过 libmpv `chapter-list` 读取：进度条上显示章节刻度，右键 `播放 → 章节` 可查看章节标题/时间并跳转（当前章打勾），悬停进度条显示鼠标所在章节，切换章节或跳转时弹出标题提示。无章节的文件显示“无”占位。

## 设置

`Ctrl+,` 或控制栏齿轮：

- 字幕字号（− / +）、字体（下拉选择）、颜色（循环切换）
- 字幕背景 / 描边开关
- 播放记忆开关
- **最前端显示**：窗口保持在其他窗口之上（Windows / Linux X11；Wayland 的 xdg-shell 不支持客户端置顶）
- **播放列（右侧）**：解码方式（自动 / D3D11VA 硬解 / 软件）、音频设备、音轨、字幕轨道、声道；点击弹出下拉菜单选择，解码方式切换后立即按原位置重载
- **HDR 输出（实验）**：仅在显示设备支持 HDR 时可开启
- 文件关联（HKCU，无需管理员）

除设置面板外，右键菜单还提供：控制栏 / 标题栏开关、主题色、最近播放、收藏（`Ctrl+D` 收藏当前文件）、窗口九宫格定位、显示器切换、媒体属性（`Ctrl+F1`）与关于面板（`F1`）。解码方式与音频输出设备也在右键菜单中切换，并会持久化到配置。

设置保存在 `%LOCALAPPDATA%\ZuraPlayer\config.ini`；播放位置按文件记录，关闭时与播放中定期保存。收藏与最近播放列表同样持久化。每个文件的时长与观看进度也会缓存（`duration|` / `progress|`），用于播放列表右侧的时长和百分比显示。解码方式（`hwdec=`）与音频设备（`audio_device=`）也会保存。

播放列表也保存在同一个文件里：退出时写入，下次**无参数启动**时自动恢复；如果启动时传入了文件/文件夹，则以新内容为准。恢复时会跳过已经不存在的文件。

命令行维护文件关联：

```powershell
ZuraPlayer.exe --register
ZuraPlayer.exe --unregister
```

## 打包

先构建 Release，然后用 Inno Setup 编译 `installer/ZuraPlayer.iss`，产物在 `dist/`。

## 当前状态与限制

**已完成**

- 双 swapchain + DirectComposition 合成，UI 与视频独立刷新
- 无边框自绘标题栏（拖动 / 双击最大化 / 最小化 / 关闭 / 边缘缩放），紧凑圆角窗口按钮 + 应用图标，**拖动窗口不阻塞播放**
- D2D 控制栏、hover 缓动与防抖、空闲自动隐藏
- 控制栏传输按钮：上一集 / 后退 10s / 播放暂停 / 前进 10s / 下一集 / 中止
- 按钮 tooltip 显示功能与对应快捷键
- 多级右键菜单：打开 / 工具栏 / 收藏 / 关闭 / 播放 / 字幕 / 视频 / 声音 / 皮肤 / 配置 / 帧位 / 屏幕 / 选项 / 属性 / 退出，支持多层子菜单、快捷键提示与勾选
- 属性面板（`Ctrl+F1`：路径 / 大小 / 分辨率 / 帧率 / 编码 / 码率 / 解码器）、关于面板（`F1`）
- 收藏夹（`Ctrl+D`）、最近播放、主题色切换、控制栏 / 标题栏显示开关、窗口九宫格定位、多显示器切换
- 视频调节（亮度 / 对比度 / 饱和度 / 伽马）、水平/垂直翻转、去隔行、锐化、降噪、声道选择（libmpv 后端）
- 解码方式切换（自动 / D3D11VA 硬解 / 软件，切换后自动按原位置重载当前文件）、音频输出设备选择（mpv `audio-device-list`），并在控制栏显示当前解码器
- 截图（F2，保存到 `图片\ZuraPlayer`）、字幕/音轨延迟调节、操作 toast 提示
- 播放列表**右侧停靠**：挤压视频区域、可拖动分隔条调宽、开关与宽度持久化
- **播放列表行信息**：每行显示总时长与观看百分比；百分比对所有看过的文件持久化（旧版本只有续播点的文件会自动换算），看到 90% 以上再切集会被记为 100% 并清除续播点；未播放过的文件通过 Shell 属性（`System.Media.Duration`）在后台探测时长，不阻塞界面；行高压缩为 32 DIP，一屏能看到更多集数
- **同系列自动入列**：打开/拖入单个文件时，自动收集同目录同系列（S01E01、S01E02…）并按名称自然排序
- **拖放追加**：拖到右侧播放列表追加（去重），拖到视频区替换
- 拖入文件夹只进播放列表
- 视频零拷贝（D3D11 render backend + `d3d11va`），控制栏显示当前解码器
- 软件渲染后端作为回退
- 音轨 / 字幕轨切换、外挂字幕、字幕字体/颜色/字号
- 内嵌章节：进度条章节刻度、右键章节菜单跳转（时间/当前章勾选）、切章与跳转提示、进度条悬停显示章节名
- 循环播放、随机播放、画面比例、旋转、最前端显示（Windows / Linux X11）、音轨/字幕按名称选择
- 播放列表：拖拽排序、右键菜单、删除、自动连播
- 播放列表批量操作：`Ctrl`/`Shift` 多选、`Ctrl+A` 全选、整组上移/下移、批量删除；单击选中、双击播放
- 播放列表滚动条、打开时自动定位到当前集、行悬停显示完整文件名
- OLE 拖出：`Ctrl` + 拖动播放列表项，可拖到资源管理器或其他应用
- 播放记忆、设置持久化、文件关联、安装脚本
- **播放列表持久化**：退出时保存，下次无参数启动自动恢复（自动过滤已不存在的文件）
- 应用图标：圆角深色底 + 紫色播放键（16/24/32/48/256），嵌入 exe、任务栏与安装包；`scripts/make-icon.ps1` 可重新生成
- 双击画面播放 / 暂停；`Esc` 关闭菜单、属性与设置
- 高 DPI 下最小窗口按 DIP 缩放，避免 125%/150% 缩放下界面挤压
- HDR 检测 + 实验性 10-bit / PQ 输出路径
- Per-Monitor V2 DPI、全屏、拖放、文件对话框、命令行多文件/文件夹

**已知限制**

- **HDR 输出未在真实 HDR 显示器上验证**：代码已包含检测、`R10G10B10A2` 视频 swapchain 与 `DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`，但本机为 SDR，设置为"不可用"；HDR 片源默认走 tone-mapping
- 未实现自动更新（需要发布渠道）
- 字幕颜色为预设循环，非任意取色；字体为预设下拉列表
- 画面调节、翻转、锐化 / 降噪、声道切换依赖 libmpv
- Wayland 下 xdg-shell 没有客户端置顶协议，最前端显示仅在 Windows / Linux X11（含 XWayland）可用
- 标题栏为手动拖动，暂不支持 Aero Snap（拖到屏幕边缘吸附）；缩放边框仍走系统模态循环，缩放瞬间可能顿一下

## 路线图

- **M1** 合成骨架、D2D 控制栏、动画、DPI、全屏、播放器抽象 ✅
- **M2** libmpv 视频接入、letterbox、运行时依赖处理 ✅
- **M3** 零拷贝 GPU 视频层（D3D11 render backend）、`d3d11va` 硬解 ✅
- **M4** 音轨/字幕切换、外挂字幕、播放列表与自动连播 ✅
- **M5** 自绘标题栏、设置面板、播放记忆、文件夹扫描、文件关联、安装脚本 ✅
- **M6** 字幕字体/颜色、右键菜单、HDR 检测与实验输出 ✅
- **M7** OLE 拖出 ✅、同系列自动入列 ✅、HDR 真机验证与调优、自动更新、主题
