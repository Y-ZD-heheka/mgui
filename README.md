# MGUI

C++23 / clang-cl / CMake+Ninja / Win32 + OpenGL 3.3 的即时模式 GUI 工具包：
retained widget 树 + 即时模式绘制，内部大量使用无锁结构（latest-wins 帧交接、
MPMC 输入队列、work-stealing 线程池）。仅支持 Windows x64 与 OpenGL 3.3；
开发/测试编译器为 clang-cl（LLVM），其他编译器可能可用但不保证
（`CMakeLists.txt:4-7`）。

## 功能与控件清单

以下清单对应当前代码库中实际存在的实现：

**基础控件**（`include/mgui/widgets/controls.hpp`）

- `Label` — 静态文本，可对齐/着色
- `Button` — 圆角强调色按钮，hover/press 动画（Tween）
- `Checkbox` — 复选框
- `Slider` — 水平数值滑杆，拖拽或点击设置，支持键盘
- `ProgressBar` — 只读进度条
- `Panel` — 圆角背景容器，可带标题，裁剪子组件
- `Stack` — 垂直/水平容器布局（padding/spacing/auto_size）
- `ScrollView` — 垂直滚动容器，支持滚轮

**常用组件**（`include/mgui/widgets/components.hpp`）

- `Separator` — 1px 分隔线（水平/垂直）
- `TextBox` — 单行文本编辑：光标、选择（shift/方向键、Ctrl+A）、
  剪贴板复制粘贴（Ctrl+C/V）、placeholder
- `RadioButton` — 按 `group` 互斥（全树搜索）
- `ToggleSwitch` — 动画开关
- `ComboBox` — 闭合按钮 + 浮层弹出列表
- `Tabs` — 标签栏 + 页面切换
- `MenuBar` — 顶部菜单栏 + 浮层下拉
- `Dialog` — 模态对话框，经 `WidgetRoot::open_modal()` 打开
  （模态期间子树之外的鼠标事件被消费，键盘路由到对话框）

**布局**（`include/mgui/widgets/layouts.hpp`）

- `GridLayout`、`FlowLayout`、`FormLayout`、`AnchorLayout`

**图片**（`include/mgui/widgets/image_view.hpp`、`include/mgui/render/image.hpp`）

- `ImageView` — 显示动态上传的图片纹理；`Fit::Stretch/Uniform/Center`
  三种映射方式，支持 tint；纹理为 0 时绘制占位符
- `Application::load_image(path)` — 同步解码 PNG/BMP 并缓存像素，
  由渲染线程异步上传 GPU，返回纹理句柄（失败返回 0）

**交互基础设施**（`include/mgui/widgets/widget.hpp`）

- 焦点：`WidgetRoot::set_focus/focused_widget`，`focusable` 标志
- tooltip：悬停停留 0.5s 后显示（`WidgetRoot::tooltip_widget`）
- overlay 层：弹出菜单/对话框优先接受命中测试
- 动画：`Tween` + `is_animating()` 驱动 lazy rendering 持续出帧

**调试/QA 设施**（`include/mgui/debug/debug_controller.hpp`）

- 原生截图（glReadPixels，渲染线程在 SwapBuffers 前捕获）
- PNG 帧序列录制（`recordings/` 目录）
- 框架级输入注入（`debug().inject()`，与真实输入走同一无锁队列）
- OS 级输入注入（SendInput）
- 帧统计：frames_published / frames_rendered / fps / 各级延迟
- 无依赖 PNG 编码器（`debug::write_png_rgba`，stored deflate 块）

## 架构

线程模型（见 `include/mgui/app/application.hpp:1-11` 注释）：

- **UI 线程**（`run()`）：消息泵、输入分发、widget 更新、帧构建。
  Lazy rendering：只有输入、动画或显式 `invalidate()` 置脏时才重建帧。
- **渲染线程**：通过无锁 latest-wins 交接（`FrameHandoff<Frame, 4>`）消费
  已发布帧，绘制、捕获调试输出、呈现。
- **工作线程池**：用户任务卸载（`ThreadPool`，每 worker 一个有界
  Chase-Lev deque + 全局 MPMC 队列 + work-stealing）；任务完成回调可从任意
  线程调用 `invalidate()` 调度 UI 帧。
- **输入路径**：Win32 窗口过程 → `MpmcQueue<InputEvent>`（有界 4096）→
  UI 线程 `pump_input()` 分发；debug 注入的事件走同一条队列。
