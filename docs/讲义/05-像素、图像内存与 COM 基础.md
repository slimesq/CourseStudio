# 单元 05　像素、图像内存与 COM 基础

**专题三　D3D11 图形渲染**　·　**P1 重点掌握**　·　**首轮建议 2～3 小时**

## 一、要解决什么问题

回到单元 03 的红色小窗。小窗向右移动 90 个逻辑单位后，观察点 M 仍在窗内。它在 1920 × 1080 逻辑画布上的坐标是 `(600, 270)`，在 1280 × 720 预览图中对应像素 `(400, 180)`。**怎样在内存里找到这个像素的红色分量？**

先用一张 2 × 2 的图片算一遍。读取左下角像素的红色分量时，有人读到 31，有人却读到 99。弄清差别后，再把同样的算法用到 M 点，看看合成器怎样把这一帧交给 Qt。

## 二、核心知识

### 1. 找到像素中的红色分量

在 ECloudAssistant 的桌面采集中，你已经见过 BGRA。CourseStudio 的彩色预览也用这种排列，每个分量占 1 字节，每个像素共 4 字节。

| 像素内偏移 | 0 | 1 | 2 | 3 |
| --- | ---: | ---: | ---: | ---: |
| 分量 | B 蓝 | G 绿 | R 红 | A 不透明度 |
| 字节值 | 11 | 21 | 31 | 255 |

[ImageFileSource.cpp](../../Core/ImageFileSource.cpp) 的 `loadFile()` 使用 `QImage::Format_ARGB32`，`getTexture()` 却选择 `DXGI_FORMAT_B8G8R8A8_UNORM`。这两种写法为什么能配合？

Qt 用整数 `0xAARRGGBB` 表示这个像素。将上表的分量换成十六进制，得到 `0xFF1F150B`。Windows x64 按小端序存放整数，从低地址到高地址依次是 `0B 15 1F FF`，恰好对应蓝、绿、红、Alpha。**读取红色时，从像素起点往后数 2 字节即可。**

### 2. 找到下一行的起点

回忆 FFmpeg 的 `linesize`。相邻两行起点之间相差的字节数叫作**行距**。本例从上往下读，每行有 `2 × 4 = 8` 字节的有效像素，末尾另有 4 字节填充，行距是 12。实验把填充字节都设为 99，便于识别。

```text
             第 0 列            第 1 列            填充区
第 0 行    [ 1  2  3 255]     [ 4  5  6 255]     99 99 99 99
字节偏移     0  1  2   3        4  5  6   7       8  9 10 11

第 1 行    [11 21 31 255]     [12 22 32 255]     99 99 99 99
字节偏移    12 13 14  15       16 17 18  19      20 21 22 23
```

第二行第一个像素的坐标是 `(x = 0, y = 1)`。先沿纵向跨过一整行，再沿横向跳过前面的像素，最后选分量。

```text
分量偏移 = y × 行距 + x × 每像素字节数 + 分量在像素内的偏移
红色偏移 = 1 × 12   + 0 × 4            + 2 = 14
```

因此红色分量是 **31**。如果把行距误写成 8，就会读到偏移 10，那里是上一行的填充值 99。第一行通常看不出这个错误，因为 `y = 0` 时行距项总是 0。

Qt 的 `bytesPerLine()` 和 D3D11 映射结果中的 `RowPitch` 都以字节为单位表示行距。图片上传时，`getTexture()` 把 `m_imageBuffer.bytesPerLine()` 传给 `SysMemPitch`。从纹理读回时，要用本次映射返回的 `RowPitch`。

回到预览图中的 M 点 `(400, 180)`。从图像起点跨过 180 行，再跳过这一行的 400 个 BGRA 像素，最后向后移 2 字节，就找到了红色分量。

```text
M 点红色分量的字节偏移 = 180 × RowPitch + 400 × 4 + 2
```

## 三、项目源码分析

### 1. 去掉填充后，为什么偏移 10 又能读到 31？

打开 [DX11Context.cpp](../../Core/DX11Context.cpp)，看 `readTexture()` 在映射成功后怎样复制这类每像素 4 字节的图像。

```cpp
std::vector<uint8_t> data(w * h * 4);
uint8_t* src = (uint8_t*)map.pData;
for (int i = 0; i < h; ++i)
{
    memcpy(data.data() + i * w * 4, src + i * map.RowPitch, w * 4);
}
```

