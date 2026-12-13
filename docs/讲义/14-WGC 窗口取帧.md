# 单元 14　WGC 窗口取帧

**专题四　画面合成与采集**　·　**P0 核心必学**　·　**首轮建议 2～3 小时**

## 一、要解决什么问题

单元 13 讲了怎样确认首帧到达。这一讲继续跟踪窗口采集回调，看看合成器最终拿到了哪张纹理。

假设同一个窗口源先后收到两张纹理 A 和 B，像素都是红色。下一次收到 A 时，像素已经变成绿色。**为什么两张红图要分别创建视图，绿色画面却能复用 A 原来的视图？**

文末用六轮回调验证这个问题。第 2、3 轮没取到帧，最后一轮取到了蓝色纹理 X，但创建视图失败。

```text
A 红色 → 空帧 → 空帧 → B 红色 → A 绿色 → X 蓝色
```

## 二、核心知识

### 1. 从采集帧到纹理

帧池在自己的工作线程上触发回调。打开 [WGCCapture.cpp](../../Core/WGCCapture.cpp) 的 `onFrameArrived()`，从 `TryGetNextFrame()` 开始读。

```text
TryGetNextFrame()
    ├─ 空帧 → 本次回调结束
    └─ 取得 Direct3D11CaptureFrame
          ↓ frame.Surface()
       WinRT 图面
          ↓ 通过 IDirect3DDxgiInterfaceAccess 调用 GetInterface()
       D3D11 纹理（ID3D11Texture2D）
          ↓ 按 texture.Get() 查找着色器资源视图（SRV）
          ├─ 命中   → 复用已有视图
          └─ 未命中 → 尝试创建视图
```

**空帧表示没有取到帧。** 一张全黑的画面也可以是有效帧。取得非空帧后，程序从图面查询底层纹理接口。只有 `GetInterface()` 成功、纹理和设备都有效，才会查找 SRV。这条路径没有把像素复制到 CPU。

### 2. 同一个窗口源为什么会有多个视图？

回忆 ECloudAssistant 的 `OpenGLRender::repaintTexYUV420P()`。`setData()` 能把新像素写进原来的纹理。判断能否复用视图时，先看程序用什么查缓存。

| 缓存 | 查找依据 | 查到什么 |
| --- | --- | --- |
| ENET 会话缓存（`RtmpServer::GetSession()`） | 流路径 `stream_path` | RTMP 会话 |
| 合成器使用的纹理池 [TexturePool.cpp](../../Core/TexturePool.cpp) | 来源标识 `sourceId` | 这个来源的纹理缓冲区 |
| [WGCCapture.h](../../Core/WGCCapture.h) 中的 `m_srvCache` | 纹理指针 `texture.Get()` | 这张纹理对应的 SRV |

A 和 B 来自同一个窗口源，在纹理池中共用一个 `sourceId`。但它们的纹理指针不同，所以窗口源可以分别缓存 A 和 B 的视图。**本讲的“重复纹理”指缓存命中。** 回调只查指针，无需比较像素。

## 三、项目源码分析

### 1. 回调怎样选择当前视图？

在 `onFrameArrived()` 中找到 `m_srvCache.find(texture.Get())`。回调在 `m_mutex` 保护下查找视图，把选中的视图保存在 `m_currentSRV` 中。下面省略了视图描述和日志细节，注意最后一行的位置。

```cpp
auto it = m_srvCache.find(texture.Get());
if (it != m_srvCache.end()) {
    m_currentSRV = it->second;
} else {
    // 省略描述符和 newSrv 的声明
    HRESULT createHr =
        m_d3dDevice->CreateShaderResourceView(texture.Get(), &desc, &newSrv);
    if (SUCCEEDED(createHr) && newSrv) {
        m_srvCache[texture.Get()] = newSrv;
        m_currentSRV = newSrv;
    } else {
        // 记录 WGC Create SRV Failed
    }
}
m_hasNewFrame = true;
```

| 本次回调 | 对当前视图的操作 | 对新帧标志的操作 |
| --- | --- | --- |
| 没取到帧 | 在查缓存前返回，保留原视图 | 不修改 |
| 找到重复纹理 | 从缓存中取出对应视图 | 设为 1 |
| 新纹理创建视图成功 | 缓存并选中新视图 | 设为 1 |
| 创建视图返回失败码 | 记录警告，保留原视图 | 仍设为 1 |

