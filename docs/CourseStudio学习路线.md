# CourseStudio 学习路线

<a id="core-study"></a>

## 一、学习目标

以一场课程直播为例，阅读 CourseStudio 源码，了解窗口画面、麦克风采集的人声和电脑播放的音乐如何进入本地录像和直播流。学完后，你应该能完成三项任务。

- **追踪处理流程。** 跟着一帧画面或一段声音，指出数据经过哪些线程和队列，说明音画同步发生在哪里。
- **计算音视频进度。** 把视频帧数和音频采样数分别换算成毫秒，判断何时需要丢帧或补帧。
- **定位故障。** 遇到画面跳动或声音缺失时，提出一个可能的原因，并说明怎样验证。

## 二、学习方法与时间安排

按单元编号学习，点击“源码文件”列的文件名打开代码。先试着口头回答问题，再看参考答案。有运行条件时，用断点、日志或回放验证判断。

**完整路线预计 151～249 小时。** 按 200 小时规划，每周学习 20 小时，约需 10 周。额外的环境排障时间另计。

表中用时按完整学习估算。已学完 ENET 和 ECloudAssistant 且开发环境就绪时，00～05 可按讲义的首轮建议安排，共 9.5～15.5 小时，无需与表中用时相加。

## 三、项目结构与音视频处理流程

程序从 [main.cpp](../main.cpp) 启动。`UI/` 处理界面操作，`Model/` 管理场景和素材。开播后，可以先分别跟踪画面和声音，再看它们如何一起写入文件或发往网络。

| 环节 | 主要目录 | 数据流向 |
| --- | --- | --- |
| 画面采集与合成 | `Core/`、`VFX/` | D3D11 把窗口和摄像头画面合成到同一张纹理上。Qt 预览使用其中的彩色画面，录制器接收转换后的 NV12 数据 |
| 声音采集与混音 | `Core/`、`Record/` | WASAPI 采集麦克风和系统声音。两路音频分别重采样、入队，再按开关和音量设置混合 |
| 编码与输出 | `Record/` | 录制器根据音画进度差调整视频帧，再编码音视频。发送线程从共享队列取包，写入文件、发往网络，或同时执行两项操作 |

<a id="learning-time"></a>
<a id="checkpoints"></a>

## 四、学习路线与专题验收

学习 C++ / Qt 音视频客户端开发时，可按以下优先级分配复习时间。

- **P0 核心必学**　能独立追踪数据、讲清线程之间如何协作，并用具体输入定位问题。
- **P1 重点掌握**　能找到源码入口，解释关键判断和设计取舍。
- **P2 按需深入**　能说明功能用途、运行条件和适用范围。

<a id="topic-1"></a>

### 专题一　工程与业务流程（11～20 小时）

从程序启动开始，了解登录、资料同步和权限查询的先后顺序。主程序收到 `loginCompleted` 信号后，才会创建并显示工作台，随后关闭登录窗口。

| 单元 | 学习主题 | 核心目标 | 源码文件 | 优先级 | 小时 |
| --- | --- | --- | --- | :---: | ---: |
| <a id="stage-0"></a>00 | 工程与构建基线 | 确认主程序的构建范围、依赖和启动入口 | [CMakeLists.txt](../CMakeLists.txt) | P1 | 3～6 |
| <a id="stage-1"></a>01 | HTTP、JSON 与 Token 基础 | 区分请求成功、响应有效和登录成功 | [AuthService.cpp](../Net/Http/AuthService.cpp) | P1 | 4～8 |
| <a id="stage-2"></a>02 | 登录、工作台与页面路由 | 梳理从资料同步到显示工作台的回调顺序 | [LoginWidget.cpp](../UI/Login/LoginWidget.cpp) | P1 | 4～6 |

**构建准备**　使用 Windows 上的 x64 MSVC 开发者终端，准备好 Windows SDK、CMake 3.25 或更高版本和 Ninja。在仓库根目录运行 `cmake --list-presets=all`，查看本机可用的配置和构建预设。

本机已配置依赖时，可使用 `local-msvc-debug`。如果只有 [CMakePresets.json](../CMakePresets.json) 提供的 `msvc-debug`，将下面两条命令中的预设名都换为 `msvc-debug`。首次配置时，按本机安装位置通过 `-D` 参数指定 `CMAKE_PREFIX_PATH`（Qt）、`OpenCV_DIR` 和 `FFMPEG_ROOT`。