`memcpy` 的三个参数依次是目标地址、源地址和复制字节数。源图像每行跨 12 字节，目标图像紧密排列，每行只跨 8 字节。

| 行号 | 从源缓冲区读取 | 写入目标缓冲区 | 复制长度 |
| ---: | --- | --- | ---: |
| 0 | 偏移 0～7 | 偏移 0～7 | 8 字节 |
| 1 | 偏移 12～19 | 偏移 8～15 | 8 字节 |

第二行的第一个像素从源偏移 12 移到目标偏移 8，红色分量也从 14 移到 10，值仍是 31。如果从源起点一次复制 16 字节，第一行的填充也会被复制过去，目标偏移 10 就会变成 99。

### 2. 编辑器预览为什么要用 `img.copy()`？

在 [TestDemoWindow.cpp](../../Core/TestDemoWindow.cpp) 的 `RawSourcePreview::refreshFrame()` 里能找到 `readTexture()` 的调用。但单元 00 看过的 [CMakeLists.txt](../../CMakeLists.txt) 把这个演示窗口排除在主程序之外。正常预览要从 [SceneCompositor.cpp](../../Core/SceneCompositor.cpp) 的 `renderLoop()` 追到 `downloadPreview()`。

主纹理 `m_mainTex` 保存合成结果。渲染线程先用 `copyResource()` 将画面复制到 CPU 可读的中转纹理 `m_previewStagingTex`，再调用 `mapRead()`。映射成功后，`Map` 提供本次可读的地址和行距，`mapRead()` 随即执行下面的回调代码。

```cpp
QImage img((uchar const*)map.pData, safeW, safeH, map.RowPitch, QImage::Format_ARGB32);
QImage deepCopy = img.copy();
emit frameReady(deepCopy);
```

第一行把行距交给 Qt，Qt 就知道每行从哪里开始。此时 `img` 借用映射内存。回调返回后，`mapRead()` 调用 `Unmap()`，本次借用到此结束。

在 [ScreenWindow.cpp](../../UI/Screen/ScreenWindow.cpp) 中，`SceneCompositor` 是窗口的子对象，两个对象都属于界面线程。**实际执行 `emit frameReady(deepCopy)` 的是渲染线程。** 它在 `renderLoop()` 中调用 `downloadPreview()`，并在映射回调里发出信号。

编辑器用 `Qt::QueuedConnection` 接收这个信号。和单元 02 的排队连接一样，接收回调要等事件循环处理。渲染线程发出信号后可以继续执行，等界面线程处理这一帧时，映射可能已经解除。

- `QImage alias = img;` 让两份图像暂时共享像素。只把这样的副本放进队列，仍依赖原来的映射地址。
- `QImage deepCopy = img.copy();` 在映射有效期间复制像素。即使界面稍后才处理信号，也能读到这一帧。

### 3. 持有纹理引用能保住这帧像素吗？

在 ENET 中，复制待发送的字节和共享发送缓冲区有不同的效果。读 [SceneCompositor.h](../../Core/SceneCompositor.h) 中的 `ComPtr<ID3D11Texture2D>` 时，也要分清共享对象和复制数据。

COM 是 Windows 的组件对象模型。这里的 `ID3D11Texture2D` 是操作二维纹理的接口，`ComPtr` 帮你管理接口引用。`AddRef()` 增加一份引用，`Release()` 归还一份。假设 `first` 已持有纹理，依次执行下面三行。

```cpp
ID3D11Texture2D* borrowed = first.Get();
ComPtr<ID3D11Texture2D> keep = first;
first.Reset();
```

`Get()` 只借出指针，不能为这次借用单独调用 `Release()`。复制 `ComPtr` 时，`keep` 取得独立的引用。`first.Reset()` 归还自己的引用并置空后，`keep` 仍能访问同一张纹理。

回到 `DX11Context.cpp`，对比两种返回纹理的写法。

| 函数 | 创建的引用先交给谁 | 调用方持有的引用从哪里来 |
| --- | --- | --- |
| `createOffscreenCanvas()` | `&texture` 接收结果，局部 `ComPtr` 持有引用 | `*tex = texture.Get()` 写出指针，再用 `AddRef()` 为 `m_mainTex` 增加一份引用 |
| `createStagingTexture()` | `tex` 直接指向调用方提供的输出位置 | `m_previewStagingTex` 直接接收创建时取得的引用 |

