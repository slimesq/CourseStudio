# 单元 23　PCM 格式与双路音频采集

**专题六　音视频与 FFmpeg**　·　**P0 核心必学**　·　**首轮建议 2～3 小时**

## 一、要解决什么问题

假设麦克风和系统声音各送来一包 20 毫秒的 PCM，都是 48 kHz、双声道。麦克风输入为 16 位有符号整数（S16），系统声音输入为 32 位浮点数（Float32）。

1. **麦克风输入只有 3840 字节，为什么两个采集器最后都发出了 7680 字节？**
2. **如果转换后的两包 PCM 逐字节相同，录制器怎么区分音源？**

先看 [WasapiCapturer.cpp](../../Core/WasapiCapturer.cpp) 怎样处理一包 PCM，再看 [LiveController.cpp](../../UI/Live/LiveController.cpp) 在哪里给它加上音源编号。文末用合成数据验证，不需要麦克风或录音权限。

## 二、核心知识

### 1. 两路音源和双声道有什么区别？

麦克风和系统声音是**两路音源**。本例中，每路都有左右两个声道，采样值按 ECloudAssistant 中的交错方式排列为 `L0, R0, L1, R1, …`。

对一路音源来说，同一时刻各声道的采样值合起来就是一个**采样帧**。例如 `L0` 和 `R0` 组成第一帧，`L1` 和 `R1` 组成第二帧。

| 本例要计算的量 | 算法 | 结果 |
| --- | --- | ---: |
| 每路的采样帧数 | 48000 帧/秒 × 0.020 秒 | 960 帧 |
| 每路的采样值总数 | 960 帧 × 2 声道 | 1920 个 |
| 麦克风的 S16 输入 | 1920 × 2 字节 | 3840 字节 |
| 系统声音的 Float32 输入 | 1920 × 4 字节 | 7680 字节 |

**计算时长用采样帧数，计算数据量用采样值总数。** 左右声道同时播放，若把 1920 个采样值当作 1920 帧，就会把 20 毫秒误算成 40 毫秒。

### 2. 两个采集器怎样选择设备？

ECloudAssistant 采集系统声音时会请求 16 位 PCM。CourseStudio 的 `startAudioMonitoring()` 启动两个 `WasapiCapturer`，各自在采集线程里调用 `initCapture()`。

| 采集器 | `setDevice()` 指定的类型 | 端点类型 | 采集内容 |
| --- | --- | --- | --- |
| `m_micCapturer` | `Microphone` | `eCapture` | 麦克风输入 |
| `m_sysCapturer` | `SystemLoopback` | `eRender` | 该播放设备正在播放的声音 |

两次 `setDevice()` 都传入空 ID，使用相应的默认设备。系统声音这一路还设置 `AUDCLNT_STREAMFLAGS_LOOPBACK`，通过[回环采集](https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording)读取送往该播放设备的声音。

两路都用 WASAPI 共享模式，各自通过 `GetMixFormat()` 取得混音格式。查看两份 `m_mixFormat`，就能核对实际采样率、声道数和采样格式是否相同。

## 三、项目源码分析

### 1. 为什么麦克风数据的字节数翻倍了？

在 `WasapiCapturer::run()` 中，`GetNextPacketSize()` 先检查有没有包。[GetBuffer()](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudiocaptureclient-getbuffer) 的返回值 `HRESULT` 表示调用结果。本包有多少个采样帧，要看它写入的输出参数 `numFramesAvailable`。

本例的 960 是一包 20 毫秒音频的采样帧数。ECloudAssistant 示例中的 1024 是 AAC 编码器每次读取的采样帧数。设备无须按 1024 帧分包。