```powershell
cmake --preset local-msvc-debug
cmake --build --preset local-msvc-debug --target CourseStudio
```

在构建目录的 `bin` 子目录中启动 `CourseStudio.exe`，确认登录页能正常显示。没有测试账号时，可以先按源码推演登录流程。

**重点源码**　在 [HttpManager.cpp](../Net/Http/HttpManager.cpp) 中找到 `apiResponse` 信号，查看 `AuthService::onApiResponse` 如何处理响应。再比较 `LoginWidget::onProfileSynced` 的成功和失败分支，看看程序何时查询权限，何时直接发出 `loginCompleted`。

**专题验收**

1. 主程序对操作系统、构建工具和第三方库有哪些要求？要编译 CUDA 核函数吗？
2. `/auth/login` 的响应只在 JSON 顶层提供 `access_token`，登录能成功吗？
3. 登录成功后，用户资料同步失败，还能进入工作台吗？

**参考答案**

1. 主程序要求 Windows、CMake 3.25 或更高版本和支持 C++20 的编译器。需要 Qt 6（含 WebEngineWidgets 和 OpenGLWidgets）、OpenCV 和 FFmpeg 开发包。CUDA 核函数不参与主程序构建。
2. 不能。两个分支都匹配 `/auth/login`。先执行的分支要求 `data.access_token` 非空，缺少这个字段就会发出 `loginFailed`。
3. 能。登录成功后，如果资料同步失败，`onProfileSynced` 会跳过权限查询，直接发出 `loginCompleted`。如果资料同步成功，程序会先查询权限，等 `onPermissionsSynced` 收到结果后再发出该信号。

<a id="topic-2"></a>

### 专题二　场景编辑与布局（11～17 小时）

图层决定素材显示在哪里、盖住谁。同一份素材可以被多个图层引用。移动其中一层，观察其他图层和素材引用是否随之改变。

| 单元 | 学习主题 | 核心目标 | 源码文件 | 优先级 | 小时 |
| --- | --- | --- | --- | :---: | ---: |
| <a id="stage-3"></a>03 | 二维坐标与图层基础 | 根据位置和层级判断图层遮挡 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P1 | 5～8 |
| <a id="stage-4"></a>04 | 场景编辑与布局持久化 | 区分图层标识、位置和共享素材 | [SceneItem.cpp](../UI/Screen/SceneItem.cpp) | P1 | 6～9 |

**重点源码**　从 [SceneManager.cpp](../Model/SceneManager.cpp) 的 `addAssetToScene` 追到 [Scene.cpp](../UI/Screen/Scene.cpp) 的 `addSource`。绘制顺序看 `syncRenderNodes`，保存字段看 `SceneItem::toJson`。

**专题验收**

1. 红、蓝两个不透明图层均为 100 × 100，左上角都在 `(0, 0)`，蓝层在上。交换层级，再把红层向右移 20 像素。哪部分蓝色仍然可见？
2. 另建两个共用同一图片源的图层。只把其中一层向右移 20 像素，比较移动前后的布局 JSON，哪些字段会变？

**参考答案**

1. 合成器按 `zOrder` 升序绘制。交换后红层在上，右移后蓝层露出左侧 20 列，即 `x = 0～19`。
2. 只有被移动图层的 `x` 增加 20。两个图层各自的 `itemUuid` 保持不变，`source.id` 仍然相同。

<a id="topic-3"></a>

### 专题三　D3D11 图形渲染（27～45 小时）

一行像素实际占用的内存可能比画面宽度对应的字节数更多。先学会按行距定位像素，再看纹理怎样参与绘制、混合和读回。

| 单元 | 学习主题 | 核心目标 | 源码文件 | 优先级 | 小时 |
| --- | --- | --- | --- | :---: | ---: |
| <a id="stage-5"></a>05 | 像素、图像内存与 COM 基础 | 按行距定位像素，说明谁持有纹理引用 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 6～10 |
| <a id="stage-6"></a>06 | D3D11 设备与离屏纹理 | 区分离屏纹理、两种视图和交换链 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 4～7 |
| <a id="stage-7"></a>07 | 离屏清色与纹理读回 | 在 CPU 端核对读回的清屏颜色 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P1 | 5～7 |
| <a id="stage-8"></a>08 | GPU 渲染管线与纹理采样 | 画出矩形顶点、两个三角形和纹理坐标 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 4～7 |
| <a id="stage-9"></a>09 | 透明度混合与行距核对 | 分别计算颜色和 Alpha，定位输出字节 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 4～7 |
| <a id="stage-10"></a>10 | NV12 与图像格式基础 | 算出 Y、UV 两个平面的大小和偏移 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P1 | 4～7 |