**`ComPtr` 保持纹理对象存活，`Map` 和 `Unmap` 限定像素地址的有效期，`img.copy()` 保存这一帧的像素。** 即使纹理一直存在，下一次映射时里面也可能已经是另一帧。

## 四、实践验证

运行文末的离线脚本。它把同一组像素分别按 12 字节和 16 字节的行距放入源数组 `src`。先看正常情况下四个变量怎样取得像素。

| 变量 | 像素来自哪里 |
| --- | --- |
| `view` | 用 `src` 的地址和行距构造的 `QImage`，直接读取源数组 |
| `alias` | `view` 的普通副本，和 `view` 共享像素 |
| `saved` | 通过 `view.copy()` 保存的独立图像 |
| `dst` | 指向逐行复制后的像素缓冲区，各行紧密排列，行尾没有填充 |

脚本把 `src` 中左下角像素的红色分量从 31 改成 77。先预测哪些值会跟着变，再对照输出。

| 操作 | 要观察的结果 | 原因 |
| --- | --- | --- |
| 行距为 12 | `src[14]=31`，`dst[10]=31` | 源和目标的第二行分别从偏移 12 和 8 开始 |
| 行距为 16，重新摆放两行 | `src[18]=31`，`dst[10]=31` | 只有源的行距变了 |
| 执行 `first.Reset()` | `firstEmpty=1`，`keepBytes=16` | `keep` 仍持有存放四个像素的缓冲区 |
| 改写源数组 | `view=77 alias=77 saved=31 dst[10]=31` | `view` 和 `alias` 读到新值，`saved` 和 `dst` 保留复制时的值 |

脚本最后故意引入两种错误。`WrongPitch` 把源行距误写成 8，导致 `dst[10]=99`。`ShallowCopy` 把 `view.copy()` 换成普通复制，导致 `saved=77`。只有正常结果正确、两种错误也都被检出时，才会打印 `All checks passed`。

实验使用真实的 COM 对象 `ID3DBlob` 存放目标字节，用 CPU 数组模拟映射内存。它能验证行距、图像复制和引用管理，没有创建 D3D11 设备或执行实际的纹理映射。

## 五、学习检验

1. 一张宽 3 像素的 BGRA 图，源行距为 16。像素 `(2, 1)` 的红色分量在源图和紧密排列的目标图里分别位于哪个字节偏移？
2. 界面偶尔显示下一帧的内容。发送前给 `m_previewStagingTex` 多留一份 `ComPtr` 引用，能保证这一帧不变吗？
3. 两个创建函数都有 `ID3D11Texture2D** tex` 参数，如何判断是否需要额外调用 `AddRef()`？

**参考答案**

1. 源偏移为 `16 + 2 × 4 + 2 = 26`。目标行距为 12，目标偏移为 `12 + 2 × 4 + 2 = 22`。
2. 不能。保留引用不会延长映射时间，也不会阻止下一帧覆盖纹理。要在回调返回前复制像素，再发送独立图像。
3. 看创建时的引用交给了谁。调用方直接接收新引用时已经持有它。若局部智能指针仍持有原引用，只用 `Get()` 写出地址，就要为调用方另取一份引用。

## 选读　离线实验脚本

打开 **x64 开发者 PowerShell**，复制下面的完整脚本运行。需要 MSVC、Windows SDK 和 Qt 6 MSVC x64 套件的 Core、Gui 调试库。脚本优先使用 `$qt`，其次读取 `QTDIR`，都未设置时再提示输入套件根目录。源文件和编译产物放在新建的临时目录里。

先读 `check()` 中的 `Mode::Normal` 分支。第一次复制给每行加上填充，`packRows()` 再逐行跳过填充。`WrongPitch` 和 `ShallowCopy` 各自只改一个条件。

