# 单元 15　WinRT 摄像头采集

**专题四　画面合成与采集**　·　**P1 重点掌握**　·　**首轮建议 2～3 小时**

## 一、要解决什么问题

在场景编辑器里添加摄像头，日志已经显示 `Camera Started Successfully (Strategy 0)`，预览区却还没有画面。

**这条日志能证明程序拿到了第一帧吗？如果只能设一个断点，应该停在哪里？**

这一讲跟踪一帧画面怎样从摄像头读取器传到合成器。即使没有摄像头，也能用文末的四轮实验观察取到帧后，程序还要做什么才能得到纹理视图。

## 二、核心知识

### 1. 启动成功和取帧成功有什么区别？

在 ECloudAssistant 中，`AVDEMuxer::Open()` 创建读包线程后就返回 `true`。读包线程还要调用 `FetchStreamInfo()` 查询流信息。CourseStudio 的 `CameraCapture::start()` 也把设备初始化交给工作线程。

在 ENET 的 `TcpConnection::HandleRead()` 中，收到可读通知后还要检查 `Read()` 的返回值。摄像头也一样。即使收到了 `FrameArrived` 通知，回调中的 [TryAcquireLatestFrame()](https://learn.microsoft.com/zh-cn/uwp/api/windows.media.capture.frames.mediaframereader.tryacquirelatestframe?view=winrt-26100) 仍可能返回空。

**本讲的“首帧”指这次启动后，回调第一次取得的非空帧引用。** 如果摄像头已经产生了多帧，读取器可能直接返回其中最新的一帧。

### 2. 怎样判断采集进度？

以新建的摄像头源首次启动为例。

| 检查项 | 判断依据 | 能确认什么 |
| --- | --- | --- |
| 1. 创建线程 | `start()` 返回 `true` | 工作线程已创建，设备初始化可能还在进行 |
| 2. 启动读取器 | `StartAsync().get()` 返回 `Success` | 读取器已启动 |
| 3. 取得首帧 | `TryAcquireLatestFrame()` 首次返回非空值 | 回调已取得帧引用 |
| 4. 保存数据 | 本次回调执行了 `m_hasNewFrame = true` | 已保存像素或纹理引用 |
| 5. 取得视图 | `getTexture()` 返回非空的着色器资源视图（SRV） | 有视图可用，可能沿用了旧视图 |

**开头的日志只能确认读取器已启动。** 要判断是否取得首帧，看第 3 项。要判断预览是否刷新，还要检查合成后的画面是否送到了界面。

## 三、项目源码分析

### 1. 从选择设备到读取器启动

[CameraCapture.cpp](../../Core/CameraCapture.cpp) 的 `getCameras()` 返回设备名称和 ID。界面显示名称，[SourceFactory.h](../../Model/SourceFactory.h) 创建摄像头源时则通过 `configure()` 保存设备 ID 和 D3D11 设备。

和单元 13 一样，[ISource.h](../../Model/ISource.h) 的 `retain()` 只在活跃计数从 0 变成 1 时调用 `start()`。首次启动时，设备 ID 为空或缺少 D3D11 设备就会返回 `false`。检查通过后，`start()` 将 `m_running` 设为真，创建工作线程并返回 `true`。

对照 [CameraCapture.h](../../Core/CameraCapture.h) 看工作线程的任务。它通过 `MediaCapture` 初始化摄像头，选出一个帧源（`MediaFrameSource`），再为它创建读取器（`MediaFrameReader`）。

```text
workerThreadFunc() 初始化 WinRT
    ↓
InitializeAsync(settings).get() 初始化采集设备
    ↓
FrameSources() 选择帧源
    ├─ 列表为空 → 抛出 No FrameSource found，本次尝试失败
    └─ 列表非空 → 优先选彩色帧源（Color），没有则选第一个
          ↓
       CreateFrameReaderAsync(bestSource).get() 创建读取器
          ↓
       注册 FrameArrived 回调 → StartAsync().get()
```

工作线程最多尝试三种启动策略。日志中的编号从 0 开始。

| 日志编号 | 设备访问方式 | 采集格式 |
| --- | --- | --- |
| `Strategy 0` | 共享只读 | 查询支持的格式，选中目标格式后才会设置 |
| `Strategy 1` | 共享只读 | 跳过格式设置 |
| `Strategy 2` | 独占控制 | 跳过格式设置 |

第一种策略的注释提到了 NV12 和 1920 × 1080，但 `targetFormat` 始终为空，所以前两种策略都跳过了 `SetFormatAsync()`。实际分辨率要看位图或纹理的尺寸。

调用 [StartAsync()](https://learn.microsoft.com/en-us/uwp/api/windows.media.capture.frames.mediaframereader.startasync?view=winrt-26100) 后，工作线程用 `.get()` 等待启动结果。找到下面的 `break`，就能看出何时停止尝试。

```cpp
auto status = m_frameReader.StartAsync().get();

if (status == MediaFrameReaderStartStatus::Success)
{
    LOG_INFO("Camera Started Successfully (Strategy " << (int)strategy << ")");
    success = true;
    break;  // 成功！跳出循环
}
```

启动成功后，工作线程退出循环，在 `m_cvStop` 上等待停止请求。若本轮失败，工作线程会清理资源。只要还有下一种策略且未收到停止请求，就继续尝试。

**不要用 `m_running` 判断读取器是否启动成功。** 即使三次尝试都失败，工作线程退出时也没有主动清除这个标志。此时再次调用 `start()`，它会直接返回 `true`。

### 2. 哪一行能确认已经取到首帧？

回到 `CameraCapture.cpp`，找到 `onFrameArrived()`。

```cpp
auto frame = sender.TryAcquireLatestFrame();
if (!frame)
    return;

bool cvEnabled = m_enableCvEffect.load();
auto surface = frame.VideoMediaFrame().Direct3DSurface();
```

**在添加摄像头前，把断点设在 `bool cvEnabled = m_enableCvEffect.load()`。** 新建的摄像头源首次停在这里，就说明取到了首帧。空帧会让本次回调提前返回，不影响下次取帧。

程序先注册回调，再调用 `StartAsync()`。启动日志和回调断点谁先出现，都不影响上面的判断。

### 3. 取到帧后，程序怎样保存画面数据？

单元 14 的窗口源在回调中选择 SRV。摄像头源先保存数据，等 `getTexture()` 被调用时再准备视图。

| 路径 | 满足什么条件 | 回调保存什么 |
| --- | --- | --- |
| 直接使用 GPU 纹理 | `cvEnabled` 为假，有 `surface`，且 `GetInterface()` 成功取得非空纹理 | 将纹理引用保存到 `m_gpuTexture` |
| 通过 CPU 处理像素 | 未直接保存 GPU 纹理，成功取得位图并访问其缓冲区 | 将像素逐行复制到 `m_pixelBuffer` |

构造函数调用了 `setCvEffectEnabled(true)`，所以默认走 CPU 路径。[CameraSettingsDialog.cpp](../../VFX/CameraSettingsDialog.cpp) 通过 `setEffectEnabled()` 控制单个特效。关闭界面滤镜不会关闭采集器的 OpenCV 总开关。

CPU 路径先取 `SoftwareBitmap()`。如果没有位图但有图面，就调用 `CreateCopyFromSurfaceAsync(surface).get()` 复制一份。仍然没有位图时，回调提前返回。**此时已经取到了帧引用，却没有保存这帧的像素。**

两条路径保存数据后都会把两个标志设为真。`m_isDirty` 提醒 `getTexture()` 更新纹理或视图，`m_hasNewFrame` 告诉合成器有新数据。

## 四、实践验证

### 1. 没有摄像头，怎样验证取帧后的处理逻辑？

文末脚本用 `InputFrame` 模拟 `TryAcquireLatestFrame()` 的返回值，连续四次调用同一个摄像头源的 `onFrameArrived()`。实验保留了项目的空帧判断、位图处理和视图创建逻辑，跳过了摄像头初始化、读取器启动和预览绘制。

先根据输入做个判断。**哪一轮首次取到非空帧？哪一轮首次拿到视图？**

1. 传入空帧（`empty`）。
2. 构造一个既没有图面也没有位图的非空帧（`no-data`）。
3. 提供一张 2 × 2 的 BGRA 位图（`bitmap`）。
4. 调用 `markFrameProcessed()` 清除新帧标志，再传入空帧（`empty`）。

`got` 表示本轮是否通过空帧检查，`bytes` 和 `flag` 分别是回调结束时的缓冲区字节数和新帧标志。脚本每轮都调用 `getTexture()`，返回的视图非空时 `srv` 为 1。

以下是本机输出，已省略编译和项目日志。

```text
empty    got=0 bytes=0 flag=0 srv=0
no-data  got=1 bytes=0 flag=0 srv=0
bitmap   got=1 bytes=16 flag=1 srv=1
empty    got=0 bytes=16 flag=0 srv=1
All checks passed
```

**第 2 轮首次取得非空帧引用，第 3 轮才成功保存像素并创建纹理视图。** 第 2 轮没有可用的位图，回调在第二个 `if (!bitmap)` 处返回。第 3 轮的 4 个像素各占 4 字节，合计 16 字节。

第 1 轮和第 4 轮都没有取到帧，为什么只有第 4 轮的 `srv` 是 1？看 `getTexture()` 里 CPU 路径的第一条判断。

```cpp
if (!m_isDirty && m_cpuSrv)
    return m_cpuSrv;
```

第 3 轮的 `getTexture()` 创建视图后清除了 `m_isDirty`。第 4 轮的空帧没有改写像素，`getTexture()` 直接返回原来的 `m_cpuSrv`。脚本也核对了两轮的视图指针，二者相同。

**第 4 轮的 `flag` 为什么变成了 0？** 对照实验保留前三轮，只在第 4 轮前跳过 `markFrameProcessed()`，并把该轮的预期标志改为 1。

| 第 4 轮传入空帧前的操作 | `got` | `bytes` | `flag` | `srv` |
| --- | :---: | ---: | :---: | :---: |
| 调用 `markFrameProcessed()`（原脚本） | 0 | 16 | 0 | 1 |
| 跳过这次调用（对照实验） | 0 | 16 | 1 | 1 |

和单元 14 一样，**空帧不会主动清除新帧标志。** 两次都能取到旧视图，所以仅凭 `srv=1` 也无法判断本轮有没有新画面。

### 2. 有摄像头，怎样定位预览没有画面的原因？

在 Debug 版本中设好断点。进入场景编辑器，选中场景，点击右侧的“摄像头”，选择设备并点击“添加”。

**先确认是否复用了已有的源。** 按设备 ID 查找 [SharedSourceManager.h](../../Model/SharedSourceManager.h) 的调试输出。

- `Creating New Source` 表示准备创建新实例。验证首帧时优先选这种情况。
- `Hit Cache for` 表示复用已有实例。在 `retain()` 中查看 `m_activeRefCount` 增加前的值。原值为 0 时会再次调用 `start()`，大于 0 时会跳过启动。即使调用过 `stop()`，旧像素和视图也可能还在。

前三项在 `CameraCapture.cpp` 中检查，最后一项在 [SceneCompositor.cpp](../../Core/SceneCompositor.cpp) 的 `syncRenderNodes()` 中检查。

| 要确认的问题 | 在哪里停下 | 怎样判断 |
| --- | --- | --- |
| 读取器启动了吗？ | `if (status == MediaFrameReaderStartStatus::Success)` | 检查 `status`。若未命中，先看是否创建了工作线程，再查初始化或启动时的异常 |
| 回调取到帧了吗？ | `if (!frame)` | 检查 `frame`。只想捕捉非空帧时，停在 `bool cvEnabled = ...` |
| 保存数据了吗？ | 在 CPU 和 GPU 分支分别找到 `m_hasNewFrame = true` | CPU 分支看 `m_pixelBuffer.size()`，GPU 分支看 `m_gpuTexture`。单步执行赋值后再看标志 |
| 合成器拿到视图了吗？ | `if (isDynamicSource && source->hasNewFrame())` | 确认 `source` 是目标摄像头。条件成立后，执行到 `if (h)` 时检查 `h` 是否非空 |

**取到帧，却没有保存数据。** 在默认的 CPU 路径上先查 `bitmap` 是否为空、`GetBuffer()` 是否成功。回调末尾的 `catch (...)` 没有记录异常，必要时可让调试器在抛出 C++ 异常时中断。

**合成器是否请求了视图？** 新帧标志为假时，合成器会跳过 `getTextureHandle()`，因此不会停在 `if (h)`。如果停在这里且 `h` 为空，说明已经请求过视图，但没拿到。若 `h` 非空而预览未刷新，接着检查纹理池更新和单元 12 讲过的 `downloadPreview()`。

## 五、学习检验

1. 日志里只有 `Worker Thread Started`，还没看到 `Camera Started Successfully`。能确认什么？下一步查哪里？
2. 已经命中 `bool cvEnabled = ...`，但 `hasNewFrame()` 仍为假。这两件事矛盾吗？
3. 关闭界面滤镜后，调试器显示 `surface` 非空。还要满足什么条件，回调才会直接保存 GPU 纹理引用？

**参考答案**

1. 工作线程已完成 WinRT 初始化。先查 `InitializeAsync()`、帧源选择和读取器创建，再看 `StartAsync().get()` 的结果。`Start failed status` 表示读取器返回了失败状态，`Strategy WinRT Error` 或 `Strategy Std Error` 表示本次尝试抛出了异常。还要看后续策略是否成功。
2. 不矛盾。断点命中时刚通过空帧检查，还没有保存本帧数据。即使继续执行，也可能像实验第 2 轮那样，因缺少位图和图面而提前返回。
3. 采集器的 `m_enableCvEffect` 必须为假，`GetInterface()` 还要成功取得非空纹理。界面滤镜的开关只控制对应的特效。

## 选读　离线实验脚本

在 **CourseStudio 仓库根目录** 打开 x64 开发者 PowerShell，复制整个代码块运行。沿用单元 00 的 MSVC、Windows SDK、CMake、Ninja、Qt 6 和 OpenCV 调试环境。脚本优先使用已有的 `$qt`、`$opencv`，其次读取 `CMakeUserPresets.json` 中的 `local-dependencies` 预设，缺少路径时会提示输入。

脚本只修改系统临时目录里的源码副本。它使用 D3D11 软件设备（WARP）和 WinRT 的 `SoftwareBitmap`，不打开摄像头，不需要登录、加载人脸模型或启动直播。

```powershell
if (-not (Test-Path -LiteralPath 'Core/CameraCapture.cpp')) { throw '请先进入 CourseStudio 仓库根目录' }
foreach ($cmd in 'cl.exe', 'cmake.exe', 'ninja.exe') {
    if (-not (Get-Command $cmd -ErrorAction SilentlyContinue)) { throw "找不到 $cmd" }
}
if (Test-Path -LiteralPath 'CMakeUserPresets.json') {
    $presets = Get-Content -LiteralPath 'CMakeUserPresets.json' -Raw -Encoding UTF8 | ConvertFrom-Json
    $deps = ($presets.configurePresets | Where-Object name -eq 'local-dependencies').cacheVariables
    if (-not $qt) { $qt = $deps.CMAKE_PREFIX_PATH }
    if (-not $opencv) { $opencv = $deps.OpenCV_DIR }
}
if (-not $qt) { $qt = Read-Host 'Qt 6 的 MSVC x64 套件根目录' }
if (-not $opencv) { $opencv = Read-Host '包含 OpenCVConfig.cmake 的目录' }

$root = (Get-Location).Path.Replace('\','/')
$lab = Join-Path $env:TEMP ("CourseStudio-15-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null

# 只改临时副本。替换取帧结果，在通过空帧检查后记录一次命中。
$head = Get-Content -LiteralPath 'Core/CameraCapture.h' -Raw -Encoding UTF8
$code = Get-Content -LiteralPath 'Core/CameraCapture.cpp' -Raw -Encoding UTF8
$key = 'bool start() override;'
$read = 'auto frame = sender.TryAcquireLatestFrame();'
$mark = 'bool cvEnabled = m_enableCvEffect.load();'
if (-not ($head.Contains($key) -and $code.Contains($read) -and $code.Contains($mark))) {
    throw '请核对 CameraCapture.h 和 CameraCapture.cpp 中的对应语句'
}
$head.Replace($key, "friend int check(); $key") | Set-Content "$lab/CameraCapture.h" -Encoding UTF8
$code.Replace($read, 'auto frame = inputFrame;').Replace($mark, "gotFrame = true; $mark") |
    Set-Content "$lab/observed.inc" -Encoding UTF8

@'
cmake_minimum_required(VERSION 3.25)
project(CameraLab LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Concurrent)
find_package(OpenCV REQUIRED)
add_executable(camera main.cpp "${R}/Core/DX11Context.cpp" "${R}/UI/Utils/AppConfig.cpp"
    "${R}/VFX/VideoEffectSystem.cpp" "${R}/VFX/FaceTracker.cpp" "${R}/VFX/ConcreteEffects.cpp"
    "${R}/VFX/AdvancedEffects.cpp" "${R}/VFX/StickerEffect.cpp")
foreach(dir IN ITEMS Core Model Record UI/Utils VFX)
    target_include_directories(camera PRIVATE "${R}/${dir}")
endforeach()
target_include_directories(camera PRIVATE ${OpenCV_INCLUDE_DIRS})
target_compile_options(camera PRIVATE /utf-8 /permissive- /Zc:__cplusplus)
target_link_libraries(camera PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent ${OpenCV_LIBS}
    windowsapp d3d11 dxgi d3dcompiler user32)
add_custom_command(TARGET camera POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_RUNTIME_DLLS:camera>" "$<TARGET_FILE_DIR:camera>" COMMAND_EXPAND_LISTS)
'@ | Set-Content "$lab/CMakeLists.txt" -Encoding UTF8

@'
#include "CameraCapture.h"
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <QCoreApplication>
#include <cstdio>

using Bitmap = winrt::Windows::Graphics::Imaging::SoftwareBitmap;
struct InputFrame {
    bool valid = false;
    Bitmap bitmap{nullptr};
    explicit operator bool() const { return valid; }
    auto const& VideoMediaFrame() const { return *this; }
    auto Direct3DSurface() const {
        return winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface{nullptr};
    }
    auto SoftwareBitmap() const { return bitmap; }
} inputFrame;
bool gotFrame;
#include "observed.inc"

int check()
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            &device, nullptr, &ctx))) return 1;

    CameraCapture cam;
    cam.configure(QStringLiteral("lab"), device.Get());
    auto run = [&](const char* name, bool valid, Bitmap bitmap, int bytes, bool fresh, bool view) {
        inputFrame = {valid, bitmap};
        gotFrame = false;
        cam.onFrameArrived(nullptr, nullptr);
        int count = int(cam.m_pixelBuffer.size());
        bool flag = cam.hasNewFrame();
        auto srv = cam.getTexture(ctx.Get());
        std::printf("%-8s got=%d bytes=%d flag=%d srv=%d\n", name, gotFrame, count, flag, !!srv);
        return gotFrame == valid && count == bytes && flag == fresh && !!srv == view;
    };
    if (!run("empty", false, nullptr, 0, false, false)) return 2;
    if (!run("no-data", true, nullptr, 0, false, false)) return 3;
    Bitmap pixels(BitmapPixelFormat::Bgra8, 2, 2, BitmapAlphaMode::Ignore);
    if (!run("bitmap", true, pixels, 16, true, true)) return 4;
    auto saved = cam.m_cpuSrv;
    cam.markFrameProcessed();
    if (!run("empty", false, nullptr, 16, false, true)) return 5;
    if (!saved || saved.Get() != cam.m_cpuSrv.Get()) return 6;
    std::puts("All checks passed");
    return 0;
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    winrt::init_apartment();
    int result = check();
    inputFrame.bitmap = nullptr;
    winrt::uninit_apartment();
    return result;
}
'@ | Set-Content "$lab/main.cpp" -Encoding UTF8

Push-Location -LiteralPath $lab
try {
    cmake -S . -B build -G Ninja "-DR=$root" "-DCMAKE_PREFIX_PATH=$qt" "-DOpenCV_DIR=$opencv" -DCMAKE_BUILD_TYPE=Debug
    if ($LASTEXITCODE) { throw '配置失败，请检查 Qt 和 OpenCV 路径' }
    cmake --build build --parallel 4
    if ($LASTEXITCODE) { throw '编译失败，请查看上方错误' }
    & "$lab/build/camera.exe"
    if ($LASTEXITCODE) { throw "实验未通过，退出码 $LASTEXITCODE" }
} finally {
    Pop-Location
}
```

**如果程序运行后没有输出 `All checks passed`**，先看程序返回的退出码。1 表示创建 D3D11 软件设备失败，2～5 分别对应第 1～4 轮的输出不符合预期，6 表示第 3 轮和第 4 轮缓存的视图没有通过指针核对。
