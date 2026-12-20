# CourseStudio 学习路线

<a id="core-study"></a>

## 一、学习目标

在 ENET 和 ECloudAssistant 中，你已经跟踪过一帧桌面画面从采集、编码、RTMP 分发到播放的过程。现在换成一堂直播课。老师翻页并读出页码，摄像头小窗依然可见，背景音乐也没有中断。**两幅画面和两路声音分别在哪里合并？怎样确认本地录像和学生端都能看到这一页、听到这句话？**

学完后，你应当能跟着一帧画面和一段声音找到它们经过的线程与队列，用时间戳解释丢帧和补帧，并在画面跳动或声音缺失时指出下一处该检查的代码。

<a id="learning-time"></a>

## 二、学习方法与时间安排

**首轮先学 00～17，再学 23～33，共 29 讲，约 55.5～84.5 小时。** 每周学习 20 小时，建议预留 4～5 周。选学 18～22 还需 8～13 小时，首轮学完全部 34 讲共需 63.5～97.5 小时。

- **P0 核心必学**　先预测输出，再沿源码找依据。优先用 16、26、28、31、33 的对照实验验证传帧、同步、音源、积压和停录问题。
- **P1 重点掌握**　先试答讲义开头的问题。熟悉的 Qt 回调和纹理采样可以快读，重点核对本项目的实现差异。
- **P2 按需深入**　想做摄像头特效时读 18～20，想比较 CUDA 和主程序的实现时读 21～22。

表中用时均为小时。首轮读懂主流程、完成自测，文末实验按需选做。完整学习还包括深入阅读源码和系统验证，合计 151～249 小时，已包含首轮。安装依赖和额外排障的时间另计。

## 三、从采集到输出

程序从 [main.cpp](../main.cpp) 启动。`UI/` 处理界面操作，`Model/` 管理场景和素材。开播后，分别跟踪画面和声音，最后在录制器中对照两路进度。

| 环节 | 主要目录 | 数据怎样传递 |
| --- | --- | --- |
| 画面 | `Core/`、`VFX/` | WGC 采集窗口，WinRT 读取摄像头。D3D11 合成图层后，预览读回 BGRA，录制端接收 NV12 |
| 声音 | `Core/`、`Record/` | WASAPI 分别采集麦克风和系统声音。两路 PCM 经重采样后各自入队，再按混音开关和音量合并 |
| 编码与输出 | `Record/` | 录制线程按音画进度差决定是否丢帧或补帧。编码后的音视频包进入共享队列，发送线程取包后写文件、推流或同时执行两项操作 |

<a id="checkpoints"></a>

## 四、学习路线与专题自测

讲义放在 `讲义/` 目录，按单元编号查找。表中的文件名可直接打开对应源码。

<a id="topic-1"></a>

### 专题一　工程与业务流程（首轮 3.5～6.5 小时）

| 单元 | 学习主题 | 学习重点 | 源码文件 | 优先级 | 首轮 | 完整 |
| --- | --- | --- | --- | :---: | ---: | ---: |
| <a id="stage-0"></a>00 | 工程与构建基线 | 找出参与主程序构建的模块和启动入口 | [CMakeLists.txt](../CMakeLists.txt) | P1 | 1～2 | 3～6 |
| <a id="stage-1"></a>01 | HTTP、JSON 与 Token 基础 | 区分 HTTP 成功、响应有效和登录成功 | [AuthService.cpp](../Net/Http/AuthService.cpp) | P1 | 1～2 | 4～8 |
| <a id="stage-2"></a>02 | 登录、工作台与页面路由 | 追踪资料同步到显示工作台的两条路径 | [LoginWidget.cpp](../UI/Login/LoginWidget.cpp) | P1 | 1.5～2.5 | 4～6 |

**构建准备**　已有可用的 Ninja Debug 构建就沿用原目录。首次构建按单元 00 使用 `build/unit00-debug`，后续更新和调试都用同一目录。即使暂时跳过特效专题，构建主程序也需要 OpenCV。CUDA 可以暂不安装。

**自测**　首次用账号密码登录时，权限查询的断点没命中，工作台却已显示。进入“场景设置”后才命中编辑器的构造函数。这两件事分别由什么决定？