第 5 轮重新拿到 A 时，`it->second` 就是第 1 轮创建的视图。第 6 轮为 X 创建视图失败后，`m_currentSRV` 仍指向 A。**仅凭 `m_hasNewFrame` 为真，无法确认当前视图对应本次输入。**

### 2. 合成器何时清除新帧标志？

在 [SceneCompositor.cpp](../../Core/SceneCompositor.cpp) 的 `syncRenderNodes()` 中查找 `isDynamicSource`。这里列出了 `Video`，却没有列出 `ScreenCapture_WGC`。原因是 [SourceFactory.h](../../Model/SourceFactory.h) 用 `ScreenCapture_WGC` 选择采集实现，创建出的 `WGCCapture` 沿用 [IVideoSource.h](../../Core/IVideoSource.h) 中的默认类型 `Video`。

下面以 `renderLoop()` 中的一次正常交接为例，假设中途没有新回调插入。

1. 渲染线程检查 `hasNewFrame()`。标志为真时，调用 `getTextureHandle()` 取得 SRV。底层的 `getTexture()` 加锁读取当前视图，不清除标志。
2. 拿到 SRV 后，合成器通过 `GetResource()` 取得底层资源，再用 `res.As(&tex)` 查询二维纹理接口。
3. 只有 `tex` 非空时，合成器才会调用 `TexturePool::updateTexture()` 更新纹理池，随后调用 `markFrameProcessed()` 把标志清为 0。

### 3. 如果清除标志前又来了一帧呢？

ECloudAssistant 的 `pendingVideoFrame_` 和 `pendingFrame_` 各自只保留最新一帧。这里的 `m_currentSRV` 也只指向一个视图。假设渲染线程刚把 A 交给纹理池，B 就到了。

| 顺序 | 执行的操作 | 当前视图指向 | 新帧标志 |
| --- | --- | :---: | :---: |
| 1 | 采集回调选中 A | A | 1 |
| 2 | 渲染线程取出 A，更新纹理池 | A | 1 |
| 3 | 采集回调选中 B | B | 1 |
| 4 | 渲染线程完成 A 的处理，清除标志 | B | 0 |

此时窗口源的当前视图指向 B，纹理池里最新的仍是 A。如果下次检查前没有新回调，合成器就会跳过这次更新。

`std::atomic<bool>` 保证标志的单次读写具有原子性。读取视图和清除标志是两个独立操作，其他线程可以在中间更新视图。**标志只能取 0 或 1，无法记录帧数，也无法区分 A 和 B 的通知。**

## 四、实践验证

### 1. 对照六轮回调

文末脚本在同一线程上依次调用 `onFrameArrived()`，用可控输入代替 `TryGetNextFrame()` 的返回值。它验证回调的处理分支，不模拟上面的线程交错。