```powershell
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { throw '请使用 x64 开发者 PowerShell' }
if (-not $qt) { $qt = $env:QTDIR }
if (-not $qt) { $qt = Read-Host '输入 Qt 6 的 MSVC x64 套件根目录' }
foreach ($file in 'include/QtGui/QImage', 'lib/Qt6Cored.lib', 'lib/Qt6Guid.lib',
                  'bin/Qt6Cored.dll', 'bin/Qt6Guid.dll') {
    if (-not (Test-Path -LiteralPath "$qt/$file")) { throw "请核对 Qt 套件，找不到 $file" }
}
$qt = (Resolve-Path -LiteralPath $qt).Path
$lab = Join-Path $env:TEMP ("CourseStudio-05-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null
@'
#include <QImage>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
using Microsoft::WRL::ComPtr;
constexpr int w = 2, h = 2, rowBytes = w * 4;
enum class Mode { Normal, WrongPitch, ShallowCopy };

HRESULT packRows(const uchar* src, int pitch, ID3DBlob** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    ComPtr<ID3DBlob> local;
    HRESULT hr = D3DCreateBlob(rowBytes * h, local.GetAddressOf());
    if (FAILED(hr)) return hr;
    auto* dst = static_cast<uchar*>(local->GetBufferPointer());
    for (int y = 0; y < h; ++y)
        std::memcpy(dst + y * rowBytes, src + y * pitch, rowBytes);

    *out = local.Get();
    local->AddRef();
    return S_OK;
}

int check(int pitch, Mode mode = Mode::Normal)
{
    constexpr uchar pixels[] = {
         1,  2,  3, 255,   4,  5,  6, 255,
        11, 21, 31, 255,  12, 22, 32, 255
    };
    alignas(4) uchar src[16 * h];
    if (pitch < rowBytes || pitch > 16 || pitch % 4 != 0) return 1;
    std::memset(src, 99, sizeof(src));
    for (int y = 0; y < h; ++y)
        std::memcpy(src + y * pitch, pixels + y * rowBytes, rowBytes);

    const uchar* readOnly = src;
    const QImage view(readOnly, w, h, pitch, QImage::Format_ARGB32);
    const QImage alias = view;
    const QImage saved = (mode == Mode::ShallowCopy) ? view : view.copy();
    if (view.isNull() || saved.isNull() || view.bytesPerLine() != pitch) return 2;

    QImage probe(readOnly, w, h, pitch, QImage::Format_ARGB32);
    const bool sharedBefore = (probe.constBits() == src);
    uchar* writable = probe.bits();
    const bool sharedAfter = (writable == src);
    if (!writable || !sharedBefore || sharedAfter) return 7;

    ComPtr<ID3DBlob> first;
    const int readPitch = (mode == Mode::WrongPitch) ? rowBytes : pitch;
    if (FAILED(packRows(src, readPitch, first.GetAddressOf()))) return 3;
    auto* borrowed = first.Get();
    ComPtr<ID3DBlob> keep = first;
    const bool same = (borrowed == keep.Get());
    first.Reset();
    if (!same || first || !keep || keep->GetBufferSize() != sizeof(pixels)) return 4;
    const auto* dst = static_cast<const uchar*>(keep->GetBufferPointer());
    if (std::memcmp(dst, pixels, sizeof(pixels)) != 0) {
        std::printf("pitch=%d readPitch=%d dst[10]=%d expected=%d\n",
                    pitch, readPitch, dst[10], pixels[10]);
        if (mode == Mode::WrongPitch && dst[10] != 99) return 8;
        return 5;
    }

    const int red = pitch + 2;
    if (mode == Mode::Normal) {
        std::printf("pitch=%d src[%d]=%d src[10]=%d dst[10]=%d\n",
                    pitch, red, src[red], src[10], dst[10]);
        std::printf("same=%d firstEmpty=%d keepBytes=%zu\n",
                    same, first.Get() == nullptr, keep->GetBufferSize());
    }

    src[red] = 77;
    const int viewRed = qRed(view.pixel(0, 1));
    const int aliasRed = qRed(alias.pixel(0, 1));
    const int savedRed = qRed(saved.pixel(0, 1));
    const int probeRed = qRed(probe.pixel(0, 1));
    std::printf("after edit  view=%d alias=%d saved=%d dst[10]=%d\n",
                viewRed, aliasRed, savedRed, dst[10]);
    if (mode == Mode::Normal)
        std::printf("probe  sharedBefore=%d sharedAfter=%d red=%d\n",
                    sharedBefore, sharedAfter, probeRed);
    if (probeRed != 31) return 7;
    if (mode == Mode::ShallowCopy && savedRed != 77) return 9;
    if (viewRed != 77 || aliasRed != 77 || savedRed != 31 || dst[10] != 31) return 6;
    return 0;
}

int main()
{
    if (int rc = check(12)) return rc;
    if (int rc = check(16)) return rc;

    std::puts("WrongPitch");
    if (check(12, Mode::WrongPitch) != 5) return 8;
    std::puts("ShallowCopy");
    if (check(12, Mode::ShallowCopy) != 6) return 9;
    std::puts("All checks passed");
    return 0;
}
'@ | Set-Content -LiteralPath "$lab/pixels.cpp" -Encoding UTF8

$oldPath = $env:Path
Push-Location -LiteralPath $lab
try {
    $env:Path = "$qt/bin;$oldPath"
    $inc = @("-I$qt/include", "-I$qt/include/QtCore", "-I$qt/include/QtGui")
    $libs = @("$qt/lib/Qt6Cored.lib", "$qt/lib/Qt6Guid.lib", 'd3dcompiler.lib')
    cl.exe /nologo /std:c++20 /Zc:__cplusplus /permissive- /EHsc /utf-8 /MDd @inc pixels.cpp @libs /Fe:pixels.exe
    if ($LASTEXITCODE -ne 0) { throw '编译失败，请检查上方错误' }
    & "$lab/pixels.exe"
    if ($LASTEXITCODE -ne 0) { throw "实验未通过，退出码 $LASTEXITCODE" }
    "实验目录 $lab"
} finally {
    Pop-Location
    $env:Path = $oldPath
}
```