**核对**　先看 `onProfileSynced()`。资料查询失败时，程序跳过权限查询，直接发出 `loginCompleted`。再看 [WorkSpaceWindow.cpp](../UI/Pattern/WorkSpaceWindow.cpp) 的 `handleViewSwitchRequest()`。工作台首次切换到编辑页时才创建编辑器，以后复用已有对象。没有测试账号也可以沿源码推演。

<a id="topic-2"></a>

### 专题二　场景编辑与布局（首轮 4～6 小时）

| 单元 | 学习主题 | 学习重点 | 源码文件 | 优先级 | 首轮 | 完整 |
| --- | --- | --- | --- | :---: | ---: | ---: |
| <a id="stage-3"></a>03 | 二维坐标与图层基础 | 用坐标和绘制顺序判断遮挡范围 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P1 | 2～3 | 5～8 |
| <a id="stage-4"></a>04 | 场景编辑与布局持久化 | 分清图层标识、布局坐标和共享素材 | [SceneItem.cpp](../UI/Screen/SceneItem.cpp) | P1 | 2～3 | 6～9 |

**自测**　同一张课件图片放在两个图层中。只把上层向右拖动，重新打开布局时，怎样确认移动的是哪一层？

**核对**　按 `itemUuid` 对照移动前后的图层，检查逻辑坐标 `x`。两层的 `source.id` 相同，只能用来认出共同的素材。若位置正确却看不到图片，再按 `zOrder` 检查遮挡。

<a id="topic-3"></a>

### 专题三　D3D11 图形渲染（首轮 12～18 小时）

| 单元 | 学习主题 | 学习重点 | 源码文件 | 优先级 | 首轮 | 完整 |
| --- | --- | --- | --- | :---: | ---: | ---: |
| <a id="stage-5"></a>05 | 像素、图像内存与 COM 基础 | 按行距找像素，判断纹理引用归谁持有 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 2～3 | 6～10 |
| <a id="stage-6"></a>06 | D3D11 设备与离屏纹理 | 区分离屏纹理、两种视图和交换链 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 2～3 | 4～7 |
| <a id="stage-7"></a>07 | 离屏清色与纹理读回 | 从 CPU 读回像素，核对颜色和位置 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P1 | 2～3 | 5～7 |
| <a id="stage-8"></a>08 | GPU 渲染管线与纹理采样 | 从四个顶点追到采样后的像素 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 2～3 | 4～7 |
| <a id="stage-9"></a>09 | 透明度混合与行距核对 | 分别算出颜色和 Alpha，核对读回结果 | [DX11Context.cpp](../Core/DX11Context.cpp) | P1 | 2～3 | 4～7 |
| <a id="stage-10"></a>10 | NV12 与图像格式基础 | 按行距计算 Y、UV 两个平面的偏移 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P1 | 2～3 | 4～7 |

<a id="self-study"></a>

**自测**　给一张 3 × 2 的 BGRA 图去掉行尾填充。源行距为 16 字节，坐标和偏移从 0 开始。像素 `(2, 1)` 的红色分量在复制前后分别位于哪个字节偏移？

**核对**　每像素 4 字节，红色在像素内的偏移是 2。源偏移为 `16 + 2 × 4 + 2 = 26`，紧密排列后每行只有 12 字节，目标偏移为 `12 + 2 × 4 + 2 = 22`。实际调试 Qt 预览时，在 [SceneCompositor.cpp](../Core/SceneCompositor.cpp) 的 `downloadPreview()` 里看 `map.RowPitch`。预览在 `mapRead()` 的回调里复制像素，在 `readTexture()` 上设断点会错过这次读回。

<a id="topic-4"></a>

### 专题四　画面合成与采集（首轮 14～21 小时）

