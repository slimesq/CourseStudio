# 单元 22　CUDA 实验与主程序的 NV12 路径

**专题五　OpenCV 与 CUDA**　·　**P2 按需深入**　·　**首轮建议 1.5～2.5 小时**

## 一、要解决什么问题

上一讲读过 [CudaKernels.cu](../../Cuda/CudaKernels.cu) 里的提亮核函数。同一个文件里的 `bgraToNv12Kernel()` 负责把 BGRA 转成 NV12。修改它的取色方式后重新编译 CourseStudio，录制的画面会跟着变吗？

1. **录制时，合成器实际调用哪个转换函数？**
2. **在同一个 2 × 2 区域内移动红点，为什么一种实现的 UV 会变，另一种却不变？**

先查构建目标和调用点，再用一张 4 × 2 的图验证取色方式。两项练习都不需要 NVIDIA 显卡。

## 二、核心知识

### 1. 怎么判断一段代码是否参与录制？

ECloudAssistant 有两个 `main.cpp`，但 CMake 排除了 `Net` 目录下的演示入口。在 CourseStudio 里也可以分三步判断。

1. 看构建目标，确认哪些源文件编入了 `CourseStudio`。
2. 找到调用点，确认合成器把画布传给了哪个函数。
3. 在调用处设断点，确认当前帧是否进入了转换分支。

### 2. 怎样用一张图分辨两种取色方式？