**重点源码**　在 [DX11Context.cpp](../Core/DX11Context.cpp) 中查看 `createOffscreenCanvas` 和 `renderQuad`。标出渲染目标视图（RTV）、着色器资源视图（SRV）和返回纹理引用时的 `AddRef`。

<a id="self-study"></a>

**专题验收**

1. **行距与读回（半小时试学）。** 一张 2 × 2 的 BGRA 图，每像素占 4 字节，每行末尾填充 4 字节。偏移从 0 开始，偏移 10 和 14 处的值分别为 99 和 31。第二行首个像素的红色分量是多少？对照 [DX11Context.cpp](../Core/DX11Context.cpp) 中 `readTexture` 的逐行复制逻辑，算出复制前后该分量的偏移。若源行距改成 16 字节，两个偏移分别是多少？
2. **颜色混合。** 将 Alpha 字节为 128 的纯红色叠在不透明纯蓝色上。红色未经预乘，按 `initShaders` 的混合设置，输出的 BGRA 值是多少？
3. **NV12 布局。** 一张 4 × 2 的 NV12 图，源行距为 8 字节。去掉填充前后，UV 平面的起始偏移分别是多少？

<details>
<summary>查看参考答案</summary>

1. BGRA 的红色分量在像素内的偏移是 2。源行距为 `2 × 4 + 4 = 12` 字节，第二行首个像素的红色分量在源偏移 14 处，值为 31。误用 8 字节行距会读到填充值 99。逐行复制时每行只取 8 字节，红色分量在目标偏移 10 处。源行距改为 16 后，源偏移变成 18，目标偏移仍为 10。
2. 红色贡献 128，蓝色保留 127，输出 Alpha 取源 Alpha，BGRA 约为 `(127, 0, 128, 128)`。
3. Y 平面有两行，源 UV 偏移为 `8 × 2 = 16`。去掉填充后，Y 占 8 字节、UV 占 4 字节，UV 偏移为 8。

</details>

**实测提示**　在 [SceneCompositor.cpp](../Core/SceneCompositor.cpp) 中找到 `downloadPreview`。预览非空场景时，在 `mapRead` 回调中比较 `map.RowPitch` 与 `safeW × 4`。正常预览不会调用上题的 `readTexture`。

<a id="topic-4"></a>

### 专题四　画面合成与采集（31～50 小时）

采集回调把新画面交给渲染线程。合成后的同一帧可以用于预览和录制，两条路径各有自己的处理条件。预览没有刷新时，怎样确认录制器是否收到了这一帧？

| 单元 | 学习主题 | 核心目标 | 源码文件 | 优先级 | 小时 |
| --- | --- | --- | --- | :---: | ---: |
| <a id="stage-11"></a>11 | 静态图片与图层合成 | 判断图片移动时能否复用已上传的纹理 | [ImageFileSource.cpp](../Core/ImageFileSource.cpp) | P1 | 5～8 |
| <a id="stage-12"></a>12 | 预览刷新与录制分流 | 找出预览和录制各自的读回位置 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P0 | 5～7 |
| <a id="stage-13"></a>13 | WinRT 基础与 WGC 采集会话 | 说明帧池、回调和会话的生命周期 | [WGCCapture.cpp](../Core/WGCCapture.cpp) | P1 | 4～6 |
| <a id="stage-14"></a>14 | WGC 窗口取帧 | 比较空帧、重复纹理和新纹理的处理方式 | [WGCCapture.cpp](../Core/WGCCapture.cpp) | P0 | 4～7 |
| <a id="stage-15"></a>15 | WinRT 摄像头采集 | 区分读取器启动和成功取得首帧 | [CameraCapture.cpp](../Core/CameraCapture.cpp) | P1 | 5～9 |
| <a id="stage-16"></a>16 | 采集回调与跨线程传帧 | 区分传递纹理引用和逐行复制像素 | [CameraCapture.cpp](../Core/CameraCapture.cpp) | P0 | 4～7 |
| <a id="stage-17"></a>17 | 纹理缓冲与资源释放 | 确认读到哪一帧，判断纹理何时释放 | [TexturePool.cpp](../Core/TexturePool.cpp) | P0 | 4～6 |