| 单元 | 学习主题 | 学习重点 | 源码文件 | 优先级 | 首轮 | 完整 |
| --- | --- | --- | --- | :---: | ---: | ---: |
| <a id="stage-11"></a>11 | 静态图片与图层合成 | 区分取图、上传纹理和重绘 | [ImageFileSource.cpp](../Core/ImageFileSource.cpp) | P1 | 2～3 | 5～8 |
| <a id="stage-12"></a>12 | 预览刷新与录制分流 | 找出两路读回位置和预览限频条件 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P0 | 2～3 | 5～7 |
| <a id="stage-13"></a>13 | WinRT 基础与 WGC 采集会话 | 说明帧池、回调和会话何时创建与关闭 | [WGCCapture.cpp](../Core/WGCCapture.cpp) | P1 | 2～3 | 4～6 |
| <a id="stage-14"></a>14 | WGC 窗口取帧 | 比较空帧、重复纹理和新纹理的处理 | [WGCCapture.cpp](../Core/WGCCapture.cpp) | P0 | 2～3 | 4～7 |
| <a id="stage-15"></a>15 | WinRT 摄像头采集 | 区分读取器启动和首帧到达 | [CameraCapture.cpp](../Core/CameraCapture.cpp) | P1 | 2～3 | 5～9 |
| <a id="stage-16"></a>16 | 采集回调与跨线程传帧 | 判断跨线程传递的是纹理引用还是像素副本 | [CameraCapture.cpp](../Core/CameraCapture.cpp) | P0 | 2～3 | 4～7 |
| <a id="stage-17"></a>17 | 纹理缓冲与资源释放 | 判断读到哪一帧、谁还持有纹理 | [TexturePool.cpp](../Core/TexturePool.cpp) | P0 | 2～3 | 4～6 |

**自测**　课件已经翻页，预览还停在上一页。怎样判断是窗口没有采到新画面，还是只有预览没刷新？

**核对**　先检查 `onFrameArrived()` 取得的画面内容，不能只看纹理地址是否变化。场景非空、处于 `LiveRunning` 模式时，合成器先处理 NV12，再检查预览计时器。距上次刷新不足 33 毫秒时，预览会跳过本轮。沿 `yuvFrameReady` 追到 [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) 的 `pushNV12Frame()`，检查新画面是否入队。

**动手验证**　主程序默认开启 OpenCV 处理，关闭界面滤镜后仍走 CPU 路径。单元 16 的脚本让两组实验使用同一张纹理，再改写一个像素。比较两组读到的颜色，就能区分保存纹理引用和复制像素。

<a id="topic-5"></a>

### 专题五　OpenCV 与 CUDA（选学，首轮 8～13 小时）

| 单元 | 学习主题 | 学习重点 | 源码文件 | 优先级 | 首轮 | 完整 |
| --- | --- | --- | --- | :---: | ---: | ---: |
| <a id="stage-18"></a>18 | OpenCV 图像处理基础 | 追踪像素共享、颜色转换和写回 | [VideoEffectSystem.cpp](../VFX/VideoEffectSystem.cpp) | P2 | 1.5～2.5 | 4～6 |
| <a id="stage-19"></a>19 | YuNet 人脸检测与坐标映射 | 把人脸框和双眼坐标还原到原图 | [FaceTracker.cpp](../VFX/FaceTracker.cpp) | P2 | 1.5～2.5 | 3～6 |
| <a id="stage-20"></a>20 | 摄像头实时特效接入 | 用眼距和中点计算贴纸大小与位置 | [StickerEffect.cpp](../VFX/StickerEffect.cpp) | P2 | 1.5～2.5 | 4～7 |
| <a id="stage-21"></a>21 | CUDA 基础与核函数计时 | 区分数据传输和核函数执行耗时 | [CudaKernels.cu](../Cuda/CudaKernels.cu) | P2 | 2～3 | 7～11 |
| <a id="stage-22"></a>22 | CUDA 实验与主程序的 NV12 路径 | 找出主程序实际调用的格式转换函数 | [SceneCompositor.cpp](../Core/SceneCompositor.cpp) | P2 | 1.5～2.5 | 3～5 |

**自测**　在 `bgraToNv12Kernel()` 设了断点，录制正常却始终没有命中，应该先查哪里？

**核对**　从 [SceneCompositor.cpp](../Core/SceneCompositor.cpp) 的 `convertToYUVAndDownload()` 跟到 [DX11Context.cpp](../Core/DX11Context.cpp) 的 `convertRGBtoNV12()`。主程序使用 D3D11 完成转换。单元 21 的脚本单独编译 CUDA 核函数，测得的耗时只适用于该实验。