先看**输入**。PCM 的 [nBlockAlign](https://learn.microsoft.com/en-us/windows/win32/api/mmreg/ns-mmreg-waveformatex) 表示一个采样帧的字节数，已经包含所有声道。麦克风输入占 `numFramesAvailable × nBlockAlign = 960 × 4 = 3840` 字节。

再看**输出**。找到 `run()` 中计算 `bytesNeeded` 的一行。

```cpp
int bytesNeeded = numFramesAvailable * m_mixFormat->nChannels * sizeof(float);
```

两个采集器都按交错 Float32 分配空间，本例每帧占 `2 × 4 = 8` 字节。以第一帧为例，两路的处理方式如下。

| 输入 | `run()` 的处理 | 输出的左右采样值 |
| --- | --- | --- |
| S16，`(16384, -8192)` | 每个值除以 32768 | `(0.5, -0.25)` |
| Float32，`(0.5, -0.25)` | 直接复制 | `(0.5, -0.25)` |

麦克风每个采样值从 2 字节变成 4 字节，系统声音原本就是 Float32。两包输出都是 `960 × 8 = 7680` 字节。**这一步保留了原来的采样率、声道数和时长。**

32 位输入也可能是整数。当前代码直接复制 32 位的 `WAVE_FORMAT_EXTENSIBLE` 数据。遇到这种格式，先检查 [SubFormat](https://learn.microsoft.com/en-us/windows/win32/api/mmreg/ns-mmreg-waveformatextensible)，确认采样值确实是浮点数。

### 2. 归还设备缓冲区后，为什么还能读到 PCM？

`pData` 指向设备缓冲区。调用 [ReleaseBuffer()](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudiocaptureclient-releasebuffer) 后就不能再读这个指针。采集器先把 PCM 写入自己持有的 `QByteArray floatData`，再发出两个信号，最后归还设备缓冲区。

```cpp
emit volumeLevelChanged(rms);
emit audioDataReady(floatData, m_mixFormat->nSamplesPerSec, m_mixFormat->nChannels);
```

第一个信号用来更新界面电平。第二个信号携带 PCM、采样率和声道数。跨线程时，Qt 把信号参数保存在[排队事件](https://doc.qt.io/qt-6/qobject.html#connect)中。接收端稍后处理的是 `QByteArray`，无需再访问 `pData`。

### 3. 信号没有音源编号，接收端怎么区分两路？

在 `LiveController` 构造函数里，先读下面代码的最后两行，再看回调捕获的 `sourceId`。

```cpp
auto forwardAudio = [this](WasapiCapturer* capturer, int sourceId) {
    connect(capturer, &WasapiCapturer::audioDataReady, this,
            [this, sourceId](QByteArray const& data, int rate, int channels) {
                onAudioDataReceived(sourceId, data, rate, channels);
            });
};
forwardAudio(m_micCapturer, AUDIO_SOURCE_MIC);
forwardAudio(m_sysCapturer, AUDIO_SOURCE_SYSTEM);
```

`forwardAudio()` 为每个采集器建立一条连接。回调按值捕获 `sourceId`，收到信号时把保存的编号和 PCM 一起传给 `onAudioDataReceived()`。

| 音源 | [WasapiCapturer.h](../../Core/WasapiCapturer.h) 中的设备类型 | [RecorderConfig.h](../../Record/RecorderConfig.h) 中的音源编号 |
| --- | --- | --- |
| 麦克风 | `Microphone = 0` | `AUDIO_SOURCE_MIC = 1` |
| 系统声音 | `SystemLoopback = 1` | `AUDIO_SOURCE_SYSTEM = 0` |

**两组编号恰好相反。** 设备类型用来选设备，`sourceId` 用来区分音源。直接把设备类型转成整数传给录制器，就会把两路标反。

## 四、实践验证

### 1. 跟到录制器，反推本包的采样帧数

`onAudioDataReceived()` 只有在 `m_isLiveRunning && m_recordController` 成立时，才会把 PCM 转给录制器。正常录制时，沿下面三步跟踪同一个 `sourceId`。

1. [RecordController.h](../../Record/RecordController.h) 中的 `addAudioData()` 把编号和 PCM 交给录制器。
2. [FFmpegRecorder.cpp](../../Record/FFmpegRecorder.cpp) 中的 `pushAudioData()` 检查录制状态，再调用 `m_audioDSP->pushData()`。
3. [FFmpegModules.h](../../Record/FFmpegModules.h) 中的 `AudioDSP::pushData()` 为已启用的音源计算输入采样帧数 `inSamples`。

在仓库根目录打开 PowerShell，运行下面的命令。把两处 `forwardAudio()` 和音源常量配对，再对照 `bytesNeeded` 和 `inSamples` 验算。

```powershell
git grep -n -E 'int bytesNeeded =|int inSamples =|forwardAudio\(m_|constexpr int AUDIO_SOURCE_' -- '*.cpp' '*.h'
```

```text
采集端  bytesNeeded = 960 × 2 × 4 = 7680 字节
接收端  inSamples   = 7680 ÷ (2 × 4) = 960 帧
时长                = 960 ÷ 48000 秒 = 20 毫秒
```

这里能反推时长，因为每个 Float32 采样值固定占 4 字节。ENET 的 `RtmpConnection::HandleAudio()` 处理 AAC 时，消息体里是编码后的数据，不能套用这个公式。

### 2. 给同一包麦克风数据加上静音标记

文末脚本生成两包输入，每包的 960 帧都与该包的第一帧相同。第三次沿用第一包的输入，只加上 `AUDCLNT_BUFFERFLAGS_SILENT`。先预测哪些值会变，再看实验结果。

| 输入 | 输入字节数 | `sourceId` | 输出字节数 | 输出的第一对采样值 |
| --- | ---: | ---: | ---: | --- |
| 麦克风 S16 | 3840 | 1 | 7680 | `(0.50, -0.25)` |
| 系统声音 Float32 | 7680 | 0 | 7680 | `(0.50, -0.25)` |
| 麦克风 S16，带静音标记 | 3840 | 1 | 7680 | `(0.00, 0.00)` |

- **比较前两包。** 转换后的 PCM 逐字节相同，回调仍能通过 `sourceId` 区分音源。
- **比较第一包和第三包。** 静音包保留了音源编号和 20 毫秒的时长，所有采样值都变成了 0。

**暂时没有包时**，`GetNextPacketSize()` 给出的 `packetLength` 为 0。`run()` 等待 5 毫秒再检查，本轮不会发出 PCM 信号。

## 五、学习检验

1. 某路输入是 44.1 kHz、单声道 S16，`numFramesAvailable` 为 441。输入和输出各有多少字节？时长是多少？
2. 收到 3840 字节的双声道 Float32 数据，采样率为 48 kHz，`sourceId = 0`。它来自哪一路？同样是 3840 字节，为什么这包音频的时长只有开头麦克风输入的一半？
3. 还没有开始录制，麦克风电平已经在跳动。这能说明 PCM 已经交给录制器了吗？

**参考答案**

1. 输入为 `441 × 2 = 882` 字节，输出为 `441 × 4 = 1764` 字节。时长都是 `441 ÷ 44100 = 0.01` 秒，即 10 毫秒。
2. 来自系统声音。双声道 Float32 每帧占 8 字节，`3840 ÷ 8 = 480` 帧，只够 10 毫秒。双声道 S16 每帧占 4 字节，同样的字节数能装 960 帧，即 20 毫秒。
3. 不能。[ScreenWindow.cpp](../../UI/Screen/ScreenWindow.cpp) 的 `startLiveCourse()` 可以提前启动音频监听。`volumeLevelChanged` 会更新电平，但只要 `m_isLiveRunning` 仍为假，PCM 就不会转给录制器。

## 选读　离线验证 PCM 转换和音源编号

需要 MSVC、Windows SDK 和带调试库的 Qt 6 MSVC x64 套件。在仓库根目录打开 **x64 开发者 PowerShell**，复制整个代码块运行。可先用 `$qt` 指定 Qt 套件根目录。未指定时，脚本依次检查 `CMakeUserPresets.json` 的 `local-dependencies` 预设和环境变量 `QTDIR`。

脚本在系统临时目录编译实验程序，从项目源码提取 PCM 转换、信号发送和 `forwardAudio()` 连接代码。工作线程送入合成数据，主线程等工作线程退出后再处理 Qt 事件。这样能检查 `floatData` 离开作用域后，回调能否收到完整的 PCM。

实验在测试用的 `onAudioDataReceived()` 处结束，不打开音频设备，也不启动录制器。脚本将输出缓冲区预填为非零值 `0x55`，这样静音分支漏掉任何一个字节，检查都会失败。

```powershell
if (-not (Test-Path -LiteralPath 'Core/WasapiCapturer.cpp')) { throw '请先切换到 CourseStudio 仓库根目录' }
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { throw '请使用 x64 开发者 PowerShell' }
if (-not $qt -and (Test-Path -LiteralPath 'CMakeUserPresets.json')) {
    $presets = Get-Content -LiteralPath 'CMakeUserPresets.json' -Raw -Encoding UTF8 | ConvertFrom-Json
    $qt = ($presets.configurePresets | Where-Object name -eq 'local-dependencies').cacheVariables.CMAKE_PREFIX_PATH
}
if (-not $qt) { $qt = $env:QTDIR }
if (-not $qt) { $qt = Read-Host '输入 Qt 6 的 MSVC x64 套件根目录' }
foreach ($file in 'bin/moc.exe', 'include/QtCore/QString', 'lib/Qt6Cored.lib', 'bin/Qt6Cored.dll') {
    if (-not (Test-Path -LiteralPath "$qt/$file")) { throw "请核对 Qt 套件，找不到 $file" }
}

$root = (Get-Location).Path
$lab = Join-Path $env:TEMP ("CourseStudio-23-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null

$src = Get-Content -LiteralPath 'Core/WasapiCapturer.cpp' -Raw -Encoding UTF8
$live = Get-Content -LiteralPath 'UI/Live/LiveController.cpp' -Raw -Encoding UTF8
$size = [regex]::Match($src, 'int bytesNeeded = [^;]+;').Value
$packet = [regex]::Match($src, '(?s)float\* outPtr = .*?emit audioDataReady\(.*?\);').Value
$route = [regex]::Match($live, '(?s)auto forwardAudio = .*?forwardAudio\(m_sysCapturer, .*?\);').Value
if (-not ($size -and $packet -and $route)) { throw '请检查采集和转发代码是否有变动' }
@($size, 'QByteArray floatData(bytesNeeded, char(0x55));', $packet) | Set-Content -LiteralPath "$lab/packet.inc" -Encoding UTF8
$route | Set-Content -LiteralPath "$lab/route.inc" -Encoding UTF8

@'
#include "WasapiCapturer.h"
#include "RecorderConfig.h"
#include <QCoreApplication>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

struct Input : WasapiCapturer {
    void feed(void* pData, WORD bits, DWORD flags = 0) {
        WAVEFORMATEX fmt{};
        fmt.nSamplesPerSec = 48000;
        fmt.nChannels = 2;
        fmt.wBitsPerSample = bits;
        fmt.nBlockAlign = WORD(fmt.nChannels * bits / 8);
        fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
        fmt.wFormatTag = bits == 16 ? WAVE_FORMAT_PCM : WAVE_FORMAT_IEEE_FLOAT;
        auto m_mixFormat = &fmt;
        UINT32 numFramesAvailable = 960;
        std::printf("input=%u ", numFramesAvailable * fmt.nBlockAlign);
        #include "packet.inc"
    }
};

struct Probe : QObject {
    Input mic, sys;
    int calls = 0, id = -1;
    bool formatOK = true;
    QByteArray pcm;

    Probe() {
        auto m_micCapturer = &mic;
        auto m_sysCapturer = &sys;
        #include "route.inc"
    }
    void onAudioDataReceived(int sourceId, const QByteArray& data, int rate, int channels) {
        ++calls;
        id = sourceId;
        pcm = data;
        float pair[2]{};
        if (pcm.size() >= 8) std::memcpy(pair, pcm.constData(), 8);
        std::printf("id=%d rate=%d channels=%d bytes=%d first=(%.2f,%.2f)\n",
                    id, rate, channels, int(pcm.size()), pair[0], pair[1]);
        if (rate != 48000 || channels != 2) formatOK = false;
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    Probe p;
    short s16[1920];
    float flt[1920];
    for (int i = 0; i < 1920; i += 2) {
        s16[i] = 16384;  s16[i+1] = -8192;
        flt[i] = 0.5f;   flt[i+1] = -0.25f;
    }
    QByteArray expected(reinterpret_cast<const char*>(flt), sizeof(flt));
    auto deliver = [&](Input& source, void* data, WORD bits, DWORD flags = 0) {
        const int before = p.calls;
        std::thread worker([&] { source.feed(data, bits, flags); });
        worker.join();
        if (p.calls != before) return false;
        QCoreApplication::processEvents();
        return p.calls == before + 1;
    };
    if (!deliver(p.mic, s16, 16)) return 5;
    if (p.id != AUDIO_SOURCE_MIC || p.pcm != expected) return 1;
    if (!deliver(p.sys, flt, 32)) return 5;
    if (p.id != AUDIO_SOURCE_SYSTEM || p.pcm != expected) return 2;
    if (!deliver(p.mic, s16, 16, AUDCLNT_BUFFERFLAGS_SILENT)) return 5;
    if (p.id != AUDIO_SOURCE_MIC || p.pcm != QByteArray(7680, 0)) return 3;
    if (!p.formatOK) return 4;
    std::puts("All checks passed");
}
'@ | Set-Content -LiteralPath "$lab/pcm.cpp" -Encoding UTF8

$oldPath = $env:Path
Push-Location -LiteralPath $lab
try {
    $env:Path = "$qt/bin;$oldPath"
    & "$qt/bin/moc.exe" "$root/Core/WasapiCapturer.h" -o moc_WasapiCapturer.cpp
    if ($LASTEXITCODE -ne 0) { throw 'moc 生成失败' }
    $inc = @("/I$root/Core", "/I$root/Record", "/I$qt/include", "/I$qt/include/QtCore")
    $libs = @("$qt/lib/Qt6Cored.lib", 'ole32.lib', 'uuid.lib', 'mmdevapi.lib')
    $flags = @('/nologo', '/std:c++20', '/EHsc', '/utf-8', '/permissive-', '/Zc:__cplusplus', '/MDd', '/D_CRT_SECURE_NO_WARNINGS')
    cl.exe @flags @inc pcm.cpp moc_WasapiCapturer.cpp "$root/Core/WasapiCapturer.cpp" @libs /Fe:pcm.exe
    if ($LASTEXITCODE -ne 0) { throw '编译失败，请检查上方错误' }
    & "$lab/pcm.exe"
    if ($LASTEXITCODE -ne 0) { throw "实验未通过，退出码 $LASTEXITCODE" }
    "实验目录 $lab"
} finally {
    Pop-Location
    $env:Path = $oldPath
}
```

把输出中的 `input`、`id`、`bytes` 和 `first` 与第四节的表格对照。`first` 只显示第一对采样值，程序会逐字节检查整包 PCM。看到 `All checks passed` 表示三次检查均通过。

| 退出码 | 优先检查 |
| --- | --- |
| 1 | 麦克风的音源编号、S16 转换和输出长度 |
| 2 | 系统声音的音源编号和 Float32 复制结果 |
| 3 | 静音包是否仍有 7680 字节，且全部为零 |
| 4 | 回调收到的采样率和声道数是否仍为 48000 和 2 |
| 5 | 工作线程退出时回调应尚未执行，主线程处理事件后应恰好收到一次回调 |