**重点源码**　窗口采集从 `WGCCapture::startSession` 读到 `onFrameArrived`，摄像头采集从 `CameraCapture::workerThreadFunc` 读到取帧回调。在 [SceneCompositor.cpp](../Core/SceneCompositor.cpp) 的 `renderLoop` 中，比较 `convertToYUVAndDownload` 与 `downloadPreview` 的调用顺序。

**专题验收**

1. 拖动静态图片时，如何判断是否重新上传了纹理？
2. 场景非空，处于 `LiveRunning` 模式，NV12 资源有效。进入 `downloadPreview` 时，预览计时器的读数为 20 毫秒。哪条路径会跳过这一帧？怎样确认录制端是否收到数据？
3. 已设置有效的窗口句柄和 D3D11 设备，但启动采集前窗口关闭了。程序会在哪里返回？如果会话已经启动，只是某次回调取到空帧，又会怎样？
4. 摄像头读取器启动成功，能否证明已取得首帧？什么条件下可以直接保存 GPU 纹理引用？
5. 渲染线程读取前，采集回调先后把 A、B 两帧写入同一个 CPU 缓冲区。读到哪一帧？容量为 2 的环形缓冲依次收到 A、B、C 后，`peek` 又会返回哪一帧？

**参考答案**

1. 在 `ImageFileSource::getTexture` 里统计创建纹理的次数。[SourceProxies.h](../Model/SourceProxies.h) 中的图片代理没有转发 [IVideoSource.h](../Core/IVideoSource.h) 定义的 `markFrameProcessed`。即使图片没变，内部更新标志也可能仍为真。
2. 计时器未满 33 毫秒，`downloadPreview` 直接返回。这时合成器已调用 NV12 转换和读回逻辑。可在 `downloadNV12ToCallback` 检查 `mapRead` 是否成功，再到录制器的 `pushNV12Frame` 确认数据是否入队。
3. 启动前窗口已关闭，`startSession` 中的 `IsWindow` 检查失败，程序在调用 `CreateForWindow` 前返回。会话启动后偶尔取到空帧时，只结束本次回调，仍可接收下一帧。
4. 启动成功后，`TryAcquireLatestFrame` 仍可能返回空。采集器的 `m_enableCvEffect` 为假且成功取得 GPU 纹理时才直接保存引用。仅关闭界面滤镜不能保证走这条路径。
5. CPU 缓冲区读到 B。环形缓冲保留 B、C，返回最新的 C。移除来源后，其他模块持有的 `ComPtr` 仍能延长纹理寿命。

<a id="topic-5"></a>

### 专题五　OpenCV 与 CUDA（21～35 小时）

人脸检测使用缩小后的图像，贴纸却要画在原图上。先把坐标换算回原图，再用双眼的位置计算贴纸的大小和中心。没有摄像头或模型时，也可以用题中的数据手算。

| 单元 | 学习主题 | 核心目标 | 源码文件 | 优先级 | 小时 |
| --- | --- | --- | --- | :---: | ---: |
| <a id="stage-18"></a>18 | OpenCV 图像处理基础 | 追踪像素共享、颜色转换和写回 | [VideoEffectSystem.cpp](../VFX/VideoEffectSystem.cpp) | P2 | 4～6 |
| <a id="stage-19"></a>19 | YuNet 人脸检测与坐标映射 | 将人脸框和眼部关键点还原到原图 | [FaceTracker.cpp](../VFX/FaceTracker.cpp) | P2 | 3～6 |
| <a id="stage-20"></a>20 | 摄像头实时特效接入 | 根据眼距和中点计算贴纸宽度与位置 | [StickerEffect.cpp](../VFX/StickerEffect.cpp) | P2 | 4～7 |
| <a id="stage-21"></a>21 | CUDA 基础与核函数计时 | 手算提亮结果，区分传输和计算耗时 | [CudaKernels.cu](../Cuda/CudaKernels.cu) | P2 | 7～11 |
| <a id="stage-22"></a>22 | CUDA 实验与主程序的 NV12 路径 | 确认主程序实际调用的格式转换函数 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P2 | 3～5 |

