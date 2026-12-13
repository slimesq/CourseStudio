# 单元 13　WinRT 基础与 WGC 采集会话

**专题四　画面合成与采集**　·　**P1 重点掌握**　·　**首轮建议 2～3 小时**

## 一、要解决什么问题

场景 A 把课件窗口铺满画布，场景 B 把它缩小，给摄像头留出位置。两个场景各有一个课件图层，共用同一个 `WGCCapture` 对象。

**同样从 A 切到 B，为什么编辑窗口能沿用原来的采集会话，直播窗口却可能重新启动采集？**

先用单元 04 学过的活跃计数比较两种切换顺序，再跟踪采集会话从启动到关闭的过程。读到 `WGC Session Started` 这条日志时，想一想还要检查什么才能确认已经取到首帧。

## 二、核心知识

### 1. 采集一个窗口要用到哪些对象？

Windows Graphics Capture（WGC）是 Windows 运行时（WinRT）提供的一组图形采集接口。CourseStudio 通过 C++/WinRT 调用它们。先看 [WGCCapture.h](../../Core/WGCCapture.h) 中的三个成员。

| 成员 | WinRT 类型 | 在本例中的作用 |
| --- | --- | --- |
| `m_item` | `GraphicsCaptureItem` | 指定要采集的课件窗口，提供画面尺寸 |
| `m_framePool` | `Direct3D11CaptureFramePool` | 存放采集帧，通过 `FrameArrived` 事件通知程序取帧 |
| `m_session` | `GraphicsCaptureSession` | 把采集目标和帧池关联起来，控制采集的启动和关闭 |

ECloudAssistant 的 `GDIScreenCapture` 在自己的线程里调用 `av_read_frame()` 主动读取桌面画面。这里由 WGC 帧池发出通知，程序在回调中调用 `TryGetNextFrame()` 取帧。

### 2. 窗口句柄和 D3D11 设备各有什么用？

[SourceFactory.h](../../Model/SourceFactory.h) 创建窗口源时，调用 `setTargetWindow()` 保存窗口句柄 `HWND` 和已有的 D3D11 设备。此时还没有启动采集。

**窗口句柄指定采集目标。** [WGCCapture.cpp](../../Core/WGCCapture.cpp) 的 `startSession()` 通过 `IsWindow()` 检查窗口句柄。检查通过后，程序调用 `IGraphicsCaptureItemInterop` 接口的 `CreateForWindow()` 创建 `m_item`。帧池尺寸取自 `m_item.Size()`，宽或高小于等于 0 时启动失败。

**已有的 D3D11 设备用来创建帧池。** 程序用 `ComPtr` 的 `As()` 取得同一设备的 `IDXGIDevice` 接口，再通过 [VideoUtils.cpp](../../Core/VideoUtils.cpp) 中的函数把它包装成 WinRT 可用的设备对象。

```text
ID3D11Device                  项目已有的设备
    ↓ m_d3dDevice.As(&dxgiDevice)
IDXGIDevice
    ↓ VideoUtils::CreateDirect3DDevice()
IDirect3DDevice               WinRT 设备对象
    ↓ CreateFreeThreaded()
m_framePool                   采集帧池
```

