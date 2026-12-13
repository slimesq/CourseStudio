# 单元 18　OpenCV 图像处理基础

**专题五　OpenCV 与 CUDA**　·　**P2 按需深入**　·　**首轮建议 1.5～2.5 小时**

## 一、要解决什么问题

单元 16 讲到摄像头回调把位图逐行复制到 `m_pixelBuffer`。这次往前看一步，弄清 OpenCV 在哪里修改像素，以及回调最终复制了哪幅画面。

沿用 2 × 2 的 BGRA 小图，把左下角像素设为 `(240, 10, 5, 200)`。只启用一个特效，让蓝、绿、红三个分量各加 20。Alpha 特意设为 200，便于观察它是否会变化。

1. **特效刚把红色分量从 5 改成 25，位图里能立即读到 25 吗？**
2. **对同一份输入，启用特效但把亮度增量设为 0，结果和关闭特效一样吗？**

## 二、核心知识

### 1. 创建 `cv::Mat` 时，像素放在哪里？

在 ENET 中，`BufferReader::Peek()` 返回内部缓冲区的可读起点，`ReadAll()` 则把字节复制到调用方的字符串。读 OpenCV 代码时，也要先分清哪些对象共享像素，哪些对象保存了副本。

用 28 字节的数组 `raw` 模拟位图。首个像素前留出 4 字节，接下来两行各有 8 字节有效像素和 4 字节填充。前面预留的字节和行尾填充都设为 99。

```cpp
cv::Mat view(2, 2, CV_8UC4, raw.data() + 4, 12);
```