**重点源码**　在 `processPipeline` 中查看特效如何读取和写回 BGRA 像素，再对照 `FaceTracker::detect` 和 `StickerEffect::process`，找到人脸坐标的换算位置。

**实测准备**

1. 将 `face_detection_yunet_2023mar.onnx` 放到 `CourseStudio.exe` 所在目录下的 `assets/models/`。启动程序并添加摄像头源，在日志里查找 `YuNet model loaded successfully`。
2. [CameraSettingsDialog.cpp](../VFX/CameraSettingsDialog.cpp) 中的贴纸示例使用固定的绝对路径。若本机路径不同，将一项改为本机可读取的透明 PNG 文件，例如仓库里的 [cat_ears.png](../UI/QSS/icon/cat_ears.png)，然后重新构建并启动。
3. 贴纸默认关闭。在摄像头设置中选择对应贴纸，让人脸进入画面。若仍看不到贴纸，在 `StickerEffect::process` 检查图片是否已加载、是否检测到人脸，以及关键点是否至少有两个。

**专题验收**

1. 原图为 1280 × 720，检测图为 320 × 320。检测图上右眼、左眼分别位于 `(90, 80)`、`(80, 80)`，人脸框宽 40、高 60。还原到原图后，双眼坐标和人脸框尺寸是多少？
2. 沿用上题的结果，算出贴纸的目标宽度和中心位置。
3. `processEffectKernel` 会把 BGRA 像素 `(240, 10, 5, 200)` 变成什么值？主程序用哪个函数生成 NV12？

**参考答案**

1. 横向乘 4，纵向乘 2.25。右眼为 `(360, 180)`，左眼为 `(320, 180)`，人脸框宽 160、高 135。
2. 眼距为 40 像素，目标宽度为 `40 × 2.5 = 100` 像素。双眼中点向上移动 `40 × 1.5 = 60` 像素，得到贴纸中心 `(340, 120)`。
3. 颜色通道各加 20，上限为 255，Alpha 不变，结果为 `(255, 30, 25, 200)`。主程序调用 [DX11Context.cpp](../Core/DX11Context.cpp) 中的 `convertRGBtoNV12`。

**选做计时**　[CMakeLists.txt](../CMakeLists.txt) 为 [CudaKernels.cu](../Cuda/CudaKernels.cu) 提供代码索引支持。实测需单独编写测试程序，让程序分别输出上传、计算和下载耗时。

<a id="topic-6"></a>

### 专题六　音视频与 FFmpeg（28～46 小时）

先用人声和音乐检查两路音源能否独立控制，再比较音视频进度。视频进度等于已提交帧数除以帧率，音频进度等于每声道已提交的采样数除以采样率。两者都以秒为单位。

| 单元 | 学习主题 | 核心目标 | 源码文件 | 优先级 | 小时 |
| --- | --- | --- | --- | :---: | ---: |
| <a id="stage-23"></a>23 | PCM 格式与双路音频采集 | 计算音频数据量，区分两路音源 | [WasapiCapturer.cpp](../Core/WasapiCapturer.cpp) | P0 | 4～7 |
| <a id="stage-24"></a>24 | 重采样与双路混音 | 根据队列余量判断本轮会读取哪些音频 | [FFmpegModules.h](../Record/FFmpegModules.h) | P0 | 4～7 |
| <a id="stage-25"></a>25 | 音视频编码与参数对照 | 对比单独录制、单独推流和同时输出的配置 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 6～9 |
| <a id="stage-26"></a>26 | 时间戳与音画同步 | 用音视频进度差推算丢帧和补帧 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 4～7 |
| <a id="stage-27"></a>27 | 文件封装与三组录制验证 | 核对三组混音设置，跟踪写包和文件收尾 | [FFmpegModules.h](../Record/FFmpegModules.h) | P0 | 6～8 |
| <a id="stage-28"></a>28 | 音频来源标识与混音故障排查 | 推演音源标错后哪一路会被过滤 | [LiveController.cpp](../UI/Live/LiveController.cpp) | P0 | 4～8 |

**重点源码**　对照 [RecorderConfig.h](../Record/RecorderConfig.h) 中的音源标识和 [LiveController.cpp](../UI/Live/LiveController.cpp) 中的转发逻辑，查看两路声音如何通过 `AudioDSP::pushData` 入队、由 `popMixedData` 混合。随后在 `processAudio` 和 `processVideo` 中找到各自的计数器，看看 `FileMuxer::writePacket` 如何换算时间戳。