输出里的 `probe` 专门演示一个调试细节。它用只读的 `const uchar*` 构造。调用 `probe.constBits()` 时仍共享源数组，调用可写版本的 `probe.bits()` 后，Qt 会先复制像素，因此 `sharedBefore=1`、`sharedAfter=0`。只想查看地址时，用 `constBits()` 或 `constScanLine(y)`。

### 实验未通过时再查

| 退出码 | 最先检查的地方 |
| ---: | --- |
| 1 | 本例给每行最多预留 16 字节，行距至少为 8，且按 4 字节对齐 |
| 2 | `QImage` 是否创建成功，实际的 `bytesPerLine()` 是否等于传入的行距 |
| 3 | `D3DCreateBlob()` 是否成功 |
| 4 | 复制后的两个接口地址是否相同，`keep` 能否取得 16 字节的缓冲区 |
| 5 | 逐行复制的 16 字节与原始像素是否完全一致 |
| 6 | 改写源数组后，普通副本和独立副本读到的红色是否符合预期 |
| 7 | `probe` 是否用只读地址构造，调用可写的 `bits()` 后是否有独立存储 |
| 8 | `WrongPitch` 是否使用了错误的步长 8，并被 `memcmp` 检出 |
| 9 | `ShallowCopy` 是否让 `saved` 与 `view` 共享像素，并检出了颜色变化 |

### 编辑器预览不更新时再查

| 顺序 | 检查位置 | 怎样判断 |
| ---: | --- | --- |
| 1 | `renderLoop()` | 看 `m_renderList` 是否为空。从有内容变成空场景时，程序会发送一张空图清屏，随后跳过本轮绘制 |
| 2 | `downloadPreview()` | `s_previewLimiter` 启动或重启后未满 33 毫秒，会跳过本次预览。第一次进入时通常会直接返回 |
| 3 | 主纹理和中转纹理 | `m_mainTex`、`m_previewStagingTex` 都应有效，`safeW` 和 `safeH` 都应大于 0 |
| 4 | `mapRead()` | 查看 `Map` 的返回值 `hr`。映射成功才会进入回调，回调还会检查 `map.pData` |
| 5 | `frameReady` 发出前 | 检查 `img` 和 `deepCopy` 是否非空，核对尺寸和一个已知像素 |
| 6 | 界面线程 | 在 `ScreenWindow.cpp` 的接收回调中确认收到了非空图像，再到 [CanvasView.cpp](../../UI/Screen/CanvasView.cpp) 的 `updateBackgroundImage()` 确认是否执行到 `m_pendingFrame = img` |