脚本自己创建并持有三张 1 × 1 纹理。A、B 都能创建 SRV。X 特意缺少[创建 SRV 所需的绑定标志](https://learn.microsoft.com/zh-cn/windows/win32/api/d3d11/nf-d3d11-id3d11device-createshaderresourceview) `D3D11_BIND_SHADER_RESOURCE`。第 2 轮沿用第 1 轮的标志，从第 3 轮起，每轮开始前主动调用 `markFrameProcessed()` 清除标志。

先预测两次空帧的结果，再对照本机输出。下面省略编译和项目日志。

- `path` 表示回调走到的分支，`flag` 表示回调前后的标志，`cache` 是 `m_srvCache` 的条目数。
- `view` 表示当前视图指向的纹理。脚本用 `GetResource()` 找到它，再调用 [DX11Context.cpp](../../Core/DX11Context.cpp) 的 `readTexture()`，通过中转纹理读回像素。`pixel` 的 R、G、B 分别表示红、绿、蓝。

```text
A-red   path=new   flag=0->1 cache=1 view=A pixel=R
empty   path=empty flag=1->1 cache=1 view=A pixel=R
empty   path=empty flag=0->0 cache=1 view=A pixel=R
B-red   path=new   flag=0->1 cache=2 view=B pixel=R
A-green path=hit   flag=0->1 cache=2 view=A pixel=G
X-blue  path=fail  flag=0->1 cache=2 view=A pixel=G
All checks passed
```

- **两次空帧。** 一次保留 1，一次保留 0。两轮的当前视图都指向 A。
- **以 `A-red` 为参照。** `B-red` 的颜色相同，纹理指针不同，因此新建了视图。`A-green` 的 SRV 指针与第一轮相同，读回的像素却已经变绿。
- **视图创建失败。** `X-blue` 会出现预期的 `WGC Create SRV Failed` 警告。标志变成 1，脚本仍从 A 读到绿色。

### 2. 真实采集时，还能读到原来的像素吗？

实验中，A 的内容由脚本控制，两次空帧期间没有改写 A。真实 WGC 采集的缓冲区由帧池管理。**缓存 SRV 只能保留视图，不能保证保留当时的像素。**

当前实现把视图保存在窗口源中，回调结束后仍可能使用它。按照[微软对采集帧生命周期的说明](https://learn.microsoft.com/zh-cn/windows/apps/develop/media-authoring-processing/screen-capture)，帧归还后不应继续持有底层图面的引用。若要在后续处理中保留这一帧，应在归还前把有效区域复制到自己管理的纹理中。

另一次独立测试用 WGC 采集了一个不断变换文字的窗口。12 次视图选择中，1 次新建，11 次命中缓存。单元 13 中帧池的参数 `2` 表示缓冲区数量，不能据此推算纹理出现的顺序。

### 3. 在主程序里怎样用断点判断？

按要确认的问题选择断点。停在赋值语句上时，先单步执行，再看变量的新值。

| 断点位置 | 在这里看什么 |
| --- | --- |
| `if (!frame)` | `frame` 是否为空 |
| `m_currentSRV = it->second` | 命中缓存，复用哪个视图 |
| `m_currentSRV = newSrv` | 新视图创建成功，上一行已将它写入缓存 |
| 输出 `WGC Create SRV Failed` 的日志语句 | 查看失败码 `createHr` 和原来的 `m_currentSRV` |
| `m_hasNewFrame = true` | 对照前面的分支，确认标志置位时选中了哪个视图 |
| `source->markFrameProcessed()` | 先看 `tex.Get()` 指向哪张纹理，再单步检查标志 |

`B-red` 和 `A-green` 都显示 `cache=2`。要区分新建和复用，看命中了哪条赋值语句。这里只统计窗口源创建的 SRV，合成器在 `renderToTexture()` 中创建的 `tempSRV` 另算。

## 五、学习检验

1. 同一个窗口源依次取得 A、B、A、B，缓存起初为空，期间没有清理，创建视图都成功。窗口源创建了几份 SRV？纹理池按几个 `sourceId` 查找？
2. 第一次取得纹理时，创建 SRV 失败。此时 `hasNewFrame()` 为真，合成器能把这张纹理交给纹理池吗？
3. 渲染线程已把 A 交给纹理池，B 在清除标志前到达。此后没有新回调。下次检查时，窗口源的当前视图和纹理池中的最新纹理分别指向谁？

**参考答案**

1. 创建两份 SRV，分别对应 A、B。它们来自同一个源，纹理池只用一个 `sourceId` 查找缓冲区。
2. 不能。首次创建失败时没有旧视图可用，`getTextureHandle()` 返回空指针，本轮会跳过纹理池更新和标志清除。
3. 窗口源已选中 B，纹理池中仍是 A。渲染线程处理完 A 后清除了标志，下一轮检查得到 0，就不会取走 B。

## 选读　离线实验脚本

在 **CourseStudio 仓库根目录** 打开 x64 开发者 PowerShell，复制整个代码块运行。需要 Windows SDK、支持 D3D11 功能级别 11_0 的设备与驱动、CMake 3.25 或更高版本、Ninja 和 Qt 6 MSVC x64 的 Core、Gui、Concurrent 调试库。脚本优先使用 `$qt`，其次读取 `QTDIR`，都未设置时会提示输入 Qt 套件根目录。

脚本在系统临时目录创建独立工程，只修改 `WGCCapture.h` 和 `WGCCapture.cpp` 的临时副本。隐藏窗口用于初始化 D3D11，脚本不启动 WGC 会话，也不采集桌面。`DX11Context::readTexture()` 只用于核对实验像素。

```powershell
if (-not (Test-Path -LiteralPath 'Core/WGCCapture.cpp')) { throw '请先进入 CourseStudio 仓库根目录' }
foreach ($cmd in 'cl.exe', 'cmake.exe', 'ninja.exe') {
    if (-not (Get-Command $cmd -ErrorAction SilentlyContinue)) { throw "找不到 $cmd" }
}
if (-not $qt) { $qt = $env:QTDIR }
if (-not $qt) { $qt = Read-Host '输入 Qt 6 的 MSVC x64 套件根目录' }
if (-not (Test-Path -LiteralPath "$qt/lib/cmake/Qt6/Qt6Config.cmake")) { throw '请核对 Qt 套件路径' }

$root = (Get-Location).Path.Replace('\','/')
$lab = Join-Path $env:TEMP ("CourseStudio-14-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null

# 只改临时副本。让 check() 调用原来的私有回调，并观察缓存大小。
$head = Get-Content -LiteralPath 'Core/WGCCapture.h' -Raw -Encoding UTF8
$key = 'bool start() override;'
if (-not $head.Contains($key)) { throw '请核对 WGCCapture.h' }
$head.Replace($key, "friend int check(HWND); $key") |
    Set-Content -LiteralPath "$lab/WGCCapture.h" -Encoding UTF8

$code = Get-Content -LiteralPath 'Core/WGCCapture.cpp' -Raw -Encoding UTF8
$hooks = @{
    'auto frame = sender.TryGetNextFrame();' = 'auto frame = labFrame;'
    'm_currentSRV = it->second;' = 'labPath = "hit"; m_currentSRV = it->second;'
    'm_currentSRV = newSrv;' = 'labPath = "new"; m_currentSRV = newSrv;'
    'LOG_WARN("WGC Create SRV Failed: "' = 'labPath = "fail"; LOG_WARN("WGC Create SRV Failed: "'
}
foreach ($line in $hooks.Keys) {
    if (-not $code.Contains($line)) { throw "请核对 WGCCapture.cpp 中的 $line" }
    $code = $code.Replace($line, $hooks[$line])
}
$code = $code -creplace 'if \(!frame\)\s+return;', 'if (!frame) { labPath = "empty"; return; }'
$code | Set-Content -LiteralPath "$lab/observed.inc" -Encoding UTF8

@'
cmake_minimum_required(VERSION 3.25)
project(Frames LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Concurrent)
add_executable(frames main.cpp "${R}/Core/VideoUtils.cpp"
    "${R}/Core/DX11Context.cpp" "${R}/UI/Utils/AppConfig.cpp")
foreach(dir IN ITEMS Core Model Record UI/Utils)
    target_include_directories(frames PRIVATE "${R}/${dir}")
endforeach()
target_compile_options(frames PRIVATE /utf-8 /permissive- /Zc:__cplusplus)
target_compile_definitions(frames PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(frames PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent
    windowsapp d3d11 dxgi d3dcompiler user32)
'@ | Set-Content -LiteralPath "$lab/CMakeLists.txt" -Encoding UTF8

@'
#include "WGCCapture.h"
#include <windows.graphics.directx.direct3d11.interop.h>
#include <QCoreApplication>
#include <cstdio>
#include <cstring>

using SurfaceType = winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface;
struct LabFrame {
    SurfaceType value{nullptr};
    explicit operator bool() const { return value != nullptr; }
    auto Surface() const { return value; }
} labFrame;
const char* labPath;
#include "observed.inc"

int check(HWND window)
{
    auto& dx = DX11Context::instance();
    if (!dx.init(window, 64, 64)) return 2;
    WGCCapture src;
    src.setTargetWindow(window, dx.device());

    D3D11_TEXTURE2D_DESC d{};
    d.Width = d.Height = d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    ComPtr<ID3D11Texture2D> a, b, x;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dx.device()->CreateTexture2D(&d, nullptr, &a)) ||
        FAILED(dx.device()->CreateTexture2D(&d, nullptr, &b))) return 3;
    d.BindFlags = D3D11_BIND_RENDER_TARGET; // X 缺少着色器资源绑定标志
    if (FAILED(dx.device()->CreateTexture2D(&d, nullptr, &x))) return 3;

    constexpr uint32_t R = 0xFFFF0000, G = 0xFF00FF00, B = 0xFF0000FF;
    struct Trial {
        const char* input;
        ID3D11Texture2D* tex;
        uint32_t color;
        const char* path;
        int before, after, count;
        char view, pixel;
    };
    const Trial cases[] = {
        {"A-red",   a.Get(), R, "new",   0,1,1, 'A','R'},
        {"empty",   nullptr, 0, "empty", 1,1,1, 'A','R'},
        {"empty",   nullptr, 0, "empty", 0,0,1, 'A','R'},
        {"B-red",   b.Get(), R, "new",   0,1,2, 'B','R'},
        {"A-green", a.Get(), G, "hit",   0,1,2, 'A','G'},
        {"X-blue",  x.Get(), B, "fail",  0,1,2, 'A','G'}
    };
    ComPtr<ID3D11ShaderResourceView> firstA;
    int step = 0;
    for (const auto& t : cases) {
        // 保留第 1 轮的标志给第 2 轮观察。第 3 轮起，每轮开始前主动清除。
        if (++step >= 3) src.markFrameProcessed();
        labFrame.value = nullptr;
        if (t.tex) {
            dx.context()->UpdateSubresource(t.tex, 0, nullptr, &t.color, 4, 0);
            ComPtr<IDXGISurface> surface;
            winrt::com_ptr<::IInspectable> wrapped;
            if (FAILED(t.tex->QueryInterface(IID_PPV_ARGS(&surface))) ||
                FAILED(CreateDirect3D11SurfaceFromDXGISurface(surface.Get(), wrapped.put()))) return 4;
            labFrame.value = wrapped.as<SurfaceType>();
        }

        int before = src.hasNewFrame();
        labPath = "unknown";
        src.onFrameArrived(nullptr, nullptr);
        auto srv = src.getTexture(dx.context());
        int after = src.hasNewFrame();
        int count = int(src.m_srvCache.size());
        if (!srv) return 5;

        // 从当前视图反查底层纹理，读回一个 BGRA 像素。
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> current;
        srv->GetResource(&resource);
        if (FAILED(resource.As(&current))) return 5;
        char view = current.Get() == a.Get() ? 'A' : current.Get() == b.Get() ? 'B' : 'X';
        if (!firstA) firstA = srv;
        if (view == 'A' && srv.Get() != firstA.Get()) return 6;
        int w = 0, h = 0;
        auto bytes = dx.readTexture(current.Get(), w, h);
        if (w != 1 || h != 1 || bytes.size() != 4) return 7;
        uint32_t value;
        std::memcpy(&value, bytes.data(), 4);
        char pixel = value == R ? 'R' : value == G ? 'G' : value == B ? 'B' : '?';
        std::printf("%-7s path=%-5s flag=%d->%d cache=%d view=%c pixel=%c\n",
                    t.input, labPath, before, after, count, view, pixel);
        if (std::strcmp(labPath, t.path) || before != t.before || after != t.after ||
            count != t.count || view != t.view || pixel != t.pixel) return 8;
    }
    std::puts("All checks passed");
    return 0;
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    winrt::init_apartment();
    HWND window = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW,
        0, 0, 64, 64, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    int result = window ? check(window) : 1;
    labFrame.value = nullptr;
    if (window) DestroyWindow(window);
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
    & "$lab/build/frames.exe"
    if ($LASTEXITCODE) { throw "实验未通过，退出码 $LASTEXITCODE" }
    "实验目录 $lab"
} finally {
    Pop-Location
    $env:Path = $oldPath
}
```

### 选做　让 X 也能创建视图

在复制到终端的脚本里，只把给 X 设置的 `d.BindFlags = D3D11_BIND_RENDER_TARGET;` 改为下面这一行。

```cpp
d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
```

保留原来的预期值，再次运行脚本。第 6 轮会输出 `path=new flag=0->1 cache=3 view=X pixel=B`。这次创建视图成功，脚本从 X 读到了蓝色像素。

**此时出现“实验未通过，退出码 8”符合预期。** 脚本仍按原来的失败分支检查第 6 轮，预期从 A 读到绿色。恢复 X 原来的绑定标志后，六轮检查就会再次通过。

### 运行结果与预期不符时

| 现象 | 先检查什么 |
| --- | --- |
| 返回 1、2 或 3 | 依次检查隐藏窗口、D3D11 初始化和三张纹理的创建 |
| 返回 4 | 检查纹理能否取得 `IDXGISurface` 接口并包装成 WinRT 图面 |
| 返回 5 | 检查当前视图是否为空，以及从视图取出的资源能否转为二维纹理 |
| 返回 6 | 再次选中 A 时，返回的视图与第一轮不同，检查缓存键和命中分支 |
| 返回 7 | 检查读回的图像是否为 1 × 1、共 4 字节 |
| 返回 8 | 从最后一行对照分支、标志、缓存大小、视图和像素。做过选做实验时，先恢复 X 的原始绑定标志 |