> **录制前**　请使用测试素材。关联有效房间时，停录后可能自动上传录像，触发条件见 [LiveController.cpp](../UI/Live/LiveController.cpp)。录制设置中的“上传成功后保留本地录像”只决定是否保留文件，上传仍可能发生。设置逻辑见 [RecordSettingsDialog.cpp](../Record/RecordSettingsDialog.cpp)。

**专题验收**

1. 48 kHz 双声道 PCM 每个采样值占 4 字节。20 毫秒的数据占多少字节？
2. 正常录制时开启两路混音。每次混音要为每个声道输出 1024 个采样。两路音频队列中，每声道分别剩下 1024 和 300 个采样。本轮能输出多少？如果两路分别剩下 2048 和 300 个采样呢？
3. 已开启麦克风混音。视频为 25 fps，已提交 24 帧。音频为 48 kHz，默认 AAC 编码器每帧读取每声道 1024 个采样。若已提交 48 帧或 42 帧音频，当前画面进入 `processVideo` 后各会提交几次？对应的视频时间戳（PTS）是多少？
4. 录制和推流的目标码率不同，同时输出时使用哪套编码配置？
5. 假设麦克风只收到人声，系统只播放音乐。只开麦克风、只开系统声音、两者都开时，录音应有什么区别？有测试环境时，分别录制并回放这三组声音。再推演一次，若误把两路都标为麦克风，只开系统声音会怎样？

**参考答案**

1. 每声道 `48000 × 0.02 = 960` 个采样，共 `960 × 2 × 4 = 7680` 字节。
2. 第一组中，一路音频不足一帧，另一路只够一帧，混音器暂不输出，返回 0。第二组中，第一路已缓存两帧，混音器只从这一路取出一帧，每声道输出 1024 个采样。两组处理后，队列余量都是 `(1024, 300)`。
3. 视频进度为 `24 ÷ 25 = 0.96` 秒，即 960 毫秒。每帧时长为 40 毫秒。音频领先超过 40 毫秒时，录制器按完整帧数补帧，每次最多补 5 帧。音频落后超过 40 毫秒时，录制器丢弃当前画面。

   | 已提交音频帧数 | 每声道采样数 | 音频进度 | 与视频相比 | 当前画面的处理结果 |
   | ---: | ---: | ---: | --- | --- |
   | 48 | 48 × 1024 = 49152 | 1024 毫秒 | 领先 64 毫秒 | 补 1 帧，再正常提交 1 帧，PTS 依次为 24、25 |
   | 42 | 42 × 1024 = 43008 | 896 毫秒 | 落后 64 毫秒 | 丢弃，提交 0 次，不分配 PTS |
4. `activeTranscodeConf` 在仅录制时选择录制配置，开启推流后选择推流配置。两路输出共用视频编码结果，音频始终使用 `m_config.audio`。
5. 三组应分别听到人声、音乐、两者混合。当前代码用 1 表示麦克风、0 表示系统声音。若两路误标为 1 且只启用 0，`pushData` 会过滤两路输入。

<a id="topic-7"></a>

### 专题七　直播与资源管理（22～36 小时）

开播时先区分三个结果。客户端写入成功、服务器持续收到音视频包、观众听到声音并看到画面，各自需要什么证据？再观察切换场景和停录时，旧画面与剩余数据分别怎样处理。

| 单元 | 学习主题 | 核心目标 | 源码文件 | 优先级 | 小时 |
| --- | --- | --- | --- | :---: | ---: |
| <a id="stage-29"></a>29 | 布局恢复与房间状态 | 区分推流目标、开播上报和状态轮询 | [LiveController.cpp](../UI/Live/LiveController.cpp) | P1 | 4～6 |
| <a id="stage-30"></a>30 | 直播推流与收流验证 | 区分本地写入、服务端收流和观众播放 | [FFmpegModules.h](../Record/FFmpegModules.h) | P0 | 5～8 |
| <a id="stage-31"></a>31 | 发送队列积压与自适应调整 | 区分编码前跳帧与发送队列主动丢包 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 4～6 |
| <a id="stage-32"></a>32 | 场景切换与 AI 旁路 | 掌握旧帧过滤，AI 采样按需选学 | [ScreenWindow.cpp](../UI/Screen/ScreenWindow.cpp) | P1 | 3～6 |
| <a id="stage-33"></a>33 | 停录、资源释放与项目综合复述 | 说明补齐尾帧、写出剩余包和释放资源的顺序 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 6～10 |