**WinRT 按线程初始化。** 文末的独立实验在调用 WGC 前，用 [winrt::init_apartment()](https://learn.microsoft.com/zh-cn/windows/apps/develop/cpp-winrt/get-started) 为当前线程初始化 WinRT 和 COM，结束时在同一线程调用 `winrt::uninit_apartment()`。这一步由实验入口负责，`WGCCapture::start()` 本身没有调用它。

## 三、项目源码分析

### 1. 切换场景时，活跃计数有没有归零？

[Scene.cpp](../../UI/Screen/Scene.cpp) 在激活场景时对每个图层的源调用 `retain()`，停用时调用 `release()`。在 [ISource.h](../../Model/ISource.h) 中，只有计数从 **0 变为 1** 时，`retain()` 才调用 `start()`。计数从 **1 变为 0** 时，`release()` 调用 `stop()`。

假设只有 A 和 B 使用这个窗口源，切换前只有 A 处于激活状态，窗口始终有效，每次启动都成功。

| 窗口模式与源码入口 | 从 A 切到 B 的顺序 | 活跃计数 | 采集会话 |
| --- | --- | :---: | --- |
| 编辑窗口 [SceneViewController.cpp](../../UI/Screen/SceneViewController.cpp) 的 `performSceneSwitch()` | 先激活 B，再停用 A | 1 → 2 → 1 | 沿用原会话 |
| 直播窗口 [ScreenWindow.cpp](../../UI/Screen/ScreenWindow.cpp) 的 `onSceneSelected()` | 先停用 A，再激活 B | 1 → 0 → 1 | 关闭原会话，再创建新会话 |

**两种模式都复用了同一个窗口源。** 直播窗口切换时，计数短暂归零，`stop()` 关闭了会话，但保留了窗口句柄和设备。B 激活时，程序用它们重新启动采集。

如果窗口没有画面，先查 `start()` 的返回值。`retain()` 忽略了这个返回值，启动失败时也没有回退计数。因此，活跃计数为 1 只能说明有一个使用者。

### 2. 会话启动后，怎样确认已取得首帧？

`WGCCapture::start()` 发现正在采集时直接返回 `true`。需要启动时，它先检查设备，再进入 `startSession()`。沿着窗口采集路径，看清谁负责取帧、谁负责停止。

```text
setTargetWindow() 保存目标
    ↓ 首次使用
start() → startSession() → 校验句柄 → 创建采集目标 → 创建帧池
    ↓
注册 FrameArrived → 创建会话 → StartCapture()
    ├─ 帧池通知时      onFrameArrived() → TryGetNextFrame()
    └─ 活跃计数归零时  stop() → 关闭会话 → 关闭帧池 → 清理缓存
```

在 `startSession()` 中找到这几行。

```cpp
m_framePool = WGC::Direct3D11CaptureFramePool::CreateFreeThreaded(
    winrtDevice, WGD::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);

m_framePool.FrameArrived({this, &WGCCapture::onFrameArrived});
m_session = m_framePool.CreateCaptureSession(m_item);
m_session.StartCapture();
m_isCapturing = true;
```

- **创建帧池。** 像素格式是 BGRA，`2` 表示有两个缓冲区。使用 [CreateFreeThreaded()](https://learn.microsoft.com/zh-cn/uwp/api/windows.graphics.capture.direct3d11captureframepool.createfreethreaded?view=winrt-26100) 时，帧池在自己的工作线程上触发 `FrameArrived`。
- **注册回调。** 和 ENET 的 `SetReadCallback()` 一样，注册时只指定事件发生后要执行的函数。这里的 `this` 指向当前窗口源。
- **启动会话。** `StartCapture()` 正常返回后，程序把 `m_isCapturing` 设为 `true`，随后打印启动日志。启动代码没有等待首帧。

接着看 `onFrameArrived()` 的开头。参数 `sender` 就是发出通知的帧池。

```cpp
auto frame = sender.TryGetNextFrame();
if (!frame)
    return;
```

**判断首帧是否到达，要看 `frame` 是否非空。** 取到空帧时，`return` 只结束本次回调，下一次通知到来时仍可取帧。

启动代码和回调在不同线程上执行。调试时，首次回调可能比启动日志更早出现。

### 3. 停止采集时，哪些资源会被清理？

**正常停止。** `stop()` 依次调用 `m_session.Close()` 和 `m_framePool.Close()`，分别将成员引用置空。随后释放 `m_item`，将 `m_isCapturing` 设为 `false`，最后加锁清理当前纹理视图、缓存和新帧标志。析构函数也会调用 `stop()`。

**回调何时结束？** 注册时传入了 `this`，代码没有保存用于取消订阅的事件令牌。`stop()` 中也没有显式等待回调退出。仅凭停止日志，无法判断已进入的回调何时返回。

**启动中途发生异常。** 如果 `StartCapture()` 抛出异常，`m_isCapturing` 仍为 `false`。异常处理会调用 `stop()`，但它在入口处就直接返回，跳过了上述两次 `Close()`。

## 四、实践验证

文末脚本只采集自己创建的测试窗口，不保存画面。它用 `retain()` 和 `release()` 模拟两种场景切换顺序，实际运行项目的 WGC 采集代码，无需启动编辑器或连接直播服务。

三组实验各自从零计数。`starts`、`sessionClosed`、`poolClosed` 分别统计 `StartCapture()`、会话 `Close()` 和帧池 `Close()` 正常返回的次数。先比较 `editor` 和 `live` 切到 B 后的计数，再往前找出差异从哪一步开始。以下是本机输出，已省略编译和项目日志。

```text
editor A    starts=1 sessionClosed=0 poolClosed=0
editor A    callback=1 otherThread=1 gotFrame=1
editor A+B  starts=1 sessionClosed=0 poolClosed=0
editor B    starts=1 sessionClosed=0 poolClosed=0
editor none starts=1 sessionClosed=1 poolClosed=1
live   A    starts=1 sessionClosed=0 poolClosed=0
live   A    callback=1 otherThread=1 gotFrame=1
live   gap  starts=1 sessionClosed=1 poolClosed=1
live   B    starts=2 sessionClosed=1 poolClosed=1
live   none starts=2 sessionClosed=2 poolClosed=2
closed startResult=0 invalidWindow=1 starts=0
All checks passed
```

- **比较切换顺序。** `editor` 组先出现 `A+B`，切到 B 后仍是 `starts=1`。`live` 组的 `gap` 表示 A 已停用、B 尚未激活，此时会话和帧池已各关闭一次。激活 B 后，`starts` 变为 2。两组的 `none` 都表示 B 也已停用。
- **确认首帧。** 两组都在激活 A 后最多等待 5 秒。`callback=1` 表示进入回调，`otherThread=1` 表示回调线程与启动线程不同，`gotFrame=1` 表示取到过非空帧。切到 B 后只检查会话的启停次数。
- **定位启动失败。** `closed` 组先绑定窗口，再销毁窗口，最后调用 `start()`。`startResult=0` 只能说明启动失败。`invalidWindow=1` 说明程序确实进入了 `IsWindow()` 检查失败的分支，在 `CreateForWindow()` 之前就返回了。

## 五、学习检验

1. 直播窗口从 A 切到 B 时，还有第三个活跃图层一直使用这个窗口源。采集会话会重启吗？
2. 假设排查时遇到两组异常输出。一次是 `startResult=0 invalidWindow=0`，另一次是等待结束后看到 `callback=1 gotFrame=0`。分别应该先检查哪里？
3. A 首次启动采集失败，活跃计数仍为 1。假设只有 A、B 使用该源，从 A 切到 B 时，哪种切换顺序会触发重试？

**参考答案**

1. 不会。第三个图层一直在使用这个源，先停用 A，再激活 B，计数按 2 → 1 → 2 变化，没有归零。
2. 第一次没有进入失效句柄分支，先查启动错误日志。例如设备为空时，`start()` 会提前返回。第二次已进入回调，但等待期间始终没有取得非空帧。检查 `TryGetNextFrame()` 是否一直返回空帧或抛出异常。
3. 直播窗口先停用 A，计数归零。激活 B 时，计数从 0 变成 1，再次调用 `start()`。编辑窗口先激活 B，计数从 1 变成 2，跳过了重试。

## 选读　离线实验脚本

在 **CourseStudio 仓库根目录** 打开 x64 开发者 PowerShell，复制整个代码块运行。需要支持 [CreateForWindow()](https://learn.microsoft.com/zh-cn/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow) 的 Windows 10 1903 或更高版本、Windows SDK、D3D11 硬件设备、CMake 3.25 或更高版本、Ninja 和 Qt 6 MSVC x64 的 Core、Gui、Concurrent 调试库。脚本优先使用 `$qt`，其次读取 `QTDIR`，都未设置时会提示输入 Qt 套件根目录。

脚本在系统临时目录创建独立工程，只在 `WGCCapture.cpp` 的临时副本中添加计数和线程记录。请在可交互的 Windows 桌面运行。前两组会分别短暂显示一个测试窗口，第三组在启动采集前就销毁了窗口。

```powershell
if (-not (Test-Path -LiteralPath 'Core/WGCCapture.cpp')) { throw '请先进入 CourseStudio 仓库根目录' }
foreach ($cmd in 'cl.exe', 'cmake.exe', 'ninja.exe') {
    if (-not (Get-Command $cmd -ErrorAction SilentlyContinue)) { throw "找不到 $cmd" }
}
if (-not $qt) { $qt = $env:QTDIR }
if (-not $qt) { $qt = Read-Host '输入 Qt 6 的 MSVC x64 套件根目录' }
if (-not (Test-Path -LiteralPath "$qt/lib/cmake/Qt6/Qt6Config.cmake")) { throw '请核对 Qt 套件路径' }

$root = (Get-Location).Path.Replace('\','/')
$lab = Join-Path $env:TEMP ("CourseStudio-13-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null

# 在临时副本中记录调用结果，不改仓库源码。
$code = Get-Content -LiteralPath 'Core/WGCCapture.cpp' -Raw -Encoding UTF8
$read = 'auto frame = sender.TryGetNextFrame();'
$invalid = 'LOG_WARN("WGC Start Failed: Invalid Window Handle (Target window closed?)");'
$hooks = @{
    'm_session.StartCapture();' = 'm_session.StartCapture(); ++labStarts;'
    'm_session.Close();'        = 'm_session.Close(); ++labSessions;'
    'm_framePool.Close();'      = 'm_framePool.Close(); ++labPools;'
    $read = "labThread = GetCurrentThreadId(); $read if (frame) labFrame = true;"
    $invalid = "++labInvalid; $invalid"
}
foreach ($line in $hooks.Keys) {
    if (-not $code.Contains($line)) { throw "请核对 WGCCapture.cpp 中的 $line" }
    $code = $code.Replace($line, $hooks[$line])
}
$code | Set-Content -LiteralPath "$lab/observed.inc" -Encoding UTF8

@'
cmake_minimum_required(VERSION 3.25)
project(Session LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Concurrent)
add_executable(session main.cpp "${R}/Core/VideoUtils.cpp"
    "${R}/Core/DX11Context.cpp" "${R}/UI/Utils/AppConfig.cpp")
foreach(dir IN ITEMS Core Model Record UI/Utils)
    target_include_directories(session PRIVATE "${R}/${dir}")
endforeach()
target_compile_options(session PRIVATE /utf-8 /permissive- /Zc:__cplusplus)
target_compile_definitions(session PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(session PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent
    windowsapp d3d11 dxgi d3dcompiler user32)
'@ | Set-Content -LiteralPath "$lab/CMakeLists.txt" -Encoding UTF8

@'
#include "WGCCapture.h"
#include <QCoreApplication>
#include <cstdio>
#include <string>

int labStarts = 0, labSessions = 0, labPools = 0, labInvalid = 0;
std::atomic<DWORD> labThread{0};
std::atomic<bool> labFrame{false};
#include "observed.inc"

int check(const std::string& mode)
{
    if (!WGC::GraphicsCaptureSession::IsSupported()) return 1;
    ComPtr<ID3D11Device> device;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
        device.GetAddressOf(), nullptr, nullptr);
    if (FAILED(hr)) return 2;

    HWND window = CreateWindowExW(0, L"STATIC", L"CourseStudio 13",
        WS_POPUP | WS_BORDER | SS_CENTER | SS_CENTERIMAGE, 60, 60, 320, 180,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return 3;
    WGCCapture source;
    source.setTargetWindow(window, device.Get());
    if (mode == "closed") {
        // 绑定时窗口有效，启动时句柄已失效。其他原因的启动失败不能通过检查。
        if (!DestroyWindow(window) || IsWindow(window)) return 8;
        bool started = source.start();
        std::printf("closed startResult=%d invalidWindow=%d starts=%d\n",
                    started, labInvalid, labStarts);
        return !started && labInvalid == 1 && labStarts == 0 ? 0 : 9;
    }

    ShowWindow(window, SW_SHOWNOACTIVATE);
    UpdateWindow(window);
    auto state = [&](const char* who, int starts, int closed) {
        std::printf("%-6s %-4s starts=%d sessionClosed=%d poolClosed=%d\n",
                    mode.c_str(), who, labStarts, labSessions, labPools);
        return labStarts == starts && labSessions == closed && labPools == closed;
    };

    source.retain();                         // 激活 A，等待本组的首个非空帧
    if (!state("A", 1, 0)) return 4;
    ULONGLONG deadline = GetTickCount64() + 5000;
    while (!labFrame && GetTickCount64() < deadline) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(10);
    }
    bool got = labFrame.load();
    DWORD id = labThread.load();
    bool other = id && id != GetCurrentThreadId();
    std::printf("%-6s A    callback=%d otherThread=%d gotFrame=%d\n",
                mode.c_str(), id != 0, other, got);
    if (!other || !got) return 5;

    if (mode == "editor") {
        source.retain();                     // 先激活 B
        if (!state("A+B", 1, 0)) return 6;
        source.release();                    // 再停用 A
        if (!state("B", 1, 0)) return 6;
    } else if (mode == "live") {
        source.release();                    // 先停用 A
        if (!state("gap", 1, 1)) return 6;
        source.retain();                     // 再激活 B
        if (!state("B", 2, 1)) return 6;
    } else return 10;
    source.release();                        // 最后停用 B
    int total = mode == "editor" ? 1 : 2;
    if (!state("none", total, total)) return 7;
    DestroyWindow(window);
    return 0;
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 2) return 10;
    winrt::init_apartment();
    int result = check(argv[1]);
    winrt::uninit_apartment();
    return result;
}
'@ | Set-Content -LiteralPath "$lab/main.cpp" -Encoding UTF8

$oldPath = $env:Path
Push-Location -LiteralPath $lab
try {
    $env:Path = "$qt/bin;$oldPath"
    cmake -S . -B build -G Ninja "-DR=$root" "-DCMAKE_PREFIX_PATH=$qt" -DCMAKE_BUILD_TYPE=Debug
    if ($LASTEXITCODE) { throw '配置失败，请核对编译器和 Qt 路径' }
    cmake --build build --parallel 4
    if ($LASTEXITCODE) { throw '编译失败，请检查上方错误' }
    # 每组用独立进程，计数均从零开始。
    foreach ($mode in 'editor', 'live', 'closed') {
        & "$lab/build/session.exe" $mode
        if ($LASTEXITCODE) { throw "$mode 实验未通过，退出码 $LASTEXITCODE" }
    }
    'All checks passed'
    "实验目录 $lab"
} finally {
    Pop-Location
    $env:Path = $oldPath
}
```

### 运行结果与预期不符时

| 现象 | 先检查什么 |
| --- | --- |
| 返回 1、2 或 3 | 依次对应系统不支持 WGC、D3D11 硬件设备创建失败、测试窗口创建失败 |
| 返回 4 | 激活 A 后的计数不符。先查第一条 WGC 启动错误或异常日志 |
| 返回 5 | `callback=0` 时先确认桌面可用、窗口未关闭。若 `callback=1`，再检查 `otherThread` 和 `gotFrame` |
| 返回 6 | 切换时的计数不符。检查 `editor` 是否先激活 B，`live` 是否先停用 A，重启时是否报错 |
| 返回 7 | 停用 B 后，`sessionClosed` 和 `poolClosed` 都应等于 `starts` |
| 返回 8 | 检查测试窗口是否已销毁、句柄是否已失效 |
| 返回 9 | 核对 `closed` 组的三个值。如果 `invalidWindow=0`，即使启动失败，也要查日志确认真正的失败原因 |
| 返回 10 | 单独运行 `session.exe` 时，要传入一个参数，取值为 `editor`、`live` 或 `closed` |