[cv::Mat](https://docs.opencv.org/4.x/d3/d63/classcv_1_1Mat.html) 用矩阵头记录图像的尺寸、类型、数据地址和行距。这里的 `view` 直接借用 `raw` 的内存，没有复制像素。只要还通过 `view` 访问图像，就要保证这块内存有效。

| 参数 | 本例中的含义 |
| --- | --- |
| 前两个 `2` | 先写行数（高），再写列数（宽） |
| `CV_8UC4` | 每个分量是 8 位无符号整数，每个像素有 4 个通道。BGRA 的排列由输入格式决定 |
| `raw.data() + 4` | 第一个像素的地址，已经跳过前面的 4 字节 |
| `12` | 行距 `step`，相邻两行的起点相差 12 字节 |

### 2. 修改局部区域，原图会跟着变吗？

OpenCV 把选中的图像区域称为感兴趣区域（ROI）。`cv::Rect(x, y, width, height)` 用左上角坐标和宽高指定区域，`at()` 则按行、列访问像素。

```cpp
cv::Mat roi = view(cv::Rect(0, 1, 1, 1));
cv::Mat copy = roi.clone();
roi.at<cv::Vec4b>(0, 0)[2] = 77;
```

行列从 0 开始计数。左下角像素在原图中位于第 1 行、第 0 列，在选区中就是第一个像素。因此，`view.at<cv::Vec4b>(1, 0)` 和 `roi.at<cv::Vec4b>(0, 0)` 访问的是同一个像素。`cv::Vec4b` 表示它的四个字节，`[2]` 取红色分量，偏移是 `4 + 12 + 2 = 18`。

**选区与原图共享像素，`clone()` 则复制像素。** 通过 `roi` 修改后，`raw[18]` 变成 77。修改前创建的 `copy` 仍保留 5。后面的特效实验会在每组开始前恢复原始数据，让 R 回到 5。

## 三、项目源码分析

### 1. 摄像头回调把哪段内存交给 OpenCV？

在 [CameraCapture.cpp](../../Core/CameraCapture.cpp) 的 `onFrameArrived()` 中找到 `bitmap.LockBuffer()`。回调在 CPU 路径中以读写方式锁定当前的 `SoftwareBitmap`。取得数据地址后，如果 OpenCV 总开关已开启且特效管理器可用，回调就把首个像素的地址传给管理器。

```cpp
m_effectManager->processPipeline(data + plane.StartIndex, w, h, plane.Stride);
```

进入 `processPipeline()` 后，参数 `data` 已经对应 `raw.data() + 4`，无需再加一次 `StartIndex`。对这段内存的读写要在位图解锁前完成。若要保留独立副本，可以在解锁前调用 `clone()`。

在单元 16 的 CPU 组实验中，回调先从 GPU 图面复制出位图。对这份位图的修改不会写回原来的 GPU 纹理。

### 2. 特效修改的是哪张图？

回忆 ECloudAssistant 的视频编码流程。`av_image_fill_arrays()` 先描述数据地址和行距，`av_image_copy()` 把像素复制到输入帧，`sws_scale()` 再转换格式。CourseStudio 的回调会先让特效管理器处理位图，等结果写回后再逐行复制。

在 [VideoEffectSystem.cpp](../../VFX/VideoEffectSystem.cpp) 的 `EffectManager::processPipeline()` 中找到 `hasActiveEffect`。每个注册的特效对应一个节点。没有节点启用时，管理器直接返回。下面摘出只启用对比度特效时的四个关键操作。

```cpp
cv::Mat matBGRA(height, width, CV_8UC4, data, stride);
cv::cvtColor(matBGRA, m_matBGR, cv::COLOR_BGRA2BGR);
node.effect->process(m_matBGR);
cv::cvtColor(m_matBGR, matBGRA, cv::COLOR_BGR2BGRA);
```

`matBGRA` 直接访问锁定的位图。第一次 `cvtColor()` 去掉 Alpha，把蓝、绿、红三个分量写到独立的工作图 `m_matBGR`。这张图的类型是 `CV_8UC3`，每个像素占 3 字节。多个节点启用时，管理器按 `order` 从小到大依次把工作图交给它们。

在 [ConcreteEffects.cpp](../../VFX/ConcreteEffects.cpp) 的 `ContrastEffect::process()` 中，参数 `img` 引用的就是这张 BGR 工作图。

```cpp
img.convertTo(img, -1, m_contrast, m_brightness);
```

`convertTo()` 将每个分量乘以对比度系数，再加上亮度增量。`-1` 表示保持原来的数据类型。本例系数为 1，增量为 20。每个分量用 8 位无符号整数表示，超过 255 的值按 255 保存。

```text
B    240 + 20 = 260 → 255
G     10 + 20 =  30
R      5 + 20 =  25
```

**特效返回时，工作图里的 R 已经是 25，位图里的 R 仍是 5。** 即使特效只修改局部区域，结果也先留在工作图中。例如 [AdvancedEffects.cpp](../../VFX/AdvancedEffects.cpp) 的 `warpLocal()` 用 `roiDst.copyTo(img(roiRect))` 更新的就是 BGR 工作图中的选区。

### 3. 位图和 `m_pixelBuffer` 何时更新？

管理器最后调用 [cvtColor()](https://docs.opencv.org/4.x/d8/d01/group__imgproc__color__conversions.html)，把整张工作图转回 BGRA。输出尺寸和类型与 `matBGRA` 匹配，OpenCV 复用它指向的位图内存。随后 `processPipeline()` 返回，回调将每行的 `w * 4` 个有效字节复制到 `m_pixelBuffer`。

下表跟踪同一帧左下角像素的红色分量。

| 已完成的操作 | BGR 工作图 | 位图 `raw[18]` | `m_pixelBuffer[10]` |
| --- | ---: | ---: | --- |
| 特效提亮工作图 | 25 | 5 | 尚未复制本帧 |
| 管理器把整幅画面写回位图 | 25 | 25 | 尚未复制本帧 |
| 回调逐行复制有效像素 | 25 | 25 | 25 |

从 `matBGRA.data` 开始算，R 在偏移 `12 + 2 = 14` 处，加上开头的 4 字节就是 `raw[18]`。复制后每行只剩 8 字节，R 的偏移变成 `8 + 2 = 10`。

### 4. 亮度增量为 0，为什么 Alpha 还会变？

关键在于哪一个函数提前返回。假设只注册了一个对比度节点，对比度系数为 1。

- **关闭节点。** `processPipeline()` 发现没有启用的特效，在第一次颜色转换前就返回。位图保留原来的 Alpha 值 200。
- **启用节点，亮度增量设为 0。** `ContrastEffect::process()` 直接返回，但管理器仍要把工作图转回 BGRA。BGR 中已经没有原来的 Alpha，转回 8 位 BGRA 时，OpenCV 为每个像素补上 **255**。

## 四、实践验证

### 1. 用同一份输入比较三组结果

文末脚本直接调用项目的 `EffectManager` 和 `ContrastEffect`。数组 `raw` 模拟锁定的位图，`packed` 模拟回调逐行复制得到的 `m_pixelBuffer`。无需摄像头、图片文件或人脸模型。

先看选区实验，再比较三组特效输出。`during` 表示特效处理完工作图、管理器尚未写回的时刻。`after` 表示 `processPipeline()` 已返回。`calls` 是特效函数的调用次数。

```text
roi rawR=77 cloneR=5 neighborR=30
off after calls=0 BGRA=(240,10,5,200)
zero during BGR=(240,10,5) rawR=5
zero after calls=1 BGRA=(240,10,5,255)
plus20 during BGR=(255,30,25) rawR=5
plus20 after calls=1 BGRA=(255,30,25,255)
packedR=25 padding=99
All checks passed
```

- `roi` 一行中，左下角的 R 变成 77，副本仍是 5，右侧相邻像素的 R 仍是 30。
- 比较 `off` 和 `zero`。两组的 BGR 相同，特效调用次数分别是 0 和 1，输出的 Alpha 分别是 200 和 255。
- 看 `plus20` 的两行输出。`during` 一行中，BGR 的第三个分量已经是 25，`rawR` 仍是 5。到 `after` 才能在位图里读到 25。最后，`packed[10]` 也是 25，行尾填充仍是 99。

### 2. 在主程序里验证对比度调节（可选）

主程序通过 [SourceFactory.h](../../Model/SourceFactory.h) 调用 `configureDefaultPipeline()`。它默认启用 `reshape`、`smooth` 和 `makeup`，对比度节点 `contrast` 已注册但默认关闭。因此，单独关闭对比度时，管理器仍可能执行颜色转换。

运行 Debug 版本，在测试场景中只添加一个摄像头。打开“特效设置”，在“基础美颜”中勾选“对比度”，将数值调到 **120**。[CameraSettingsDialog.cpp](../../VFX/CameraSettingsDialog.cpp) 将该数值乘以 0.01，得到约 1.2 的对比度系数。离线实验中的亮度增量 20 由脚本单独设置。

1. 在 `ContrastEffect::process()` 的 `img.convertTo(...)` 处设断点，确认 `m_contrast` 约为 1.2，`m_brightness` 为 0。若某个分量进入该节点时为 5，执行后应为 6。
2. 在 `processPipeline()` 的最后一次 `cvtColor()` 处，比较首个像素的 `m_matBGR.data[2]` 和 `matBGRA.data[2]`。单步执行后，位图中的 R 应与工作图一致。

若第一个断点没有命中，先在 `onFrameArrived()` 的 `if (!cvEnabled && surface)` 处检查总开关 `cvEnabled`。如果为真，再进入 `processPipeline()` 查看 `hasActiveEffect`，并在 `node.effect->process(m_matBGR)` 处核对 `node.name` 是否出现过 `contrast`。

## 五、学习检验

三题独立推算，每题从原始的 28 字节开始，无需修改源码或脚本。

1. 把 `cv::Mat copy = roi.clone();` 改成 `cv::Mat copy = roi;`，再通过 `roi` 把 R 改成 77。此时从 `copy` 读到多少？
2. 保持首个像素的偏移为 4，创建 `view` 时省略行距。**在修改选区之前**读取左下角的 R，会读到 `raw` 的哪个字节？值是多少？
3. 在提亮 20 的实验中，最后一次 `cvtColor()` 改为输出到一张独立的新图，回调仍从原位图复制。`packed[10]` 会是多少？

**参考答案**

1. 77。`cv::Mat copy = roi;` 只复制矩阵头，两个对象仍共享同一个像素。
2. `raw[14]`，值为 99。省略行距时按每行 8 字节计算，`4 + 8 + 2 = 14` 落在第一行的填充区。
3. 5。新图里的 R 是 25，原位图没有被写回，回调复制的仍是输入值。

## 选读　离线实验脚本

在 **CourseStudio 仓库根目录** 打开 x64 开发者 PowerShell，复制整个代码块运行。沿用单元 16 的 MSVC、CMake 3.25 或更高版本、Ninja、Qt 6 和 OpenCV 调试环境。脚本优先使用 `$qt`、`$opencv`，其次读取 `CMakeUserPresets.json` 中的 `local-dependencies` 预设，缺少路径时会提示输入。

脚本在系统临时目录中构建测试程序，直接编译仓库里的特效源码。`TraceContrast` 调用原有的 `ContrastEffect::process()` 并记录中间结果。脚本模拟输入和最后的逐行复制，不启动 WinRT 摄像头会话。

```powershell
if (-not (Test-Path -LiteralPath 'VFX/VideoEffectSystem.cpp')) { throw '请先进入 CourseStudio 仓库根目录' }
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
$lab = Join-Path $env:TEMP ("CourseStudio-18-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null

@'
cmake_minimum_required(VERSION 3.25)
project(PixelWriteback LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 REQUIRED COMPONENTS Core Gui)
find_package(OpenCV REQUIRED)
set(V "${R}/VFX")
add_executable(pixels main.cpp "${V}/VideoEffectSystem.cpp" "${V}/ConcreteEffects.cpp"
    "${V}/AdvancedEffects.cpp" "${V}/StickerEffect.cpp" "${V}/FaceTracker.cpp")
target_include_directories(pixels PRIVATE "${V}" ${OpenCV_INCLUDE_DIRS})
target_compile_options(pixels PRIVATE /utf-8 /permissive- /Zc:__cplusplus)
target_link_libraries(pixels PRIVATE Qt6::Core Qt6::Gui ${OpenCV_LIBS})
add_custom_command(TARGET pixels POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_RUNTIME_DLLS:pixels>" "$<TARGET_FILE_DIR:pixels>" COMMAND_EXPAND_LISTS)
'@ | Set-Content "$lab/CMakeLists.txt" -Encoding UTF8

@'
#include "ConcreteEffects.h"
#include <array>
#include <cstdio>
#include <cstring>

// 让项目中的 ContrastEffect 处理图像，在管理器写回前查看两处像素。
struct TraceContrast : ContrastEffect {
    const uint8_t* rawR = nullptr;
    int calls = 0;
    int during = -1;
    cv::Vec3b bgr{};
    void process(cv::Mat& img) override {
        ++calls;
        ContrastEffect::process(img);
        bgr = img.at<cv::Vec3b>(1, 0);
        during = *rawR;
    }
};

int main()
{
    const std::array<uint8_t, 28> input{
        99,99,99,99,                       // 首个像素前的 4 字节
        10,20,30,200, 10,20,30,200, 99,99,99,99,
        240,10,5,200, 10,20,30,200, 99,99,99,99
    };
    auto raw = input;
    cv::Mat view(2, 2, CV_8UC4, raw.data() + 4, 12);
    cv::Mat roi = view(cv::Rect(0, 1, 1, 1));
    cv::Mat copy = roi.clone();
    roi.at<cv::Vec4b>(0, 0)[2] = 77;
    int saved = copy.at<cv::Vec4b>(0, 0)[2];
    std::printf("roi rawR=%d cloneR=%d neighborR=%d\n", raw[18], saved, raw[22]);
    if (raw[18] != 77 || saved != 5 || raw[22] != 30) return 1;

    EffectManager manager;
    auto effect = std::make_shared<TraceContrast>();
    effect->rawR = &raw[18];
    manager.registerEffect("contrast", effect, 30);
    manager.setEffectParam("contrast", "contrast", 1.0);
    auto run = [&](const char* label, bool enabled, int brightness) {
        raw = input; // 每组恢复相同的 28 字节
        effect->calls = 0;
        manager.setEffectEnabled("contrast", enabled);
        manager.setEffectParam("contrast", "brightness", brightness);
        manager.processPipeline(raw.data() + 4, 2, 2, 12);
        if (effect->calls > 0) {
            auto p = effect->bgr;
            std::printf("%s during BGR=(%d,%d,%d) rawR=%d\n",
                        label, p[0], p[1], p[2], effect->during);
        }
        std::printf("%s after calls=%d BGRA=(%d,%d,%d,%d)\n",
                    label, effect->calls, raw[16], raw[17], raw[18], raw[19]);
        return effect->calls == int(enabled);
    };

    if (!run("off", false, 20) || raw != input) return 2;
    if (!run("zero", true, 0) || effect->during != 5 ||
        effect->bgr != cv::Vec3b(240, 10, 5) ||
        view.at<cv::Vec4b>(1, 0) != cv::Vec4b(240, 10, 5, 255)) return 3;
    if (!run("plus20", true, 20) || effect->during != 5 ||
        effect->bgr != cv::Vec3b(255, 30, 25)) return 4;
    if (view.at<cv::Vec4b>(1, 0) != cv::Vec4b(255, 30, 25, 255)) return 5;

    // 模拟摄像头回调返回前的逐行复制。
    uint8_t packed[16]{};
    for (int y = 0; y < 2; ++y)
        std::memcpy(packed + y * 8, raw.data() + 4 + y * 12, 8);
    std::printf("packedR=%d padding=%d\n", packed[10], raw[12]);
    if (packed[10] != 25 || std::memcmp(packed, raw.data() + 4, 8) != 0 ||
        std::memcmp(packed + 8, raw.data() + 16, 8) != 0) return 6;
    for (int i : {0, 12, 24})
        if (std::memcmp(raw.data() + i, input.data() + i, 4) != 0) return 7;
    std::puts("All checks passed");
}
'@ | Set-Content "$lab/main.cpp" -Encoding UTF8

Push-Location -LiteralPath $lab
try {
    cmake -S . -B build -G Ninja "-DR=$root" "-DCMAKE_PREFIX_PATH=$qt" "-DOpenCV_DIR=$opencv" -DCMAKE_BUILD_TYPE=Debug
    if ($LASTEXITCODE) { throw '配置失败，请检查 Qt 和 OpenCV 路径' }
    cmake --build build --parallel 4
    if ($LASTEXITCODE) { throw '编译失败，请查看上方错误' }
    & "$lab/build/pixels.exe"
    if ($LASTEXITCODE) { throw "实验未通过，退出码 $LASTEXITCODE" }
} finally {
    Pop-Location
}
```

### 运行结果与预期不符时

| 退出码 | 先检查什么 |
| --- | --- |
| 1 | 核对选区的坐标、`clone()` 的执行顺序以及红色分量的下标 |
| 2～3 | 核对特效开关、亮度增量和 `calls`，区分管理器返回和单个特效返回 |
| 4～5 | 先看 `during` 中的工作图和 `rawR`，再检查写回后的四个分量 |
| 6～7 | 检查首个像素的偏移、源行距和每行实际复制的字节数 |