**重点源码**　在 [WorkSpaceBusinessController.cpp](../UI/Pattern/WorkSpaceBusinessController.cpp) 中找到房间详情里的 `layoutIds`，再看 [SceneViewController.cpp](../UI/Screen/SceneViewController.cpp) 如何加载布局。对照 `LiveController` 的 `realStartLive`、`onLiveStatusFetched` 和 `stopLive`，分清教师发出的请求和服务器返回的状态。

**单元 31　为什么会少一帧画面？**

编码器不断产生音视频包，发送线程负责把它们写出去。如果写入速度长期跟不上，等待发送的包就会越来越多。排查画面跳动时，先看这幅画面有没有进入编码器，再查对应的编码包是被写出还是被丢弃。

- **编码前跳帧。** 录制循环按 `strategy.quality` 决定是否跳过画面。[AdaptiveStreamController.cpp](../Record/AdaptiveStreamController.cpp) 中的控制器初始等级为 `Good`。首次统计后，若控制器码率为 1200 kb/s，就落入 `Poor` 区间（800 kb/s 至不足 1500 kb/s），每三帧跳过一帧。
- **编码后丢包。** `checkNetworkHealth` 根据发送队列的长度调整录制器的 `m_currentBitrate`。积压超过 30 个包时，`smartDrop` 会尝试移除非关键视频包。录制器与自适应控制器各自维护码率，判断是否跳帧要看实际的质量等级。

**专题验收**

1. 房间详情请求成功，但云端推流地址列表为空，什么情况下会保留本地目标？本地录像可播放能证明远端收流吗？
2. 教师在 7 号房间开播时上报 `status = 1`。推流期间，先后收到 6 号和 7 号房间的成功轮询响应，两次都返回 `status = 1`。哪次会触发停播？
3. 推流期间，队列里有 12 个音频包和 3 个关键视频包。两次测试都从该状态开始，分别加入 15 个和 16 个非关键视频包。让 `checkNetworkHealth` 执行一次，检查期间暂停其他入队和出队操作。两次各剩多少包？
4. 切换场景后，如何过滤旧帧？（选做）假设 [AIDataBridge.cpp](../UI/Live/AIDataBridge.cpp) 中的采样任务刚启动，间隔为 500 毫秒，时间戳为 0、400、500 毫秒的新帧中，哪些会入队？
5. 点击停录时，原始视频队列和编码包队列里都还有数据。录制线程和发送线程分别要做完哪些事，才能关闭文件？

**参考答案**

1. 本地推流目标列表非空且 `m_isPreparing` 为真时，程序保留本地目标。回放本地文件只能确认录像内容。要验证直播，还需检查服务器收包记录，并对比录像和观众画面中的编号。
2. 7 号房间的响应触发停播。`changeLiveStatus` 用 1 上报开播、用 0 上报停播。直播和推流均已开启时，`onLiveStatusFetched` 只处理查询成功且房间匹配的结果。它忽略 6 号房间的响应，将 7 号房间返回的 1 视为异常，调用 `stopLive`。
3. 第一组共 30 个包，尝试降低码率，保留全部包。第二组共 31 个包，超过清理阈值，`smartDrop` 移除 16 个非关键视频包，保留 12 个音频包和 3 个关键视频包。这个分支只有实际删包后才尝试降低码率。
4. [CanvasView.cpp](../UI/Screen/CanvasView.cpp) 中的预览逻辑与录制端的回调会丢弃场景代次不匹配的帧。选做题中，AI 选取 0 和 500 毫秒两帧，400 毫秒的画面仍可录制。
5. 收到停录请求后，录制器停止接收新数据。录制线程处理完原始视频队列后，排空重采样器和音频队列，按需补齐视频尾帧，刷新两个编码器，最后向发送队列放入退出标记。发送线程依次处理标记前的编码包，写入文件尾并关闭输出。

<a id="capstone"></a>

## 五、综合验收

### 录像有 300 帧，为什么画面还会跳动？

假设同时录制和推流。输入视频时长 12 秒、帧率 25 fps，画面依次编号为 0～299。两次都开启麦克风混音，以 48 kHz 连续采音 12 秒，只改变推流目标码率。接收端都在中途加入。下表是供练习推演的数据。