[DXGI_FORMAT_NV12](https://learn.microsoft.com/en-us/windows/win32/api/dxgiformat/ne-dxgiformat-dxgi_format) 要求宽高都是偶数。这次沿用单元 10 的 4 × 2 画布，把它分成左右两个 2 × 2 区域。每个像素都有一个 Y 值，每个区域共用一对 U、V。坐标从左上角的 `(0, 0)` 开始。

```text
红 黑 │ 黑 黑
黑 黑 │ 黑 红
```

两个区域各有一个纯红像素和三个黑色像素，只有红点的位置不同。如果**只取左上角**，左边取到红色，右边取到黑色。如果**对四个像素求平均**，两边得到的颜色就相同。

## 三、项目源码分析

### 1. 哪个函数收到了合成画布？

打开 [CMakeLists.txt](../../CMakeLists.txt)，从 `add_executable(CourseStudio …)` 往前找 `PROJECT_SOURCES`。CMake 从 `Core` 等模块收集 `.cpp` 和 `.h` 文件，未将 `CudaKernels.cu` 编入主程序。配置 `CUDA_CUDART_ROOT` 后还会生成独立的 `CourseStudioCudaIndex` 目标，供编辑器索引。主程序没有链接它。

在仓库根目录打开 PowerShell，搜索这几个容易混淆的函数。先找出哪一行传入了画布 `m_mainSRV`，再看表格。

```powershell
git grep -n -E 'convertRGBtoNV12|convertToNV12|launchBgraToNv12|bgraToNv12Kernel' -- '*.h' '*.cpp' '*.cu'
```

| 搜到的函数 | 从源码中能确认什么 |
| --- | --- |
| `convertRGBtoNV12()` | [SceneCompositor.cpp](../../Core/SceneCompositor.cpp) 调用它，传入画布和两个输出视图 |
| `convertToNV12()` | [CudaAccelerator.h](../../Cuda/CudaAccelerator.h) 中只有声明，当前项目没有对应的定义 |
| `launchBgraToNv12()` | 这个函数通过 `<<<...>>>` 启动 `bgraToNv12Kernel()`，但主程序没有调用 `launchBgraToNv12()` |

**当前录制路径调用的是 `DX11Context::convertRGBtoNV12()`。** 单独修改 CUDA 核函数不会改变录制画面。

### 2. D3D11 怎样生成一对 UV？

渲染列表 `m_renderList` 非空时，`renderLoop()` 先调用 `renderToTexture()` 合成画布。`Editor` 模式跳过转换，`LiveRunning` 模式调用 `convertToYUVAndDownload()`。本地录制也会进入 `LiveRunning` 模式。

在 `convertToYUVAndDownload()` 中，合成器先检查纹理和视图，再读取录制配置。接下来的两条语句分别负责转换和读回。

```cpp
DX11Context::instance().convertRGBtoNV12(m_mainSRV.Get(),
                                         m_rtvY.Get(),
                                         m_rtvUV.Get(),
                                         desc.Width,
                                         desc.Height,
                                         conf.colorSpace,
                                         conf.colorRange,
                                         conf.downscaleFilter);
downloadNV12ToCallback();
```

打开 [DX11Context.cpp](../../Core/DX11Context.cpp)，在 `convertRGBtoNV12()` 中找到两次 `renderQuad()` 调用。两次绘制读取同一张画布，分别写入 NV12 纹理的两个平面。

| 输出视图 | 视口大小 | 每个位置写入 | 平面有效字节数 |
| --- | --- | --- | ---: |
| `m_rtvY` | 4 × 2 | 一个 Y，1 字节 | 8 × 1 = 8 |
| `m_rtvUV` | 2 × 1 | 一对 U、V，2 字节 | 2 × 2 = 4 |

本例选择双线性采样（`Bilinear`）。在 `PS_RGB_to_UV_Bilinear()` 中找到 `tex.Sample(samLinear, input.tex)`。输入画布和 Y 平面同尺寸，UV 视口的宽高各减半，所以每个 UV 采样点恰好位于四个源像素的正中间。此时四个像素的权重都是 `1/4`，着色器用平均后的 RGB 计算 U 和 V。

最后，`downloadNV12ToCallback()` 将 NV12 纹理复制到暂存纹理。映射成功后，它去掉行尾填充，通过 `yuvFrameReady` 发出紧密排列的 12 字节数据。

### 3. CUDA 核函数取的是哪个像素？

回到 `bgraToNv12Kernel()`。每个有效线程只读自己负责的像素 `src[srcOffset]`。下面保留写入位置的计算，省略颜色公式。

```cpp
dstY[y * dstPitchY + x] = Y;

if (x % 2 == 0 && y % 2 == 0) {
    // 用当前像素的 RGB 计算 U 和 V
    int uvOffset = (y / 2) * dstPitchUV + (x);
    dstUV[uvOffset] = U;
    dstUV[uvOffset + 1] = V;
}
```

每个有效线程都写 Y。只有横纵坐标都是偶数的线程才写 UV。本例中，`(0, 0)` 和 `(2, 0)` 恰好是两个区域的左上角，所以它们分别用红色和黑色计算 UV。

为什么列偏移直接加 `x`？每两个像素对应一对 UV，每对占两字节，所以列偏移是 `(x ÷ 2) × 2 = x`。

在 ENET 的 `RtmpChunk::ParseChunkBody()` 中，`rtmp_msg.index` 从消息体开头算起。这里也要先找准起点。**`dstUV` 已经指向 UV 平面**，右侧一对写到 `dstUV[2]` 和 `dstUV[3]`。从紧密排列的整帧开头算，才需要加上 Y 平面的 8 字节，得到偏移 10 和 11。

## 四、实践验证

### 1. 从输出值区分采样方式和颜色配置

先预测左右两对 UV 是否相同，再对照下表。文末脚本在 CPU 上逐像素执行 CUDA 核函数中的计算，再运行项目的 D3D11 代码。D3D11 固定使用 `Rec709`、`Limited` 和 `Bilinear`，与单元 10 的实验一致。

| 转换方式 | 红色的 Y | 黑色的 Y | 左侧 UV | 右侧 UV |
| --- | ---: | ---: | --- | --- |
| CPU 复现 CUDA 算法 | 76 | 0 | (84, 255) | (128, 128) |
| D3D11 实际读回 | 63 | 16 | (122, 156) | (122, 156) |

**先在同一行比较左右两对 UV，判断取色方式。**

- CUDA 算法取左上角。左侧纯红的 `U = 128 − 0.1687 × 255 ≈ 84.98`，`V = 128 + 0.5 × 255 = 255.5`。转成 `uint8_t` 时舍去小数，得到 `(84, 255)`。右侧是黑色，U 和 V 都是 128。
- D3D11 在本例中对四个像素等权采样。单元 10 测得纯红的 V 为 240。同一配置下，黑色的 V 为 128。用这两个值验算，左右两边的 V 都是 `(240 + 3 × 128) ÷ 4 = 156`。

**再比较同一种颜色的 Y，看看转换系数和取值范围的影响。**

- 核函数使用固定系数。纯红的 Y 为 `0.299 × 255 ≈ 76.25`，舍去小数得到 76。黑色的 Y 为 0。
- D3D11 通过 `updateColorMatrix()` 设置系数。`Rec709` 下红色的权重为 `0.2126`，`Limited` 把 Y 映射到 16～235。纯红的 Y 为 `16 + (235 − 16) × 0.2126 ≈ 62.56`，读回为 63。黑色的 Y 为 16。

### 2. 在主程序里核对调用栈（选做）

能运行调试版时，从普通编辑场景开始，添加一张图片。在 `SceneCompositor.cpp` 调用 `convertRGBtoNV12()` 的那一行设断点。在 `Editor` 模式下预览时不会命中断点。开始本地录制后，命中断点时单步进入函数，核对调用顺序。

```text
renderLoop() → convertToYUVAndDownload() → DX11Context::convertRGBtoNV12()
```

若未命中，先查 `m_currentMode` 是否为 `LiveRunning`，再查 `convertToYUVAndDownload()` 开头的纹理和视图是否齐全。

进入转换函数后，查看 `space`、`range`、`filter` 的值。[RecorderConfig.h](../../Record/RecorderConfig.h) 中的默认值依次是 `Rec709`、`Limited` 和 `Lanczos`。如果看到 `Lanczos`，留意 `filter` 分支。当前代码为它选择了名称带 `_Bicubic` 的着色器，内部仍用 `samLinear` 采样。

## 五、学习检验

1. 在 `CudaKernels.cu` 里看到了 `bgraToNv12Kernel<<<...>>>`，为什么还不能断定录制时执行了这个核函数？
2. 只把右侧红点从 `(3, 1)` 移到 `(2, 0)`，原位置改成黑色。两种实现的右侧 UV 各会怎样变化？
3. 换成 8 × 4 的图像，`dstPitchUV` 为 8 字节。像素 `(7, 3)` 对应的 UV 由哪个线程写入？在 UV 平面和紧密排列的整帧中，字节偏移分别是多少？

**参考答案**

1. 这行代码说明 `launchBgraToNv12()` 会启动核函数。当前主程序没有编入这个文件，合成器调用的是 `DX11Context::convertRGBtoNV12()`。
2. CUDA 算法取到的左上角像素从黑色变成红色，右侧 UV 从 `(128, 128)` 变为 `(84, 255)`。D3D11 对一个红色和三个黑色像素求平均，结果仍约为 `(122, 156)`。
3. 由线程 `(6, 2)` 写入。UV 平面内的偏移为 `(2 ÷ 2) × 8 + 6 = 14` 和 15。整帧开头有 `8 × 4 = 32` 字节的 Y 数据，所以偏移为 46 和 47。

## 选读　用两张图验证红点位置的影响

需要 MSVC、带调试库的 Qt 6 MSVC x64 套件，以及支持 NV12 渲染目标的 D3D11 设备。无需安装 CUDA，也不用登录 CourseStudio。

在仓库根目录打开 **x64 开发者 PowerShell**，复制整个代码块运行。可以先用 `$qt` 指定 Qt 套件根目录。未指定时，脚本依次检查 `CMakeUserPresets.json` 中的 `local-dependencies` 预设和环境变量 `QTDIR`。

脚本自动测试原图（`original`）和自测题 2 移动红点后的图（`moved`）。先用普通 C++ 循环模拟 8 个有效线程，再用项目的 `DX11Context.cpp` 和从合成器提取的三个函数完成 D3D11 转换与读回。实验文件写入系统临时目录。这里只核对像素结果，不测 CUDA 性能，也不启动完整录制流程。

```powershell
if (-not (Test-Path -LiteralPath 'Core/DX11Context.cpp')) { throw '请先切换到 CourseStudio 仓库根目录' }
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { throw '请使用 x64 开发者 PowerShell' }
if (-not $qt -and (Test-Path -LiteralPath 'CMakeUserPresets.json')) {
    $presets = Get-Content -LiteralPath 'CMakeUserPresets.json' -Raw -Encoding UTF8 | ConvertFrom-Json
    $qt = ($presets.configurePresets | Where-Object name -eq 'local-dependencies').cacheVariables.CMAKE_PREFIX_PATH
}
if (-not $qt) { $qt = $env:QTDIR }
if (-not $qt) { $qt = Read-Host '输入 Qt 6 的 MSVC x64 套件根目录' }
foreach ($file in 'include/QtCore/QString', 'lib/Qt6Cored.lib', 'bin/Qt6Cored.dll') {
    if (-not (Test-Path -LiteralPath "$qt/$file")) { throw "请核对 Qt 套件，找不到 $file" }
}

$root = (Get-Location).Path
$lab = Join-Path $env:TEMP ("CourseStudio-22-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null
$scene = Get-Content -LiteralPath 'Core/SceneCompositor.cpp' -Raw -Encoding UTF8
$cuda = Get-Content -LiteralPath 'Cuda/CudaKernels.cu' -Raw -Encoding UTF8
$kernel = [regex]::Match($cuda, '(?ms)^__global__ void bgraToNv12Kernel\(.*?^}').Value
if (-not $kernel) { throw '未找到 bgraToNv12Kernel()' }
$kernel.Replace('__global__ ', '') | Set-Content -LiteralPath "$lab/kernel.inc" -Encoding UTF8

$methods = foreach ($name in 'initNV12Resources','convertToYUVAndDownload','downloadNV12ToCallback') {
    $part = [regex]::Match($scene, "(?ms)^(bool|void) SceneCompositor::$name\(.*?^}").Value
    if (-not $part) { throw "未找到 $name" }
    $part.Replace('SceneCompositor::','').Replace('AppConfig::instance()->getRecorderConfig().base','config')
}
$methods | Set-Content -LiteralPath "$lab/scene.inc" -Encoding UTF8

@'
#include "DX11Context.h"
#include <QDebug>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

using Bytes = std::vector<uint8_t>;
struct uchar4 { uint8_t x, y, z, w; };
struct Index { int x, y; };
Index blockIdx{0,0}, blockDim{32,16}, threadIdx{};
#include "kernel.inc"

constexpr int W = 4, H = 2;
constexpr uchar4 R{0,0,255,255}, K{0,0,0,255};
struct Sample { const char* name; uchar4 image[8]; Bytes cpu, d3d; };
const Sample samples[] = {
    {"original", {R,K,K,K, K,K,K,R},
        {76,0,0,0, 0,0,0,76, 84,255,128,128},
        {63,16,16,16, 16,16,16,63, 122,156,122,156}},
    {"moved",    {R,K,R,K, K,K,K,K},
        {76,0,76,0, 0,0,0,0, 84,255,84,255},
        {63,16,63,16, 16,16,16,16, 122,156,122,156}}
};

struct Probe {
    VideoBaseConfig config;
    ComPtr<ID3D11ShaderResourceView> m_mainSRV;
    ComPtr<ID3D11Texture2D> m_nv12Texture, m_nv12StagingTex;
    ComPtr<ID3D11RenderTargetView> m_rtvY, m_rtvUV;
    std::function<void(const uint8_t*,int,int,int64_t)> m_outputCallback;
    int64_t m_startTimestamp = 0;
    int m_frameCount = 0;
    int64_t GetMicroseconds() { return 0; }
    Bytes result;
    void yuvFrameReady(const Bytes& data, int, int, int64_t) { result = data; }
    #include "scene.inc"
};

bool check(const char* name, const Bytes& data, const Bytes& expected, int tolerance) {
    if (data.size() != 12) return false;
    std::printf("%s Y=%d,%d,%d,%d / %d,%d,%d,%d UV=(%d,%d) (%d,%d)\n",
        name, data[0],data[1],data[2],data[3],data[4],data[5],data[6],data[7],
        data[8],data[9],data[10],data[11]);
    for (int i = 0; i < 12; ++i) {
        if (std::abs(data[i] - expected[i]) > tolerance) {
            std::printf("byte=%d expected=%d got=%d\n", i, expected[i], data[i]);
            return false;
        }
    }
    return true;
}

int main() {
    for (const auto& sample : samples) {
        Bytes cpu(12, 99);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                threadIdx = {x, y};
                bgraToNv12Kernel(sample.image, cpu.data(), cpu.data()+8, W, H, W*4, W, W);
            }
        }
        std::printf("%s ", sample.name);
        if (!check("CPU", cpu, sample.cpu, 0)) return 1;
    }

    HWND window = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW,
                                  0, 0, 1920, 1080, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    auto& dx = DX11Context::instance();
    if (!window || !dx.init(window, 1920, 1080)) return 2;
    Probe p;
    p.config.colorSpace = ColorSpace::Rec709;
    p.config.colorRange = ColorRange::Limited;
    p.config.downscaleFilter = DownscaleFilter::Bilinear;
    ComPtr<ID3D11Texture2D> canvas;
    ComPtr<ID3D11RenderTargetView> target;
    if (!dx.createOffscreenCanvas(W,H,&target,&p.m_mainSRV,&canvas)) return 3;
    if (!p.initNV12Resources(W,H)) return 4;
    for (const auto& sample : samples) {
        p.result.clear();
        dx.context()->UpdateSubresource(canvas.Get(), 0, nullptr, sample.image, W*4, 0);
        p.convertToYUVAndDownload();
        if (p.result.empty()) return 5;
        std::printf("%s ", sample.name);
        if (!check("D3D11", p.result, sample.d3d, 1)) return 6;
    }
    DestroyWindow(window);
    std::puts("All checks passed");
}
'@ | Set-Content -LiteralPath "$lab/nv12.cpp" -Encoding UTF8

$oldPath = $env:Path
Push-Location -LiteralPath $lab
try {
    $env:Path = "$qt/bin;$oldPath"
    $inc = @("/I$root/Core", "/I$root/Record", "/I$qt/include", "/I$qt/include/QtCore")
    $libs = @("$qt/lib/Qt6Cored.lib", 'd3d11.lib', 'dxgi.lib', 'd3dcompiler.lib', 'user32.lib')
    $flags = @('/nologo', '/std:c++20', '/EHsc', '/utf-8', '/permissive-', '/Zc:__cplusplus', '/MDd', '/D_CRT_SECURE_NO_WARNINGS')
    cl.exe @flags @inc nv12.cpp "$root/Core/DX11Context.cpp" @libs /Fe:nv12.exe
    if ($LASTEXITCODE -ne 0) { throw '编译失败，请检查上方错误' }
    & "$lab/nv12.exe"
    if ($LASTEXITCODE -ne 0) { throw "实验未通过，退出码 $LASTEXITCODE" }
    "实验目录 $lab"
} finally {
    Pop-Location
    $env:Path = $oldPath
}
```

在四行像素结果中，`/` 分隔上下两行 Y 值，末尾是左右两对 UV。对照 `original` 和 `moved`，先看右侧红点对应的 Y 是否换了位置，再看最右边的一对 UV 是否改变。看到 `All checks passed` 表示四次检查都通过。D3D11 每个分量允许相差 1。

### 运行结果与预期不符时

若输出 `byte`、`expected` 和 `got`，先看第一个不匹配的字节。偏移 0～7 是 Y，8～9 是左侧 UV，10～11 是右侧 UV。

| 退出码 | 优先检查 |
| --- | --- |
| 1 | 核函数的取样位置、颜色系数和小数截断 |
| 2、3 | 隐藏窗口、D3D11 设备或离屏画布是否创建成功 |
| 4 | 设备能否创建 NV12 纹理、两个输出视图和暂存纹理 |
| 5 | 暂存纹理能否映射，读回数据是否传给了 `yuvFrameReady()` |
| 6 | 输入图案、D3D11 颜色配置和采样方式是否与本例一致 |
