# 单元 19　YuNet 人脸检测与坐标映射

**专题五　OpenCV 与 CUDA**　·　**P2 按需深入**　·　**首轮建议 1.5～2.5 小时**

## 一、要解决什么问题

摄像头特效要画在原始的 BGR 工作图上。为了检测人脸，程序先把这张图缩放到 320 × 320，交给 YuNet。检测器返回的坐标还要还原到原图。只想弄清这一步时，用下面的模拟数据就够了，无需模型或摄像头。

先看一组模拟数据。原图为 1280 × 720。检测图中，人脸 B 的检测分数为 0.80，框的左上角在 `(65, 63)`，宽 40、高 60。右眼在 `(90, 80)`，左眼在 `(80, 80)`。

1. **回到原图，右眼的纵坐标应当是 180 还是 320？**
2. **如果画面中还有一张更小、分数更高的脸，程序会选哪一张？**

## 二、核心知识

### 1. 怎样读懂一行检测结果？

OpenCV 的 [FaceDetectorYN::detect()](https://docs.opencv.org/4.x/df/d20/classcv_1_1FaceDetectorYN.html) 把检测结果写入矩阵 `faces`。每行对应一张脸，包含 15 个浮点数。

```cpp
float* data = faces.ptr<float>(i);
```

`faces.ptr<float>(i)` 指向第 `i` 行的起点。下标从 0 开始，`data[4]` 取的是右眼横坐标。

| 列号 | 含义 | 人脸 B 的数据 |
| --- | --- | --- |
| 0～3 | 框的左上角 `(x, y)`、宽、高 | `65, 63, 40, 60` |
| 4～5 | 右眼 `(x, y)` | `(90, 80)` |
| 6～7 | 左眼 `(x, y)` | `(80, 80)` |
| 8～13 | 鼻尖、右嘴角、左嘴角，每个点占两列 | `(85, 91)`、`(90, 105)`、`(80, 105)` |
| 14 | 检测分数 | `0.80` |

**五个关键点的坐标都以检测图左上角为原点。** 还原时直接缩放，无需再加人脸框的起点。左右眼按字段顺序区分，即使两点的横坐标大小关系改变，也要按原顺序读取。

### 2. 为什么横向和纵向要用两个比例？

回忆 ECloudAssistant 的远程鼠标练习。800 × 600 的播放器里，视频实际占 800 × 450，上方有 75 像素留边。`OpenGLRender::GetPosRatio()` 会先扣掉留边，所以鼠标在 `y = 165` 时，纵向比例是 `(165 - 75) ÷ 450 = 0.2`。

CourseStudio 用 `cv::resize()` 将整幅画面直接缩放到 320 × 320，没有留边，偏移量为 0。宽和高压缩的比例不同。还原时，先算出右眼在检测图中横向和纵向的相对位置，再分别乘以原图的宽和高。

```text
右眼 x = 90 ÷ 320 × 1280 = 360
右眼 y = 80 ÷ 320 ×  720 = 180
```

可以用比例核对结果。右眼距检测图上沿的距离是图高的四分之一，原图中也应是 `720 ÷ 4 = 180`。如果两个方向都乘 4，纵坐标就会算成 320，位置向下偏了 140 像素。

## 三、项目源码分析

### 1. 谁把原图交给检测器？

在 [VideoEffectSystem.cpp](../../VFX/VideoEffectSystem.cpp) 的 `processPipeline()` 中找到 `m_faceTracker->detect(m_matBGR)`。检测发生在 BGRA 转成 BGR 之后、各个特效开始处理之前。没有启用任何特效时，管理器会提前返回。即使启用了特效，也要看 `shouldDetect` 是否为真，才能判断当前帧是否会调用检测器。

在 [FaceTracker.cpp](../../VFX/FaceTracker.cpp) 中，`loadModel()` 用 ONNX 模型文件创建 `cv::FaceDetectorYN` 检测器。模型加载成功且输入图像非空时，`FaceTracker::detect()` 先用 `imgBGR.cols` 和 `imgBGR.rows` 取得原图宽高，再执行下面的缩放和检测操作。

```cpp
cv::Size const inferenceSize(320, 320);
cv::Mat inputBlob;
cv::resize(imgBGR, inputBlob, inferenceSize);
m_detector->setInputSize(inferenceSize);
cv::Mat faces;
m_detector->detect(inputBlob, faces);
```

`resize()` 生成检测图 `inputBlob`，`setInputSize()` 告诉检测器将收到多大的图像。原图 `imgBGR` 的尺寸保持不变，后续还原坐标就用这组宽高。预览窗口的大小不参与计算。

### 2. 多张脸中选哪一张？

创建检测器时，项目把分数阈值设为 0.6。拿到 `faces` 后，程序还会检查一次 `data[14]`，再比较人脸框的面积。下面特意加入低分行 C，用来验证这次额外的检查。`bestIdx` 记录当前选中的行号，初始值为 -1。

| 行号 | 分数 | 框的宽 × 高 | 处理结果 |
| --- | ---: | --- | --- |
| 0（A） | 0.95 | 20 × 20 | 面积为 400，暂选 A，`bestIdx = 0` |
| 1（B） | 0.80 | 40 × 60 | 面积为 2400，改选 B，`bestIdx = 1` |
| 2（C） | 0.59 | 90 × 100 | 分数低于 0.6，跳过，`bestIdx` 仍为 1 |

**最终选中 B，因为它在通过分数检查的候选框中面积最大。** 源码注释提到“置信度最高”，实际代码用 `score < 0.6f` 排除低分行，只有 `area > maxArea` 才更新 `bestIdx`。若多个框的面积并列最大，保留先出现的那一行。

### 3. 人脸框和关键点如何还原？

选中 B 后，`faceData` 指向 `faces` 中行号为 1 的数据。项目用浮点数计算两个比例，避免整数除法把 `720 ÷ 320` 的结果截断为 2。

```cpp
float scaleX = (float)w / 320.0f;
float scaleY = (float)h / 320.0f;
```

本例中，横坐标和宽度乘 `scaleX = 4`，纵坐标和高度乘 `scaleY = 2.25`。

| 项目 | 检测图中的值 | 换算过程 | 原图中的结果 |
| --- | --- | --- | --- |
| 框的左上角 | `(65, 63)` | `(65 × 4, 63 × 2.25)` | `(260, 141)` |
| 框的宽高 | `40 × 60` | `40 × 4`、`60 × 2.25` | `160 × 135` |
| 右眼 | `(90, 80)` | `(90 × 4, 80 × 2.25)` | `(360, 180)` |
| 左眼 | `(80, 80)` | `(80 × 4, 80 × 2.25)` | `(320, 180)` |

**为什么 `63 × 2.25 = 141.75`，表里却是 141？** [FaceTracker.h](../../VFX/FaceTracker.h) 中的 `FaceData::rect` 是整数矩形 `cv::Rect`。源码对左上角坐标、宽和高分别做乘法，再转成 `int`，向零截断小数部分。

关键点用 `cv::Point2f` 保存，可以保留小数。下面的 `i` 遍历选中人脸的五个关键点，每次读取一对坐标。

```cpp
m_currentFace.landmarks.clear();
for (int i = 0; i < 5; i++)
{
    float lx = faceData[4 + 2 * i];
    float ly = faceData[5 + 2 * i];
    m_currentFace.landmarks.push_back(cv::Point2f(lx * scaleX, ly * scaleY));
}
```

`i = 0` 时读取列号 4 和 5，`i = 1` 时读取列号 6 和 7。[StickerEffect.cpp](../../VFX/StickerEffect.cpp) 取到的 `landmarks[0]` 和 `landmarks[1]` 已经是原图坐标。两眼的纵坐标都是 180，眼距就是 `360 - 320 = 40` 像素，无需再次缩放。

## 四、实践验证

### 1. 用模拟数据验证坐标换算和空结果处理

脚本从 `FaceTracker.cpp` 提取结果解析代码，组成 `parse()`，不运行 YuNet。前两次都传入 A、B、C 三行数据，只把原图尺寸从 1280 × 720 改为 720 × 1280。第三次传入 0 行结果。三次共用一个 `FaceData`。先算出竖屏图的右眼坐标，再猜一猜，第三次调用后关键点数量会变成 0 吗？

```text
wide hasFace=1 points=5 rect=(260,141,160,135) right=(360.00,180.00) left=(320.00,180.00)
tall hasFace=1 points=5 rect=(146,252,90,240) right=(202.50,320.00) left=(180.00,320.00)
noRows hasFace=0 points=5
All checks passed
```

- **横屏 `wide`。** `rect` 依次输出左上角的横坐标、纵坐标、框宽和框高。两眼的纵坐标都是 180，与手算一致。
- **竖屏 `tall`。** 原图换成 720 × 1280，横向乘 2.25，纵向乘 4。框的横坐标 `65 × 2.25 = 146.25` 截断为 146，右眼的横坐标 `90 × 2.25 = 202.5` 保留小数。
- **空结果 `noRows`。** 代码只把 `hasFace` 设为 0，框和五个关键点仍然是上一次竖屏计算留下的数据。此时不能把它们当作本次检测结果。

**`parse()` 接收检测结果，`FaceTracker::detect()` 接收输入图像。** 调用 `tracker.detect(cv::Mat())` 时，输入图像为空，函数会在推理前返回，保留上一次的 `hasFace`。如果 `m_detector->detect()` 抛出异常，`catch` 分支也会直接返回，保留旧值。

### 2. 用一张图片运行 YuNet（可选）

准备 OpenCV 官方的 [face_detection_yunet_2023mar.onnx](https://github.com/opencv/opencv_zoo/blob/main/models/face_detection_yunet/face_detection_yunet_2023mar.onnx) 和一张有清晰正脸的图片。运行文末的图片测试后，`detector` 行显示选中人脸在检测图上的坐标，`original` 行显示换算后的原图坐标。

本机使用 OpenCV 源码包中 `doc/js_tutorials/js_assets` 目录下的 `lena.jpg`，尺寸为 400 × 400。若用 `samples/data` 里的同名图片，先核对尺寸，下面的坐标可能不同。

```text
detector row=0 rect=(124.424,120.488,102.003,131.205) right=(166.390,168.451) left=(208.239,169.628)
size=400x400 original hasFace=1 points=5 rect=(155,150,127,164) right=(207.99,210.56) left=(260.30,212.04)
```

这张图的两个比例都是 `400 ÷ 320 = 1.25`。框的横坐标 `124.424 × 1.25 ≈ 155.53`，转为整数得到 155。右眼的横坐标 `166.390 × 1.25 ≈ 207.99`，保留小数。换用自己的图片时，用 `size` 中的宽高重新计算两个比例。输出数值经过四舍五入，手算时末位可能略有差异。

如果只看到 `original hasFace=0`，说明本次没有取得可用的人脸数据。程序正常退出只代表测试运行结束。

### 3. 在主程序里确认本次检测（可选）

把模型放在 `CourseStudio.exe` 所在目录的 `assets/models/` 下，保持模型文件名不变。启动 Debug 版本，添加摄像头源，让人脸进入画面。确认日志中出现 `YuNet model loaded successfully` 后，设置两个断点。

1. 在 `FaceTracker::detect()` 的 `if (faces.rows >= 1)` 处查看结果行数。若为 0，或所有候选框都被排除，这次调用就不会命中第二个断点。
2. 在五个关键点都写入后的 `return` 处，先看 `bestIdx` 和 `faceData[14]`。再用 `faceData[4] × scaleX`、`faceData[5] × scaleY` 核对 `m_currentFace.landmarks[0]`。此处仍持有互斥锁，直接查看成员变量即可，避免在监视窗口调用会再次加锁的 `getFaceData()`。

若第一个断点始终没有命中，先看 `processPipeline()` 中的 `shouldDetect`，再核对 `FaceTracker::detect()` 入口的 `m_modelLoaded` 和 `imgBGR`。`ENABLE_FACE` 为 0 时，程序仍可检测人脸，只是不会绘制调试用的框和关键点。

**贴纸仍然显示，能证明这一帧检测成功吗？** 不能。只看一路摄像头连续处理的情况，稳定检测到人脸时，管理器会隔帧检测。已有有效缓存后，若连续读到 `hasFace=false`，前 4 次沿用缓存，第 5 次才把 `lastValidFace.hasFace` 设为 `false`。

这里要区分两份数据。`FaceTracker` 的 `m_currentFace` 保存本实例的检测结果。`processPipeline()` 中的 `lastValidFace` 和 `missingCount` 则是函数内的 `static` 变量，多个管理器共用。多路摄像头交替处理时，不能按每一路单独推算漏检次数。

## 五、学习检验

各题独立推算，沿用 1280 × 720 的原图和上面的模拟数据。

1. 将 B 的人脸框左上角纵坐标改为 65，右眼纵坐标改为 81。`rect.y` 和 `landmarks[0].y` 分别是多少？
2. 在模拟结果表中，把 A 的框改成 60 × 40，分数改成 0.60，其余行不变。`parse()` 最终选 A 还是 B？
3. 假设上一次选中了人脸 B，`hasFace` 为 `true`。这次如果输入图像为空，`m_currentFace.hasFace` 会是什么值？如果图像有效，但检测器正常返回 0 行呢？

**参考答案**

1. 框顶边是 146，右眼纵坐标是 182.25。`65 × 2.25 = 146.25` 转为整数后舍去小数，`81 × 2.25 = 182.25` 保留小数。
2. 选 A。0.60 通过第二次分数检查。A 和 B 的面积都是 2400，B 的面积没有严格大于 A，无法替换它。
3. 空输入时函数提前返回，保留上一次的 `true`。检测器正常返回 0 行时，函数执行到末尾，把 `hasFace` 设为 `false`。

## 选读　用模拟数据和真实图片核对坐标

在 **CourseStudio 仓库根目录** 打开 x64 开发者 PowerShell，复制整个代码块运行。沿用单元 18 的 MSVC、CMake 3.25 或更高版本、Ninja、Qt 6 和 OpenCV 调试环境。脚本优先使用 `$qt`、`$opencv`，其次读取 `CMakeUserPresets.json` 中的 `local-dependencies` 预设，缺少路径时会提示输入。

脚本在系统临时目录中构建测试程序。固定数据实验提取源码中的解析逻辑，图片实验在 `FaceTracker.cpp` 的临时副本里加一条打印语句，仓库源码保持不变。看到 `All checks passed` 说明三组固定数据的解析结果符合预期。

```powershell
if (-not (Test-Path -LiteralPath 'VFX/FaceTracker.cpp')) { throw '请先进入 CourseStudio 仓库根目录' }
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
$lab = Join-Path $env:TEMP ("CourseStudio-19-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null

# 固定数据实验只用检测后的解析代码。
$src = Get-Content -LiteralPath 'VFX/FaceTracker.cpp' -Raw -Encoding UTF8
$end = 'm_currentFace.hasFace = false;'
$a = $src.IndexOf('if (faces.rows >= 1)')
$b = $src.IndexOf($end)
if ($a -lt 0 -or $b -le $a) { throw '请核对 FaceTracker.cpp 中的结果解析代码' }
$src.Substring($a, $b + $end.Length - $a) | Set-Content "$lab/parse.inc" -Encoding UTF8

# 图片实验在临时副本中打印选中行的原始坐标，不改变检测与换算逻辑。
$key = 'float* faceData = faces.ptr<float>(bestIdx);'
if (-not $src.Contains($key)) { throw '请核对 FaceTracker.cpp 中读取选中行的语句' }
$trace = @'
std::printf("detector row=%d rect=(%.3f,%.3f,%.3f,%.3f) right=(%.3f,%.3f) left=(%.3f,%.3f)\n",
    bestIdx, faceData[0], faceData[1], faceData[2], faceData[3],
    faceData[4], faceData[5], faceData[6], faceData[7]);
'@
$src.Replace($key, $key + [Environment]::NewLine + $trace) |
    Set-Content "$lab/tracker.inc" -Encoding UTF8

@'
cmake_minimum_required(VERSION 3.25)
project(FaceMapping LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 REQUIRED COMPONENTS Core)
find_package(OpenCV REQUIRED)
add_executable(faces main.cpp)
target_include_directories(faces PRIVATE "${R}/VFX" ${OpenCV_INCLUDE_DIRS})
target_compile_options(faces PRIVATE /utf-8 /permissive- /Zc:__cplusplus)
target_link_libraries(faces PRIVATE Qt6::Core ${OpenCV_LIBS})
add_custom_command(TARGET faces POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_RUNTIME_DLLS:faces>" "$<TARGET_FILE_DIR:faces>" COMMAND_EXPAND_LISTS)
'@ | Set-Content "$lab/CMakeLists.txt" -Encoding UTF8

@'
#include "FaceTracker.h"
#include <QCoreApplication>
#include <QDebug>
#include <opencv2/core/utils/logger.hpp>
#include <cstdio>
#include "tracker.inc"

void parse(cv::Mat faces, int w, int h, FaceData& m_currentFace)
{
#include "parse.inc"
}

void show(const char* label, const FaceData& f)
{
    std::printf("%s hasFace=%d points=%zu", label, f.hasFace, f.landmarks.size());
    if (f.hasFace && f.landmarks.size() == 5) {
        auto r = f.rect;
        auto right = f.landmarks[0], left = f.landmarks[1];
        std::printf(" rect=(%d,%d,%d,%d) right=(%.2f,%.2f) left=(%.2f,%.2f)",
            r.x, r.y, r.width, r.height, right.x, right.y, left.x, left.y);
    }
    std::puts("");
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    cv::utils::logging::setLogLevel(cv::utils::logging::LOG_LEVEL_WARNING);
    if (argc != 1 && argc != 3) return 6;
    if (argc == 3) { // 可选，用真实模型和一张图片运行原版检测流程
        FaceTracker tracker;
        if (!tracker.loadModel(argv[1])) return 4;
        cv::Mat image = cv::imread(argv[2], cv::IMREAD_COLOR);
        if (image.empty()) return 5;
        tracker.detect(image);
        std::printf("size=%dx%d ", image.cols, image.rows);
        show("original", tracker.getFaceData());
        return 0;
    }

    // 三行依次为 A、B、C。A 和 C 不会入选，关键点用 0 占位。
    cv::Mat faces = (cv::Mat_<float>(3, 15) <<
        10, 10, 20, 20,   0,0,   0,0,   0,0,     0,0,    0,0,   0.95f,
        65, 63, 40, 60,  90,80, 80,80, 85,91, 90,105, 80,105, 0.80f,
        150,90, 90,100,   0,0,   0,0,   0,0,     0,0,    0,0,   0.59f);

    FaceData f;
    parse(faces, 1280, 720, f);
    show("wide", f);
    if (!f.hasFace || f.rect != cv::Rect(260,141,160,135)) return 1;
    if (f.landmarks.size() != 5 || f.landmarks[0] != cv::Point2f(360,180) ||
        f.landmarks[1] != cv::Point2f(320,180)) return 2;

    parse(faces, 720, 1280, f);
    show("tall", f);
    if (!f.hasFace || f.rect != cv::Rect(146,252,90,240) ||
        f.landmarks.size() != 5 || f.landmarks[0] != cv::Point2f(202.5f,320) ||
        f.landmarks[1] != cv::Point2f(180,320)) return 2;

    cv::Mat noDetections;  // 模拟一次推理完成后返回 0 行
    parse(noDetections, 720, 1280, f);
    show("noRows", f);
    if (f.hasFace || f.landmarks.size() != 5) return 3;
    std::puts("All checks passed");
}
'@ | Set-Content "$lab/main.cpp" -Encoding UTF8

Push-Location -LiteralPath $lab
try {
    cmake -S . -B build -G Ninja "-DR=$root" "-DCMAKE_PREFIX_PATH=$qt" "-DOpenCV_DIR=$opencv" -DCMAKE_BUILD_TYPE=Debug
    if ($LASTEXITCODE) { throw '配置失败，请检查 Qt 和 OpenCV 路径' }
    cmake --build build --parallel 4
    if ($LASTEXITCODE) { throw '编译失败，请查看上方错误' }
    & "$lab/build/faces.exe"
    if ($LASTEXITCODE) { throw "实验未通过，退出码 $LASTEXITCODE" }
} finally {
    Pop-Location
}
```

### 用模型和图片再运行一次（可选）

在同一个 PowerShell 窗口执行以下命令，按提示输入两个文件的完整路径，无需加引号。为兼容含中文的模型路径，脚本会把模型复制到实验目录，用相对路径 `model.onnx` 加载。原文件保持不变。

```powershell
if (-not (Test-Path -LiteralPath "$lab/build/faces.exe")) { throw '请先运行上面的实验脚本' }
$model = Read-Host 'YuNet 模型文件路径'
$photo = Read-Host '测试图片路径'
$photo = (Resolve-Path -LiteralPath $photo -ErrorAction Stop).Path
Copy-Item -LiteralPath $model -Destination "$lab/model.onnx" -ErrorAction Stop
Push-Location -LiteralPath $lab
try {
    & "$lab/build/faces.exe" model.onnx $photo
    if ($LASTEXITCODE) { throw "图片测试失败，退出码 $LASTEXITCODE" }
} finally {
    Pop-Location
}
```

### 运行结果与预期不符时

| 退出码 | 先检查什么 |
| --- | --- |
| 1～2 | 先核对选中的行，再看横纵比例、框的整数转换和眼部关键点的列号 |
| 3 | 检查空结果分支是否只清除了 `hasFace`，以及关键点数组是否保留旧值 |
| 4 | 核对模型路径和文件内容。GitHub 上要下载模型原文件，避免保存成网页或 Git LFS 指针 |
| 5～6 | 确认传入了模型和图片两个路径，图片文件存在且 OpenCV 能够读取 |