| 推流配置码率 | 本地解码得到的 300 帧 | 接收端的 75 帧 |
| --- | --- | --- |
| 2400 kb/s | 编号从 0 到 299 逐帧递增 | 与本地对应片段一致 |
| 1200 kb/s | 从编号 0 开始，以 298 结束，编号从未倒退。其中 100 帧与前一帧编号相同 | 出现跳号和重复，与本地对应片段一致 |

1. 低码率组录到了多少个不同编号？从 0 到 298 之间缺几个？全部输入中又缺几个？
2. 假设输入帧按编号依次出队，处理首帧后，自适应控制器的码率保持在 1200 kb/s。此时质量等级是什么？最先跳过哪三个编号？为什么输出仍可能有 300 帧？
3. 这 75 帧能否证明全程没有丢包？你会增加哪些记录来定位问题？

<details>
<summary>查看参考答案</summary>

1. 编号从未倒退，所以同一编号的画面一定连续出现。去掉 100 帧重复画面，剩下 `300 − 100 = 200` 个不同编号。0～298 共 299 个编号，缺少 99 个。再算上 299 号，全部输入中共缺 100 个。
2. 1200 kb/s 对应 `Poor`。[FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) 先执行 `++frameIdx`，画面 0 对应计数 1。计数为 3、6、9 时跳过画面 2、5、8，最后跳过 299。若音频领先超过一帧，`processVideo` 会用不同的 PTS 重复提交当前画面。停录时还可能补齐片尾。因此总帧数达到 300，也不能说明每幅画面都保留了。
3. 本地录像已经出现相同的跳动。接收端的 75 帧只能说明这一段与本地一致，无法排除其他时段的网络丢包。先记录输入编号、`strategy.quality` 和 `frameIdx`，再对照音画进度差、补帧次数和 PTS。最后在 [FFmpegModules.h](../Record/FFmpegModules.h) 中记录发送队列长度和实际删包数，与服务端收包记录比对。

</details>

**片尾还要补几帧？**　假设刷新编码器前，最后一帧可复用，视频已提交 298 帧，进度为 `298 ÷ 25 = 11.92` 秒。

- **原题。** 排空音频后，每声道共提交 `48000 × 12 = 576000` 个采样，音频进度为 12 秒。视频还差 80 毫秒，补 2 帧后共 300 帧。
- **另做一次对照。** 若每声道多提交 48 个采样，音频会再延长 1 毫秒。补 2 帧后视频仍短 1 毫秒，需再补 1 帧，共 301 帧。

中途补帧和停录补尾的条件不同。前者在音频领先超过一帧时触发，后者在排空音频后复用最后一帧，直到视频进度追上音频。

**验收标准**　用三分钟讲清从开播到停播的过程，指出哪些线程通过队列传递数据、哪些操作依赖课程后台。结合表中的现象解释画面为什么可能跳动，区分已知事实和待验证的推测，并指出下一处断点。需要时可以画个草图。

<a id="questions"></a>

## 六、核心技术问答

每题用 60～90 秒讲清原项目的实现。回答时说出一个关键函数、一个容易出错的条件和一种验证办法。只做过推演的部分，明确说明还要验证什么。

1. **登录与工作台**　用户已经进入工作台，却看不到课程。怎样判断登录、资料同步和权限请求中哪一步出了问题？
2. **场景与布局**　同一张图片出现在多个图层中。删除其中一层时，怎样避免影响其他图层？
3. **合成与编码**　同一幅画面怎样分别进入 Qt 预览和录制器？指出一次显存读回和一次内存复制发生的位置。
4. **采集与特效**　摄像头读取器已经启动，预览仍然没有画面。如何区分没有取到帧、没有更新纹理和预览限频？
5. **混音与同步**　人声正常、音乐断续时，怎样判断问题出在音源标识、重采样还是混音队列？
6. **录制与推流**　录像有 300 帧，为什么可能只出现 200 幅不同画面？怎样区分编码前跳帧、同步补帧和发送队列丢包？
7. **场景切换与停录**　切换场景后立即停录，怎样避免旧画面混入新场景，同时写完已编码的数据？

## 七、后续开发方向

完成综合验收后，可以开始开发 V1.0，让 CourseStudio 在不连接课程后台的情况下独立录制并向 SRS 推流。再结合客户端日志和服务端收流记录，复盘一次故障。