- **图片路径**：`load_image()` 在 UI 线程同步解码（小图），像素暂存后由
  渲染线程在 `drain_image_uploads()` 中上传；没有 `unload_image()`（纹理与
  Application 同生命周期，避免跨线程释放竞争）。

widget 树只属于 UI 线程；事件只在 UI 线程分发。`Application::on_frame`
钩子在 UI 线程帧重建前调用，是 `run()` 期间安全变更 widget 树的唯一入口
（demo 与 soak 测试均依赖此约定）。

## 目录结构

```
include/mgui/   公开头文件（app / core / debug / platform / render / widgets）
src/            实现（与 include 镜像；platform 为 Win32/GL 层）
examples/       demo.cpp —— 交互式演示应用
tests/          gtest 测试（test_*.cpp 由 glob 自动收集，无需登记）
cmake/          （当前为空，预留）
build/          clang-cl-debug 预设输出
build-release/  clang-cl-release 预设输出
build-asan/     clang-cl-asan 预设输出（AddressSanitizer）
```

## 构建

前置条件：Windows x64、clang-cl（LLVM，含 ASan 运行时）、Ninja、
CMake ≥ 3.20、支持 OpenGL 3.3 的显卡驱动。

configure 阶段通过 FetchContent 拉取 googletest v1.17.0，需要网络；
如处于代理环境，预设已内置 `HTTPS_PROXY`/`HTTP_PROXY`
（`CMakePresets.json`），手动 configure 时请自行设置。

```bash
# Debug（build/）
cmake --preset clang-cl-debug
cmake --build --preset build-debug

# Release（build-release/）
cmake --preset clang-cl-release
cmake --build --preset build-release

# Debug + AddressSanitizer（build-asan/，见下文"Soak 与 ASan"）
cmake --preset clang-cl-asan
cmake --build --preset build-asan
```

CMake 选项：

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `MGUI_BUILD_TESTS` | 顶层构建时 ON | 构建 gtest 测试（自动拉取 googletest） |
| `MGUI_BUILD_EXAMPLES` | 顶层构建时 ON | 构建 `mgui_demo` |
| `MGUI_ENABLE_ASAN` | OFF | clang-cl 下启用 AddressSanitizer |

demo 可执行文件：`build/examples/mgui_demo.exe`（或 `build-release/...`）。

## 调试快捷键

运行 demo（或任何使用 `Application` 的程序）时（`src/app/application.cpp:340-371`）：

| 键 | 功能 |
| --- | --- |
| `F2` | 切换 widget 边界调试框（debug bounds） |
| `F3` | 切换帧统计覆盖层（fps、构建/渲染耗时、池状态等） |
| `F11` | 开始/停止 PNG 帧录制（输出到 `recordings/`，10 fps） |
| `F12` | 截图保存为 `screenshot_<时间戳>.png`（当前目录） |

## 测试

```bash
ctest --test-dir build --timeout 120
```

（或 `ctest --preset test-debug`。）测试文件 `tests/test_*.cpp` 由
`tests/CMakeLists.txt` 的 `file(GLOB ... CONFIGURE_DEPENDS)` 自动收集，
新增测试无需改动 CMake。依赖窗口/OpenGL 的用例在初始化失败时自动
`GTEST_SKIP`（如 `tests/test_integration.cpp:47-49`），因此无显示环境
的机器上测试套件依然全绿（相关用例记为跳过）。

### demo 自动化（CI/截图验证）

`examples/demo.cpp:424-444` 支持环境变量脚本化：

- `MGUI_DEMO_SHOT=path.png` — 启动 2.5s 后截图到 path 并自动退出
- `MGUI_DEMO_TAB=1` — 直接从 Layouts 标签页开始
- `MGUI_DEMO_DIALOG=1` — 启动时打开模态对话框

```bash
# Git Bash 示例
MGUI_DEMO_SHOT="C:\Users\15796\Desktop\MGUI\build\shot.png" \
  build-release/examples/mgui_demo.exe
```

## Soak 与 ASan

`MGUI_ENABLE_ASAN=ON`（或 `clang-cl-asan` 预设）对 `mgui`、`mgui_tests`、
`mgui_demo` 与 googletest 追加 `-fsanitize=address` 编译与链接选项，并强制
使用共享发布 CRT（clang 的 Windows ASan 不接受 `/MDd` 调试运行时；调试信息
与 `-O0` 保留）。googletest 也必须一起插桩：MSVC STL 会为 ASan 编译的 TU
发出容器注解指令（`/FAILIFMISMATCH:"annotate_string=1"` +
`DEFAULTLIB:stl_asan.lib`），同一可执行文件内注解/非注解对象混链会触发
lld-link 的一致性检查失败。