<a id="topic-6"></a>

### 专题六　音视频与 FFmpeg（首轮 12～18 小时）

| 单元 | 学习主题 | 学习重点 | 源码文件 | 优先级 | 首轮 | 完整 |
| --- | --- | --- | --- | :---: | ---: | ---: |
| <a id="stage-23"></a>23 | PCM 格式与双路音频采集 | 计算每包采样帧数，区分音源和声道 | [WasapiCapturer.cpp](../Core/WasapiCapturer.cpp) | P0 | 2～3 | 4～7 |
| <a id="stage-24"></a>24 | 重采样与双路混音 | 根据两路队列余量判断混音器如何取数 | [FFmpegModules.h](../Record/FFmpegModules.h) | P0 | 2～3 | 4～7 |
| <a id="stage-25"></a>25 | 音视频编码与参数对照 | 比较录制、推流和同时输出的编码配置 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 2～3 | 6～9 |
| <a id="stage-26"></a>26 | 时间戳与音画同步 | 用音视频进度差推算丢帧和补帧 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 2～3 | 4～7 |
| <a id="stage-27"></a>27 | 文件封装与三组录制验证 | 核对混音结果，跟踪写包和文件收尾 | [FFmpegModules.h](../Record/FFmpegModules.h) | P0 | 2～3 | 6～8 |
| <a id="stage-28"></a>28 | 音频来源标识与混音故障排查 | 从缺失的声音反查音源编号与信号绑定 | [LiveController.cpp](../UI/Live/LiveController.cpp) | P0 | 2～3 | 4～8 |

**自测**　仅录制，已开启一路混音。视频计数为 50，帧率为 25 fps。音频计数为 98,304 个采样帧，采样率为 48 kHz。下一幅画面会提交几次？能从这两个计数推出文件里有多少个编码包吗？

**核对**　视频进度为 2 秒，音频进度为 2.048 秒。音频领先 48 毫秒，超过一帧的 40 毫秒，当前画面先补一次，再正常提交一次，PTS 依次为 50、51。`processAudio()` 调用编码器之前就会推进计数。确认出包或写入成功，还要分别看编码器返回值和封装器的写包结果。

**动手验证**　单元 27 直接传入正确的音源编号，用三份录像检查混音结果。单元 28 在临时副本里把两路都标为麦克风。预测只开系统声音时还能否听到音乐，再用相同的输入验证。两项实验都能离线完成。

> 关联有效房间后，主程序停录时可能自动上传录像。请使用测试素材。“上传成功后保留本地录像”只控制文件是否保留，上传条件见 [LiveController.cpp](../UI/Live/LiveController.cpp)。

<a id="topic-7"></a>

### 专题七　直播与资源管理（首轮 10～15 小时）

| 单元 | 学习主题 | 学习重点 | 源码文件 | 优先级 | 首轮 | 完整 |
| --- | --- | --- | --- | :---: | ---: | ---: |
| <a id="stage-29"></a>29 | 布局恢复与房间状态 | 区分推流目标、开播上报和状态轮询 | [LiveController.cpp](../UI/Live/LiveController.cpp) | P1 | 2～3 | 4～6 |
| <a id="stage-30"></a>30 | 直播推流与收流验证 | 分别核对本地写入、服务端收流和观众播放 | [FFmpegModules.h](../Record/FFmpegModules.h) | P0 | 2～3 | 5～8 |
| <a id="stage-31"></a>31 | 发送队列积压与自适应调整 | 区分按等级跳帧、同步丢帧和发送队列删包 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 2～3 | 4～6 |
| <a id="stage-32"></a>32 | 场景切换与 AI 旁路 | 判断迟到的回调能否更新画面，选学 AI 采样 | [ScreenWindow.cpp](../UI/Screen/ScreenWindow.cpp) | P1 | 2～3 | 3～6 |
| <a id="stage-33"></a>33 | 停录、资源释放与项目综合复述 | 说明排空音频、补尾、写包和释放资源的顺序 | [FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) | P0 | 2～3 | 6～10 |

