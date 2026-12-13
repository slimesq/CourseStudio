# 单元 21　CUDA 基础与核函数计时

**专题五　OpenCV 与 CUDA**　·　**P2 按需深入**　·　**首轮建议 2～3 小时**

## 一、要解决什么问题

沿用单元 18 的 BGRA 像素 `(240, 10, 5, 200)`。上次用 OpenCV 把蓝、绿、红三个分量各加 20，写回位图后得到 `(255, 30, 25, 255)`。这次把同一个输入像素放在 33 × 17 图像的右下角，看看 CUDA 核函数如何处理它。

1. **哪个线程负责这个像素？写回后 Alpha 是 200 还是 255？**
2. **假设核函数只用 0.10 毫秒，把一帧图像交给 GPU 处理再取回，也只要 0.10 毫秒吗？**

本讲只看 [CudaKernels.cu](../../Cuda/CudaKernels.cu) 中的提亮实验。[CMakeLists.txt](../../CMakeLists.txt) 未将它编入主程序。普通 PowerShell 就能运行行距对照实验。文末的 GPU 计时实验可按设备条件选做。

## 二、核心知识

### 1. 处理一张图要启动多少个线程？

先看 `CudaKernels.cu` 里的 `launchEffectKernel()`。这个函数在 CPU 上运行，负责设置[核函数的启动参数](https://docs.nvidia.com/cuda/archive/12.6.3/cuda-c-programming-guide/index.html)。GPU 上的线程执行同一个核函数 `processEffectKernel()`，各自根据编号算出一个像素坐标。

```cpp
dim3 blockSize(32, 16);
dim3 gridSize((width + blockSize.x - 1) / blockSize.x,
              (height + blockSize.y - 1) / blockSize.y);

processEffectKernel<<<gridSize, blockSize, 0, stream>>>((uchar4*)d_surface, width, height, pitch);
```

- `blockSize` 指定一个**线程块**的大小。每块有 32 列、16 行，共 512 个线程。
- `gridSize` 指定**网格**中横向、纵向各有多少个块。宽高除不尽时向上取整，以覆盖右侧和下方的边缘。
- 启动核函数时，`<<<...>>>` 里先写网格大小，再写线程块大小。`0` 表示不额外申请动态共享内存，`stream` 指定任务提交到哪条 CUDA 流。

对 33 × 17 的图像，横向需要 `⌈33 ÷ 32⌉ = 2` 个块，纵向需要 `⌈17 ÷ 16⌉ = 2` 个块。块编号和像素坐标都从 0 开始。

| 块编号 | 负责的有效区域 | 有效线程数 |
| --- | --- | ---: |
| `(0, 0)` | 第 0～31 列，第 0～15 行 | 512 |
| `(1, 0)` | 最右一列的前 16 个像素 | 16 |
| `(0, 1)` | 最下一行的前 32 个像素 | 32 |
| `(1, 1)` | 右下角 `(32, 16)` | 1 |

总共启动 `4 × 512 = 2048` 个线程，其中 `33 × 17 = 561` 个线程负责有效像素。

### 2. 怎样从块内编号算出全图坐标？

以右下角的块 `(1, 1)` 为例。用块编号 `blockIdx` 的横、纵分量分别乘以块的宽和高（`blockDim.x`、`blockDim.y`），得到块的左上角坐标。再加上块内线程编号 `threadIdx`，就得到全图坐标。

```text
块 (1, 1)，块内线程 (0, 0)
x = 1 × 32 + 0 = 32
y = 1 × 16 + 0 = 16
```

这个线程恰好负责右下角的像素 `(32, 16)`。紧邻它的线程 `(1, 0)` 算出 `x = 33`，已经超出图像范围。

### 3. 怎样从像素坐标找到内存地址？

在 ECloudAssistant 的 `OpenGLRender::repaintTexYUV420P()` 中，`linesize[0]` 按字节计，`setRowLength()` 按像素计。Y 平面每个采样值占 1 字节，所以能直接传入 `linesize[0]`。这里的 `uchar4` 用 4 个字节保存一个 BGRA 像素，必须先换算单位。

假设行距 `pitch` 是 160 字节。每行有效像素占 `33 × 4 = 132` 字节，行尾还有 28 字节填充。相邻两行的起点相隔 `160 ÷ 4 = 40` 个 `uchar4` 元素。

```text
右下角的元素下标 = 16 × 40 + 32       = 672
右下角的字节偏移 = 16 × 160 + 32 × 4 = 2688
```

**`data[672]` 占用偏移 2688～2691 的四个字节。** 160 是本例设定的行距。实际分配显存时要使用分配函数返回的 `pitch`。

## 三、项目源码分析

### 1. 哪些线程会写入显存？

在 `CudaKernels.cu` 中找到带有 `__global__` 标记的 `processEffectKernel()`。下面摘出函数体，省略已注释的反色代码。

```cpp
int x = blockIdx.x * blockDim.x + threadIdx.x;
int y = blockIdx.y * blockDim.y + threadIdx.y;

if (x < width && y < height) {
    int offset = y * (pitch / 4) + x;
    uchar4 pixel = data[offset];
    pixel.x = min(255, pixel.x + 20);
    pixel.y = min(255, pixel.y + 20);
    pixel.z = min(255, pixel.z + 20);
    data[offset] = pixel;
}
```

`if` 限定了读写范围。右下角的块中只有线程 `(0, 0)` 通过检查。即使行尾还有空间，`x = 33` 的线程也不会写入。

`offset` 决定写入位置。`launchEffectKernel()` 把指针 `d_surface` 转成了 `uchar4*`，所以 `data[offset]` 按元素寻址。实验传入线性显存的起始地址，字节行距必须能被 4 整除。

### 2. 为什么 Alpha 保持 200？

单独的 `x`、`y` 表示像素在图中的位置。`pixel.x`、`pixel.y`、`pixel.z`、`pixel.w` 则依次保存 B、G、R、A 四个分量。

蓝色分量先按整数计算 `240 + 20 = 260`，再由 `min` 限制到 255。绿色变成 30，红色变成 25。`pixel.w` 保留原值，所以写回的是 **`(255, 30, 25, 200)`**。单元 18 的特效管理器先把 BGRA 转成 BGR，写回时才重新补上 Alpha 值 255。

### 3. 启动核函数后，怎样知道它用了多久？

在 ENET 中，`BufferWriter::Append()` 成功只说明数据已入队，之后还要由 `Send()` 写入套接字。同样，`launchEffectKernel()` 返回时，GPU 可能还没算完。在 CPU 端从调用开始计时，到函数返回就停止，只能测出这次调用经过了多久。

同一条 CUDA 流中的任务按提交顺序执行。文末实验把上传、提亮、下载放在同一条流里，用四个 [CUDA 事件](https://docs.nvidia.com/cuda/archive/12.6.3/cuda-runtime-api/group__CUDART__EVENT.html) 标记三段任务的边界。

```text
e[0] → 上传原图（CPU 到 GPU）→ e[1] → 提亮 → e[2] → 下载结果（GPU 到 CPU）→ e[3]
```

1. **记录事件。** `cudaEventRecord()` 把事件放入流中。GPU 执行到这里才记录时间。
2. **等待完成。** 启动核函数后用 `cudaGetLastError()` 检查错误。即使它报告成功，计算也可能还在进行。脚本用 `cudaEventSynchronize(e[3])` 等到下载结束。
3. **计算间隔。** 要测提亮这一段，调用 `cudaEventElapsedTime(&ms, e[1], e[2])`。两次事件记录之间的毫秒数会写入 `ms`。

## 四、实践验证

### 1. 忽略行尾填充会写错哪里？

在普通 PowerShell 中直接运行。脚本在 CPU 上逐个遍历网格覆盖的 64 × 32 个坐标，模拟边界判断和像素读写。两组的实际行距都是 160 字节，只改变计算下标时每跨一行跳过的元素数 `$step`。

- `step=40` 使用 `pitch ÷ 4`，计入行尾填充。
- `step=33` 故意使用图像宽度，忽略行尾填充。

每组都把测试像素放在偏移 2688 处，再把**第一行的首个填充字节** `$raw[132]` 设为 99。运行前先想一想，哪组会改动这个字节？

```powershell
$w = 33
$h = 17
$pitch = 160
$gx = [Math]::Ceiling($w / 32)
$gy = [Math]::Ceiling($h / 16)

foreach ($step in ($pitch / 4), $w) {
    $raw = [byte[]]::new($pitch * $h)
    ([byte[]](240,10,5,200)).CopyTo($raw, 2688)
    $raw[132] = 99
    $threads = 0
    $valid = 0

    for ($y = 0; $y -lt $gy * 16; $y++) {
        for ($x = 0; $x -lt $gx * 32; $x++) {
            $threads++
            if ($x -ge $w -or $y -ge $h) { continue }
            $valid++
            $offset = $y * $step + $x
            $i = 4 * $offset
            for ($c = 0; $c -lt 3; $c++) {
                $raw[$i + $c] = [Math]::Min(255, [int]$raw[$i + $c] + 20)
            }
        }
    }

    $bgra = $raw[2688..2691] -join ','
    "step=$step threads=$threads valid=$valid last=($bgra) padding=$($raw[132])"
    if ($threads -ne 2048 -or $valid -ne 561) { throw '核对网格大小和边界判断' }
    if ($step -eq 40 -and ($bgra -ne '255,30,25,200' -or $raw[132] -ne 99)) { throw '核对行距和提亮操作' }
    if ($step -eq 33 -and ($bgra -ne '240,10,5,200' -or $raw[132] -ne 119)) { throw '核对错误行距的对照结果' }
}
```

```text
step=40 threads=2048 valid=561 last=(255,30,25,200) padding=99
step=33 threads=2048 valid=561 last=(240,10,5,200) padding=119
```

**两组都处理了 561 个有效坐标，写入位置却不同。** 当 `step=40` 时，右下角像素被提亮，填充字节保持 99。当 `step=33` 时，第二行首像素 `(0, 1)` 的字节偏移被误算成 `1 × 33 × 4 = 132`。脚本把第一行的填充字节从 99 加到了 119，实际的第二行要到偏移 160 才开始。

`step=33` 时，写到的最大元素下标只有 `16 × 33 + 32 = 560`，没有到达右下角的 `data[672]`，所以 `last` 仍是原值。

### 2. 从计时结果判断时间花在哪里

以下是**假设的平均耗时**，单位为毫秒。上面的 PowerShell 脚本没有运行 GPU，无法产生这些读数。

```text
mean ms: upload=0.6000 kernel=0.1000 download=0.8000 total=1.5000
```

| 计时范围 | 事件区间 | 平均耗时 |
| --- | --- | ---: |
| 上传原图 | `e[0]` 到 `e[1]` | 0.60 毫秒 |
| 执行核函数 | `e[1]` 到 `e[2]` | 0.10 毫秒 |
| 下载结果 | `e[2]` 到 `e[3]` | 0.80 毫秒 |

如果输入和输出都在 CPU 内存中，就要算上两次传输。本例的传输耗时合计 1.40 毫秒，约占总耗时的 93%。在传输耗时不变的情况下，即使核函数耗时减半，`total` 也只会从 1.50 毫秒降到 1.45 毫秒。

`total` 是这条流上三段时间的总和。它不包括摄像头采集、内存分配和预览显示，不能直接当作整帧延迟。

## 五、学习检验

1. 换成一张 65 × 17 的 BGRA 图像，行距为 288 字节，线程块仍为 32 × 16。右下角由哪个块的哪个线程负责？对应的 `uchar4` 下标是多少？
2. 对最初的像素 `(240, 10, 5, 200)` 连续提亮两次，中间没有重新上传原图。第二次写回什么值？
3. 如果用 `e[0]` 和 `e[2]` 测核函数，按上面的示例会读到多少？怎样消除上传耗时的影响？

**参考答案**

1. 右下角坐标为 `(64, 16)`，由块 `(2, 1)` 内的线程 `(0, 0)` 负责。下标为 `16 × (288 ÷ 4) + 64 = 1216`。
2. `(255, 50, 45, 200)`。核函数原地写回，第二次取到的是第一次的结果。
3. 读到 `0.60 + 0.10 = 0.70` 毫秒。把开始事件换成上传后的 `e[1]`，结束事件仍用 `e[2]`，就得到 0.10 毫秒。

## 选读　用项目核函数实测耗时

编译需要 MSVC 和与其兼容的 CUDA 编译器 `nvcc`、头文件及运行库。实测还需要支持 CUDA 的 NVIDIA 显卡和兼容驱动。没有这些条件时，完成前面的 PowerShell 练习即可。

在 **CourseStudio 仓库根目录** 打开 x64 开发者 PowerShell，复制整个代码块运行。脚本优先读取 `CMakeUserPresets.json` 中 `local-dependencies` 预设的 `CUDA_NVCC_ROOT` 和 `CUDA_CUDART_ROOT`，缺少时使用 `CUDA_PATH`。

脚本在系统临时目录编译测试程序，直接包含仓库的 `CudaKernels.cu`，调用 `launchEffectKernel()`。无需启动主程序或连接摄像头。

- **输入。** 换用 1919 × 1080 的图像，宽度仍不能被 32 整除。右下角保留相同的测试像素。CPU 端用 `cudaMallocHost()` 分配页锁定内存，每行紧密排列 `1919 × 4 = 7676` 字节。
- **传输。** GPU 端用 `cudaMallocPitch()` 分配显存，返回实际行距 `pitch`。[cudaMemcpy2DAsync()](https://docs.nvidia.com/cuda/archive/12.6.3/cuda-runtime-api/group__CUDART__MEMORY.html) 按两端各自的行距换行，每行只复制 7676 个有效字节。
- **计时。** 先预热 5 轮，再取 50 轮的平均值。每轮都从 `src` 上传原图，下载到独立的 `dst`，避免反复提亮同一份结果。计时结束后，CPU 逐字节核对最后一轮的整张输出。

```powershell
if (-not (Test-Path -LiteralPath 'Cuda/CudaKernels.cu')) { throw '请先进入 CourseStudio 仓库根目录' }
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { throw '请使用 x64 开发者 PowerShell' }
$deps = $null
if (Test-Path -LiteralPath 'CMakeUserPresets.json') {
    $presets = Get-Content -LiteralPath 'CMakeUserPresets.json' -Raw -Encoding UTF8 | ConvertFrom-Json
    $deps = ($presets.configurePresets | Where-Object name -eq 'local-dependencies').cacheVariables
}
$cc = $deps.CUDA_NVCC_ROOT
$rt = $deps.CUDA_CUDART_ROOT
if (-not $cc) { $cc = $env:CUDA_PATH }
if (-not $rt) { $rt = $env:CUDA_PATH }
if (-not $cc -or -not $rt -or -not (Test-Path -LiteralPath "$cc/bin/nvcc.exe") -or
    -not (Test-Path -LiteralPath "$rt/include/cuda_runtime.h")) { throw '请检查 CUDA_PATH 或本机 CUDA 预设' }
$src = (Resolve-Path -LiteralPath 'Cuda').Path
$lab = Join-Path $env:TEMP ("CourseStudio-21-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null
@'
#include <cstdint>
#include <cstdio>
#include "CudaKernels.cu"

#define CHECK(call) do { \
    cudaError_t rc = (call); \
    if (rc != cudaSuccess) { \
        std::fprintf(stderr, "%s: %s\n", #call, cudaGetErrorString(rc)); \
        return 1; \
    } \
} while (0)

int main()
{
    int count = 0;
    cudaError_t status = cudaGetDeviceCount(&count);
    if (status == cudaErrorInsufficientDriver || status == cudaErrorNoDevice ||
        (status == cudaSuccess && count == 0)) {
        std::printf("SKIP GPU: %s\n", count == 0 && status == cudaSuccess
                    ? "no CUDA device" : cudaGetErrorString(status));
        return 0;
    }
    CHECK(status);

    constexpr int w = 1919, h = 1080, row = w * 4, bytes = row * h;
    unsigned char *src = nullptr, *dst = nullptr;
    void* dev = nullptr;
    size_t pitch = 0;
    CHECK(cudaMallocHost(&src, bytes));
    CHECK(cudaMallocHost(&dst, bytes));
    CHECK(cudaMallocPitch(&dev, &pitch, row, h));
    if (pitch % 4 != 0 || pitch > INT32_MAX || (h - 1) * (pitch / 4) + w - 1 > INT32_MAX) {
        std::fprintf(stderr, "Unsupported pitch or pixel index: pitch=%zu\n", pitch);
        return 2;
    }
    for (int i = 0; i < bytes; ++i) src[i] = (i * 13 + i / row) & 255;
    constexpr int last = bytes - 4;
    src[last] = 240; src[last+1] = 10; src[last+2] = 5; src[last+3] = 200;

    cudaStream_t stream = 0;
    cudaEvent_t e[4];
    for (auto& event : e) CHECK(cudaEventCreate(&event));
    constexpr int warmup = 5, rounds = 50;
    double sum[3]{};
    for (int i = -warmup; i < rounds; ++i) {
        CHECK(cudaEventRecord(e[0], stream));
        CHECK(cudaMemcpy2DAsync(dev, pitch, src, row, row, h, cudaMemcpyHostToDevice, stream));
        CHECK(cudaEventRecord(e[1], stream));
        launchEffectKernel(dev, w, h, int(pitch), stream);
        CHECK(cudaGetLastError());
        CHECK(cudaEventRecord(e[2], stream));
        CHECK(cudaMemcpy2DAsync(dst, row, dev, pitch, row, h, cudaMemcpyDeviceToHost, stream));
        CHECK(cudaEventRecord(e[3], stream));
        CHECK(cudaEventSynchronize(e[3]));
        if (i < 0) continue;
        for (int k = 0; k < 3; ++k) {
            float ms = 0;
            CHECK(cudaEventElapsedTime(&ms, e[k], e[k + 1]));
            sum[k] += ms;
        }
    }

    for (int i = 0; i < bytes; ++i) {
        int expected = src[i];
        if (i % 4 != 3) expected = expected > 235 ? 255 : expected + 20;
        if (dst[i] != expected) {
            std::fprintf(stderr, "byte=%d expected=%d got=%d\n", i, expected, dst[i]);
            return 3;
        }
    }
    std::printf("GPU OK row=%d pitch=%zu last=(%d,%d,%d,%d)\n",
                row, pitch, dst[last], dst[last+1], dst[last+2], dst[last+3]);
    std::printf("mean ms: upload=%.4f kernel=%.4f download=%.4f total=%.4f\n",
                sum[0]/rounds, sum[1]/rounds, sum[2]/rounds, (sum[0]+sum[1]+sum[2])/rounds);
    for (auto event : e) CHECK(cudaEventDestroy(event));
    CHECK(cudaFree(dev));
    CHECK(cudaFreeHost(dst));
    CHECK(cudaFreeHost(src));
}
'@ | Set-Content -LiteralPath "$lab/time.cu" -Encoding UTF8

Push-Location -LiteralPath $lab
try {
    & "$cc/bin/nvcc.exe" -std=c++17 -O2 -Xcompiler=/utf-8 "-I$src" "-I$rt/include" "-L$rt/lib/x64" time.cu -o time.exe
    if ($LASTEXITCODE) { throw '编译失败，请查看上方第一条错误' }
    & "$lab/time.exe"
    if ($LASTEXITCODE) { throw "实验失败，退出码 $LASTEXITCODE" }
} finally {
    Pop-Location
}
```

### 怎样判断实验是否完成？

| 输出 | 含义 |
| --- | --- |
| `GPU OK` 和 `mean ms` | 最后一轮的像素校验通过。`row` 应为 7676，`pitch` 可能更大，`last` 应为 `(255,30,25,200)` |
| `SKIP GPU` | 程序已编译并启动，当前没有可用的 CUDA 设备或兼容驱动，没有产生计时数据 |
| 退出码 1 | 根据报错的 CUDA 调用和错误说明定位问题 |
| 退出码 2 | 查看打印的 `pitch`。行距必须能被 4 整除，行距和最大像素下标都要能用 `int` 表示 |
| 退出码 3 | 查看首个不匹配的字节偏移 `byte`、预期值 `expected` 和实际值 `got` |

本机使用 MSVC 和 CUDA 12.6 编译通过，运行时得到 `SKIP GPU`。
