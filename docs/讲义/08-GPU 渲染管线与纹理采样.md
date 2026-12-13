# 单元 08　GPU 渲染管线与纹理采样

**专题三　D3D11 图形渲染**　·　**P1 重点掌握**　·　**首轮建议 2～3 小时**

## 一、要解决什么问题

单元 07 的画布是纯色的，读错位置也可能得到正确的颜色。这次沿用单元 03 的讲师小窗，把素材换成一张 2 × 2 的不透明纹理，背景清成黑色。

| 素材 | 左列 | 右列 |
| --- | --- | --- |
| 上行 | 红 | 绿 |
| 下行 | 蓝 | 白 |

小窗在预览图中占 240 × 120 个像素。**一次绘制只提交四个顶点，GPU 怎样填满整个小窗？素材里没有灰色，为什么中心附近的 M 点会接近灰色？**

## 二、核心知识

### 1. 四个顶点怎样拼出两个三角形？

ECloudAssistant 用两组索引 `(0, 1, 3)` 和 `(1, 2, 3)` 绘制两个三角形。它们合计使用四个顶点，公共边连接顶点 1 和 3。

CourseStudio 按下面的顺序排列顶点，用**三角形带**拼出矩形。括号外是顶点编号，括号内是纹理坐标 `(u, v)`，简称 UV。

```text
0 (0,0) +---------+ (1,0) 1
        |       / |
        |     /   |
        |   /     |
        | /       |
2 (0,1) +---------+ (1,1) 3
```

顶点 0、1、2 围成左上三角形。加入顶点 3 后，复用连接 1 和 2 的边，就得到右下三角形。

### 2. 同一个顶点为什么既有位置又有 UV？

**位置决定画到哪里，UV 决定从素材的哪里取色。** 本例中，`u` 从左向右增大，`v` 从上向下增大。未旋转时，顶点 0 在小窗左上角，UV 为 `(0, 0)`，对应素材左上角。

小窗绕中心旋转 180° 后，顶点 0 移到右下角，UV 仍是 `(0, 0)`。素材左上角的红色就跟着转到了右下角。

对照 `OpenGLRender::paintGL()` 和 `DX11Context::renderQuad()`，看看绘制调用中的 6 和 4 分别指什么。