**自测**　课程后台已收到开播通知。老师同时向 A、B 两个地址推流，A 端能听到读数，B 端只有画面。客户端的发送字节数仍在增加，能证明 B 收到了音频吗？

**核对**　开播通知只反映业务状态。向 A 写入数据或向 B 写入视频都会增加字节数。先在 `StreamSender::run()` 检查 B 的音频写入结果，再核对 B 的收流记录和学生端实际收到的码流。若这段码流能解出读数，再查播放器和输出设备。

**动手验证**　单元 30 用本机 FFmpeg 接收一路推流，保存拉到的码流，再用同一份文件对比禁用音频和正常播放的效果。这个实验能区分收流和播放问题。双目标写入、后台状态和真实网络延迟仍需分别验证。

<a id="capstone"></a>

## 五、综合验收

### 录像有 300 帧，为什么画面还会跳动？

老师同时录制和推流。输入为 25 fps，连续 12 秒，每幅画面都带有唯一编号，从 0 到 299。麦克风按 48 kHz 持续采音。以下是两次推演的数据，接收端都在中途加入。

| 推流配置码率 | 本地解码得到的 300 帧 | 接收端解码得到的 75 帧 |
| --- | --- | --- |
| 2400 kb/s | 从 0 到 299 逐帧递增 | 与本地对应片段一致 |
| 1200 kb/s | 从 0 开始，以 298 结束。编号从未倒退，其中 100 帧与前一帧编号相同 | 出现跳号和重复，与本地对应片段一致 |

1. 低码率组保留了多少幅不同画面？只看片尾编号会漏掉什么信息？
2. 假设输入画面按顺序出队，处理首帧后，自适应控制器的目标码率始终为 1200 kb/s。按等级最先跳过哪些编号？为什么录像还能有 300 帧？
3. 如果日志显示 `Drop: 0`，能否排除客户端丢失画面？接收端的 75 帧又能说明什么？

<details>
<summary>查看参考答案</summary>

1. 编号从未倒退，重复编号一定相邻。去掉 100 帧重复画面，还剩 200 幅不同画面。只看末尾会发现缺少 299，却漏掉中间缺失的 99 幅。
2. [AdaptiveStreamController.cpp](../Record/AdaptiveStreamController.cpp) 将 1200 kb/s 评为 `Poor`。[FFmpegRecorder.cpp](../Record/FFmpegRecorder.cpp) 先执行 `++frameIdx`，画面 0 对应计数 1。计数为 3 的倍数时跳帧，因此最先跳过 2、5、8，最后跳过 299。录制中音频领先超过一帧时，录制器可以重复提交当前画面。停录时还可能复用末帧补尾。总帧数恢复了，缺失的画面仍然没有回来。
3. `Drop` 只统计音画同步造成的丢帧。先查 `run()` 中的 `strategy.quality` 和 `frameIdx`，确认画面是否进入 `processVideo()`。已经出包时，再看 [FFmpegModules.h](../Record/FFmpegModules.h) 的 `dropNonKeyFrames()` 有没有在写出前删包。接收端的样本只能确认这 75 帧与本地一致，无法排除其他时段的网络丢包。

</details>

<a id="questions"></a>

### 用三分钟讲清一场直播

从老师翻页并读出页码开始，讲到学生看到新画面、听到读数，再讲到停录后的文件收尾。下面三个问题各选一处源码作为依据。

- **跨线程传帧**　采集回调结束后，谁还持有画面？切换场景时，哪些迟到的回调会被忽略？
- **音画同步**　有一幅画面被跳过时，为什么声音还能继续？怎样区分编码前跳帧、补帧和发送队列删包？
- **停录与验证**　为什么原始视频队列已空，发送线程还不能退出？怎样确认最后一页和最后一句话都进了录像？

能说明哪一步已经验证、哪一步仍需检查，并指出下一处断点，就完成了这次验收。

## 六、后续开发方向

V1.0 先让 CourseStudio 脱离课程后台独立录制，再向 SRS 推流。用同一段带页码和读数的素材，对照本地录像、SRS 收流记录和播放器输出。