CMake 对 clang-cl 直接用 lld-link 链接可执行文件（会忽略链接期的
`-fsanitize=address`），因此配置时还会把 ASan 运行时导入库
（`clang_rt.asan_dynamic-x86_64.lib` 与
`clang_rt.asan_dynamic_runtime_thunk-x86_64.lib`，取自 LLVM 的
`lib/clang/<ver>/lib/windows/`，不在 bin/）复制到 `<binary dir>/asan_rt/`
并显式链接；`clang_rt.asan_dynamic-x86_64.dll` 同时被复制到可执行文件旁，
因此无需调整 PATH。若手动构建时缺少该 DLL 导致 exe 无法启动，请从上述
目录复制到二进制旁或将其加入 PATH。

**Windows 上没有 LeakSanitizer**，约定设置 `ASAN_OPTIONS=halt_on_error=1`
（不依赖泄漏检测；`test-asan` 测试预设已内置该环境变量）。任何 ASan
报告都会使进程以非零码退出，ctest 将其记为失败。

```bash
cmake --preset clang-cl-asan
cmake --build --preset build-asan
ctest --test-dir build-asan            # 常规门控（soak 用例默认跳过）
```

soak 测试（`tests/test_soak.cpp`）默认 `GTEST_SKIP`，仅当
`MGUI_SOAK=1` 时运行；时长由 `MGUI_SOAK_SECONDS` 控制（默认 30 秒）：

```bash
# ASan 构建下运行 soak（ctest 超时给足 600s）
ASAN_OPTIONS=halt_on_error=1 ctest --test-dir build-asan -R "^Soak" --timeout 600
# 或直接运行
build-asan/tests/mgui_tests.exe --gtest_filter=Soak*
```

- `SoakTest.InputFloodStaysHealthy` — 驱动线程经 `debug().inject()` 在
  时长窗口内注入随机鼠标移动/点击与键盘事件（刻意避开 F2/F3/F11/F12），
  断言 frames_published/frames_rendered 持续增长、干净退出。
- `SoakTest.WidgetChurnStaysHealthy` — 经 `on_frame` 钩子在 UI 线程循环
  追加"50 行 Label + 1 个 ImageView（素材由 `debug::write_png_rgba` 运行时
  生成）"的批次并 invalidate（widget 树当前没有移除 API，旧批次置为不可
  见而非删除），断言帧持续产出、K 轮全部完成、干净退出。

判定标准：进程零退出、无 ASan 报告、帧计数持续增长、`app.stop()` 后
`run()` 正常返回。

**ThreadSanitizer**：在本项目的工具链（clang-cl 23.1.7，target
`x86_64-pc-windows-msvc`）下不可用——clang-cl 对 `-fsanitize=thread` 直接
报 `unsupported option ... for target 'x86_64-pc-windows-msvc'`（已实测）。
因此本仓库不配置 TSan 预设；数据竞争验证依赖代码审查与 ASan soak。

## 已知限制

- **字体图集仅覆盖 ASCII 32..126**（`include/mgui/render/font_atlas.hpp:22-24`；
  非 ASCII 码点在绘制时被跳过，见 `include/mgui/render/render_context.hpp:74-75`）。
  中文/CJK 文本不会显示。
- **PNG 解码支持矩阵**（`include/mgui/render/image.hpp:1-13`）：8-bit 深度、
  颜色类型 0（灰度）/2（RGB）/3（调色板）/6（RGBA）、非隔行、滤波器 0-4、
  stored/fixed/dynamic-Huffman deflate 块；1/2/4/16-bit 深度与 Adam7 隔行
  被明确拒绝（返回无效 Image，不会静默误解码）。BMP 支持 BI_RGB 未压缩
  24/32-bit（BITMAPINFOHEADER，top-down/bottom-up）。
- **平台限定**：仅 Windows（Win32 窗口 + OpenGL 3.3 core profile，
  VBO + 330 core 着色器），无 Linux/macOS 后端。
- **`load_image` 同步解码**：大图会阻塞 UI 线程（已知限制，小图无碍）；
  且没有 `unload_image()`，纹理与 Application 同生命周期。
- **widget 树只增不减**：没有 remove/detach API，移除组件需靠 `visible`
  标志或重建 Application。
- 录屏输出为 PNG 序列（stored deflate，未压缩），转视频需借助 ffmpeg 等
  外部工具（`include/mgui/debug/png_writer.hpp:1-4`）。