| 对比项 | ECloudAssistant 的视频画面 | CourseStudio 的小窗 |
| --- | --- | --- |
| 每个顶点的字段 | 3 个位置分量、2 个 UV 分量 | 2 个位置分量、2 个 UV 分量 |
| 顶点步长 | 20 字节 | 16 字节 |
| UV 在顶点内的偏移 | 12 字节 | 8 字节 |
| 拼接方式 | `GL_TRIANGLES`，每三个索引组成一个三角形 | `TRIANGLESTRIP`，相邻三角形复用一条边 |
| 绘制调用 | `glDrawElements(GL_TRIANGLES, 6, ...)` 读取 6 个索引 | [`Draw(4, 0)`](https://learn.microsoft.com/zh-cn/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-draw) 从顶点 0 开始读取 4 个顶点 |
| 颜色计算 | 片段着色器采样 Y、U、V 三张纹理并转为 RGB | 像素着色器 `PS_Main()` 采样一张素材纹理 |

## 三、项目源码分析

### 1. 一次绘制需要哪些数据？

看 [SceneCompositor.cpp](../../Core/SceneCompositor.cpp) 的 `renderToTexture()`。在 1920 × 1080 的逻辑画布上，小窗左上角是 `(420, 180)`，宽高是 `360 × 180`。按 `2/3` 缩放到编辑预览后，未旋转时的调用等价于下面这行。

```cpp
dx11.drawTexture(tempSRV.Get(), 280, 120, 240, 120, 0, 1280, 720);
```

在 [DX11Context.cpp](../../Core/DX11Context.cpp) 中跟踪这三个函数。

| 函数 | 关注什么 |
| --- | --- |
| `initShaders()` | 把四个顶点写入 `m_vbuffer`，创建输入布局、着色器和采样器 |
| `drawTexture()` | 给像素着色器绑定素材视图 `tempSRV` 和采样器 `m_samplerLinear`，再调用 `renderQuad()` |
| `renderQuad()` | 将位置、宽高、角度和画布尺寸写入常量缓冲区 `m_cbuffer`，再发出绘制命令 |

沿用 ENET 解析 RTMP 块头时的思路，按字节偏移定位字段。先找到顶点，再找到其中的 UV。

`vertices` 数组中每四个 `float` 组成一个顶点。按 `layoutDesc` 的定义，局部位置 `POSITION` 和 UV（`TEXCOORD`）距该顶点起点分别为 0 和 8 字节。以顶点 2 为例，算出两个字段距缓冲区起点的字节数。

```text
顶点 2 的起始偏移 = 2 × 16 = 32 字节    读出位置 (0, 1)
顶点 2 的 UV 偏移 = 32 + 8 = 40 字节    读出 UV   (0, 1)
```

输入装配阶段按这个布局读取顶点。平移小窗只需更新常量缓冲区中的 `x` 和 `y`，顶点数据保持不变。

`renderQuad()` 调用 `IASetPrimitiveTopology()` 选定三角形带，决定**怎样拼三角形**。`Draw(4, 0)` 指定**顶点数量和起始编号**。

### 2. 顶点怎样变成画布上的像素？

配置时，`drawTexture()` 先绑定像素着色器，`renderQuad()` 再绑定顶点着色器。调用 `Draw()` 后，GPU 按下面的顺序处理数据。

```text
输入装配 → 顶点着色 → 光栅化 → 像素着色 → 写入画布
```

**第一步，确定四个角的位置。** 文件开头的 HLSL 顶点着色器 `VS_Main()` 让顶点绕小窗中心旋转。角度为 0° 时，画布坐标可以直接算出。

```text
X = 280 + input.pos.x × 240
Y = 120 + input.pos.y × 120
```

顶点 2 位于小窗左下角 `(280, 240)`。这里的 240 是下边界，最后一行像素的纵坐标是 239。`VS_Main()` 继续换算位置，原样传递 UV。

```hlsl
float ndcX = (finalPixelX / canvasW) * 2.0f - 1.0f;
float ndcY = 1.0f - (finalPixelY / canvasH) * 2.0f;
output.pos = float4(ndcX, ndcY, 0.0f, 1.0f);
output.tex = input.tex;
```

`output.pos` 的第四个分量为 1，前两项就是归一化设备坐标（NDC）。画布的 Y 轴向下，NDC 的 Y 轴向上。画布左上角对应 `(-1, 1)`，右下角对应 `(1, -1)`。GPU 通过 `beginScene()` 设置的视口把顶点定位到 1280 × 720 的画布上。

**第二步，算出像素的 UV。** [光栅化](https://learn.microsoft.com/zh-cn/windows/win32/direct3d11/d3d10-graphics-programming-guide-rasterizer-stage-rules)时，GPU 判断三角形覆盖哪些像素，再根据每个像素的位置对三个顶点的 UV 插值。

本例采用单采样，M 点 `(400, 180)` 的像素中心在 `(400.5, 180.5)`。小窗未旋转时，直接用像素中心在窗内的相对位置算出 UV。

```text
u = (400.5 - 280) ÷ 240 ≈ 0.5021
v = (180.5 - 120) ÷ 120 ≈ 0.5042
```

**第三步，按 UV 取色。** 像素着色器 `PS_Main()` 将插值得到的 `input.tex` 传给 [`Sample()`](https://learn.microsoft.com/zh-cn/windows/win32/direct3dhlsl/dx-graphics-hlsl-to-sample)。

```hlsl
return tex.Sample(samLinear, input.tex);
```

`tex` 对应槽位 `t0` 的素材纹理，`samLinear` 对应槽位 `s0` 的采样器。`initShaders()` 把 `sd.Filter` 设为 `D3D11_FILTER_MIN_MAG_MIP_LINEAR`，把 `AddressU` 和 `AddressV` 设为 `CLAMP`。

纹理中的一个像素叫作**纹素**。这张 2 × 2 纹理沿 `u` 方向平分为两列，每列宽 0.5，中心分别在 0.25 和 0.75。沿 `v` 方向同理。

```text
0          0.5          1
|-----------|-----------|
      ↑           ↑
    0.25        0.75
```

放大这张纹理时，[双线性过滤](https://learn.microsoft.com/zh-cn/windows/win32/api/d3d11/ne-d3d11-d3d11_filter)先按 `u` 在左右相邻的纹素之间做颜色插值，再按 `v` 对上下两行的结果做插值。

- **P 为什么是纯红色？** P 点 `(320, 144)` 的 UV 约为 `(0.169, 0.204)`。两个分量都小于 0.25，部分取样位置会越过纹理的上边界或左边界。`CLAMP` 沿用边缘颜色，参与计算的四个样本都取自左上角的红色纹素。
- **M 为什么接近灰色？** 在正中心 `(0.5, 0.5)`，四个纹素等权。红色分量的平均值是 `(255 + 0 + 0 + 255) ÷ 4 = 127.5`，绿色和蓝色分量也一样。M 的 UV 略偏离正中心，所以三个分量都接近 128，数值可能略有不同。

两次插值分别计算坐标和颜色。本例的四个纹素完全不透明，采样结果直接覆盖画布上对应的像素。

```text
三个顶点的 UV
      ↓ 光栅化时对坐标插值
当前像素的 UV
      ↓ 双线性过滤时对颜色插值
当前像素的颜色 → 写入画布
```

## 四、实践验证

文末脚本用 `sourceSRV` 读取素材，用 `canvasRTV` 指定输出画布。它把换算后的位置和尺寸传给 `drawTexture()`，再按单元 07 的方法读回像素。两次绘制只改变角度，六个取样点固定在画布上。

按单元 03 的半开区间表示，小窗覆盖 `[280, 520) × [120, 240)`。在 `y = 144` 这一行，TR 取窗内最后一列 `x = 519`，out 取窗外相邻的一列 `x = 520`。

**先遮住最后一列。** 想象把小窗转过半圈，预测每个位置会读到什么颜色。

| 取样点 | 预览图坐标 | 0° | 180° |
| --- | --- | --- | --- |
| P，左上 | (320, 144) | 红 | 白 |
| TR，右边界内侧 | (519, 144) | 绿 | 蓝 |
| BL，左下 | (320, 216) | 蓝 | 绿 |
| BR，右下 | (480, 216) | 白 | 红 |
| M，中心附近 | (400, 180) | 接近灰色 | 接近灰色 |
| out，右边界外侧 | (520, 144) | 黑 | 黑 |

下面节选本机输出，颜色按 BGRA 排列。

```text
angle=0
P   (320,144) BGRA=(0,0,255,255) OK
TR  (519,144) BGRA=(0,255,0,255) OK
M   (400,180) BGRA=(129,128,128,255) OK
out (520,144) BGRA=(0,0,0,255) OK
angle=180
P   (320,144) BGRA=(255,255,255,255) OK
TR  (519,144) BGRA=(255,0,0,255) OK
M   (400,180) BGRA=(126,127,128,255) OK
out (520,144) BGRA=(0,0,0,255) OK
All checks passed
```

旋转后，P 由红变白，TR 由绿变蓝，out 始终为黑色。如果右边少画一列，TR 也会变黑。

M 的像素中心略偏离旋转中心，两次采样的权重略有变化。脚本允许 M 的蓝、绿、红三个分量各自与 128 相差最多 4，Alpha 必须为 255。其他五个点逐字节核对。

## 五、学习检验

1. 画出四个顶点，标上 UV，再连出两个三角形的公共边。顶点 3 的 UV 距顶点缓冲区起点多少字节？
2. 小窗不旋转，向右移动 90 个逻辑单位。仍在 P 点取样会读到什么颜色？如果取样点也跟着小窗移动相同的距离呢？
3. 角度为 0° 时，P、TR、BL、BR 依次变成蓝、白、红、绿，M 仍接近灰色。先检查哪里？为什么只看 M 难以发现问题？

**参考答案**

1. 左上 0、右上 1、左下 2、右下 3 的 UV 依次是 `(0,0)`、`(1,0)`、`(0,1)`、`(1,1)`。公共边连接 1 和 2。顶点 3 的 UV 起始偏移为 `3 × 16 + 8 = 56` 字节。
2. 小窗右移 `90 × 2/3 = 60` 个预览像素，左边界移到 `x = 340`。原位置 `(320, 144)` 露出黑色背景。新位置 `(380, 144)` 在小窗内的相对位置没变，仍为红色。
3. 先看上传素材时是否颠倒了上下两行，再看顶点的 `v` 是否上下颠倒。M 附近四个纹素的权重接近，即使上下翻转，颜色仍接近灰色。

## 选读　离线实验脚本

在 **CourseStudio 仓库根目录** 打开 x64 开发者 PowerShell，复制整个代码块运行。需要 Windows SDK、Qt 6 MSVC x64 的 Core 调试库，以及支持 D3D11 功能级别 11_0 的硬件和驱动。脚本优先使用 `$qt`，其次读取 `QTDIR`，都未设置时会提示输入 Qt 套件根目录。

脚本在系统临时目录编译实验程序和项目的 `DX11Context.cpp`，用隐藏窗口初始化设备，无需账号或后台服务。先看 `texels` 的颜色顺序，再看 `drawTexture()` 的参数和 `points` 中的预期颜色。

```powershell
if (-not (Test-Path -LiteralPath 'Core/DX11Context.cpp')) { throw '请先切换到 CourseStudio 仓库根目录' }
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { throw '请使用 x64 开发者 PowerShell' }
if (-not $qt) { $qt = $env:QTDIR }
if (-not $qt) { $qt = Read-Host '输入 Qt 6 的 MSVC x64 套件根目录' }
foreach ($file in 'include/QtCore/QString', 'lib/Qt6Cored.lib', 'bin/Qt6Cored.dll') {
    if (-not (Test-Path -LiteralPath "$qt/$file")) { throw "请核对 Qt 套件，找不到 $file" }
}

$root = (Get-Location).Path
$lab = Join-Path $env:TEMP ("CourseStudio-08-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null
@'
#include "DX11Context.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using Pixel = std::array<unsigned char, 4>; // BGRA
constexpr Pixel red{0,0,255,255}, green{0,255,0,255}, blue{255,0,0,255};
constexpr Pixel white{255,255,255,255}, black{0,0,0,255}, gray{128,128,128,255};
constexpr UINT width = 1280, height = 720;

struct Probe {
    const char* name;
    UINT x, y;
    Pixel normal, rotated;
    int tolerance = 0;
    Pixel actual{};
};

int check(HWND window)
{
    auto& dx = DX11Context::instance();
    if (!dx.init(window, 1920, 1080)) return 2;

    // 输入素材和输出画布是两张独立的纹理。
    ComPtr<ID3D11Texture2D> source, canvas, staging;
    ComPtr<ID3D11RenderTargetView> sourceRTV, canvasRTV;
    ComPtr<ID3D11ShaderResourceView> sourceSRV, canvasSRV;
    if (!dx.createOffscreenCanvas(2, 2, &sourceRTV, &sourceSRV, &source)) return 3;
    if (!dx.createOffscreenCanvas(width, height, &canvasRTV, &canvasSRV, &canvas)) return 4;
    if (!dx.createStagingTexture(width, height, &staging)) return 5;

    const Pixel texels[2][2] = {{red, green}, {blue, white}};
    dx.context()->UpdateSubresource(source.Get(), 0, nullptr, texels, sizeof(texels[0]), 0);

    Probe points[] = {
        {"P",      320, 144, red,   white},
        {"TR",     519, 144, green, blue},
        {"BL",     320, 216, blue,  green},
        {"BR",     480, 216, white, red},
        {"M",      400, 180, gray,  gray, 4},
        {"out",    520, 144, black, black}
    };
    float background[] = {0, 0, 0, 1};
    bool passed = true;
    for (int angle : {0, 180}) {
        dx.beginScene(canvasRTV.Get(), background);
        dx.drawTexture(sourceSRV.Get(), 280, 120, 240, 120, float(angle), width, height);
        dx.context()->OMSetRenderTargets(0, nullptr, nullptr);
        dx.copyResource(staging.Get(), canvas.Get());

        bool pixelsRead = false;
        bool mapped = dx.mapRead(staging.Get(), [&](const D3D11_MAPPED_SUBRESOURCE& map) {
            if (!map.pData || map.RowPitch < width * 4) return;
            auto* base = static_cast<const unsigned char*>(map.pData);
            for (auto& p : points) {
                const size_t offset = size_t(p.y) * map.RowPitch + p.x * 4;
                std::memcpy(p.actual.data(), base + offset, 4);
            }
            pixelsRead = true;
        });
        if (!mapped || !pixelsRead) return 6;

        std::printf("angle=%d\n", angle);
        for (const auto& p : points) {
            const auto& expected = angle == 0 ? p.normal : p.rotated;
            const auto& v = p.actual;
            bool ok = v[3] == expected[3];
            for (int i = 0; i < 3; ++i)
                ok = ok && std::abs(v[i] - expected[i]) <= p.tolerance;
            std::printf("%-3s (%u,%u) BGRA=(%d,%d,%d,%d) %s\n",
                        p.name, p.x, p.y, v[0], v[1], v[2], v[3], ok ? "OK" : "FAIL");
            passed = passed && ok;
        }
    }
    if (!passed) return 7;
    std::puts("All checks passed");
    return 0;
}

int main()
{
    HWND window = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW,
                                 0, 0, 1920, 1080, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
    if (!window) return 1;
    int result = check(window);
    DestroyWindow(window);
    return result;
}
'@ | Set-Content -LiteralPath "$lab/sampling.cpp" -Encoding UTF8

$oldPath = $env:Path
Push-Location -LiteralPath $lab
try {
    $env:Path = "$qt/bin;$oldPath"
    $inc = @("/I$root/Core", "/I$root/Record", "/I$qt/include", "/I$qt/include/QtCore")
    $libs = @("$qt/lib/Qt6Cored.lib", 'd3d11.lib', 'dxgi.lib', 'd3dcompiler.lib', 'user32.lib')
    $flags = @('/nologo', '/std:c++20', '/EHsc', '/utf-8', '/permissive-', '/Zc:__cplusplus', '/MDd', '/D_CRT_SECURE_NO_WARNINGS')
    cl.exe @flags @inc sampling.cpp "$root/Core/DX11Context.cpp" @libs /Fe:sampling.exe
    if ($LASTEXITCODE -ne 0) { throw '编译失败，请检查上方错误' }
    & "$lab/sampling.exe"
    if ($LASTEXITCODE -ne 0) { throw "实验未通过，退出码 $LASTEXITCODE" }
    "实验目录 $lab"
} finally {
    Pop-Location
    $env:Path = $oldPath
}
```

### 选做　复现素材上下翻转

只在复制到终端的脚本里，把 `{{red, green}, {blue, white}}` 改为 `{{blue, white}, {red, green}}`，保持 `points` 不变。重新运行后，两种角度下的 P、TR、BL、BR 都会显示 `FAIL`，M 和 out 仍显示 `OK`。此时退出码 7 符合预期。

### 运行结果与预期不符时

| 现象 | 先检查什么 |
| --- | --- |
| 返回 1 或 2 | 依次对应隐藏窗口创建、D3D11 初始化 |
| 返回 3～5 | 依次对应素材纹理、离屏画布、中转纹理的创建 |
| 返回 6 | 检查中转纹理能否映射、`map.pData` 是否有效、`RowPitch` 是否至少为 5120 字节 |
| 返回 7，窗内各点都是黑色 | 检查传给 `drawTexture()` 的是否为 `sourceSRV`，以及小窗位置、尺寸和画布尺寸是否正确 |
| 返回 7，只有 TR 变黑 | 检查小窗的右边界 `x + w`。例如宽度从 240 误写成 239 时，`x = 519` 就落在窗外 |
| 返回 7，只有 M 显示 `FAIL` | 先核对 M 的坐标，再检查 `PS_Main()` 使用的采样器是否启用了线性过滤 |
