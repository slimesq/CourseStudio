# 单元 01　HTTP、JSON 与 Token 基础

**专题一　工程与业务流程**　·　**P1 重点掌握**　·　**首轮建议 1～2 小时**

## 一、要解决什么问题

两次账号密码登录都收到了 HTTP 200，Qt 也没有报告错误。下面两份响应正文都含有 `access_token`，为什么只有 A 能让 CourseStudio 发出 `loginSuccess`？

| 响应 | JSON 正文 |
| --- | --- |
| A | `{"data":{"access_token":"DEMO"}}` |
| B | `{"access_token":"DEMO"}` |

在 ENET 和 ECloudAssistant 中，你根据连接和包头识别登录应答，再从 `LoginResult` 读取结果码。这里由 Qt 处理 HTTP 消息边界。你要找的是处理应答的分支，以及它从 JSON 的哪一层读取凭据。`DEMO` 是占位字符串，练习无需账号或后台服务。

## 二、核心知识

### 1. 怎样读一对 HTTP 请求和响应？

账号密码登录时，客户端通过 HTTP POST 提交数据，双方用 JSON 组织正文。下面用 HTTP/1.1 的写法展示一对简化的请求和响应，省略了部分请求头和响应头，字段值均为示例。

```http
POST /auth/login HTTP/1.1
Host: example.com
Content-Type: application/json

{"tenantId":"...","clientId":"...","grantType":"password","username":"...","password":"..."}
```

```http
HTTP/1.1 200 OK
Content-Type: application/json

{"data":{"access_token":"DEMO"}}
```

请求第一行给出方法和路径，响应第一行给出 HTTP 状态码。`Content-Type` 说明正文采用的格式，空行之后才是 JSON。读项目代码时，可以沿请求路径找到接收响应的分支，再用正文里的字段名定位具体判断。

### 2. 把一次登录拆成三个判断

| 要判断什么 | 先看哪里 | 能得出什么结论 |
| --- | --- | --- |
| 1. 请求成功了吗？ | `reply->error()` | Qt 报告 `NoError` 时，项目把 `success` 设为 `true` |
| 2. 响应结构符合要求吗？ | `response["data"]` | 当前分支要求根对象包含 `data`，且 `data` 也是对象 |
| 3. 客户端接受登录结果了吗？ | `data` 内的 `access_token` | 读到非空字符串后，客户端更新内存中的凭据并发出 `loginSuccess` |

HTTP 200 说明服务器在 HTTP 层成功处理了请求，无法单凭它判断登录结果。即使正文能解析为 JSON，也可能缺少接口要求的字段。读源码时，先找出**第一项没有通过的检查**。

对照开头的 A 和 B。读二进制应答时，字段的位置由偏移和长度决定。读 JSON 对象时，要按键名逐层查找。这里的 `data.access_token` 表示先取 `data` 对象，再取其中的 `access_token` 字符串。

```cpp
QString token = response["data"].toObject().value("access_token").toString();
```

A 可以读到 `"DEMO"`。B 通过了第 1 项请求检查，但根对象缺少 `data`，未通过第 2 项结构检查。程序还会尝试直接读取顶层的 `access_token` 吗？

## 三、项目源码分析

### 1. 从点击登录到收到应答

1. 在 [LoginWidget.cpp](../../UI/Login/LoginWidget.cpp) 的 `onLoginClicked()` 中看账号密码分支。输入检查失败会直接返回。通过检查后，窗口调用 `loginByPassword()`。
2. [AuthService.cpp](../../Net/Http/AuthService.cpp) 中的 `loginByPassword()` 从 [ApiConfig.h](../../Net/Http/ApiConfig.h) 中的 `baseUrl()` 取得基础地址，拼接 `/auth/login`，把账号、密码、租户和客户端标识等字段放入 `QJsonObject`。本次 `grantType` 为 `"password"`。
3. [HttpManager.cpp](../../Net/Http/HttpManager.cpp) 中的 `post()` 将 JSON 编码为 UTF-8 字节，用 HTTP POST 提交。Qt 返回一个 `QNetworkReply*`，`handleReply()` 为它连接 `finished` 回调。此时界面可以继续响应操作。

`finished` 表示请求结束，成功和失败都会触发。进入回调后，先看 `reply->error()`。下面是 Qt 未报告错误时执行的关键语句。

```cpp
QByteArray bytes = reply->readAll();
QJsonDocument doc = QJsonDocument::fromJson(bytes);
responseObj = doc.object();
success = true;
```

注意最后一行。设置 `success` 前没有检查 JSON 是否解析成功。即使收到的是 HTML，程序仍可能把 `success` 设为 `true`，随后才因找不到 `data` 而报告失败。进入网络错误分支时，即使能读到错误正文，`success` 也为 `false`。

**为什么调试时要在类型转换前看原始值？** `doc.object()` 遇到顶层数组或解析失败都会给出空对象。如果只看 `responseObj`，很难分辨服务端返回了空对象、数组，还是一段无法解析的文本。先检查 `doc`，再跟进登录分支，就能分清解析失败和字段缺失。

核对 HTTP 状态码时看 `statusCode` 变量。日志里的 `RESPONSE 200 OK` 是固定文字。调试时关注错误类型和字段结构，避免展示含账号、密码或 Token 的原始日志。

### 2. 为什么第二个登录分支没有执行？

`HttpManager` 发出 `apiResponse(originalUrl, success, responseObj, errorMsg)`。在 `AuthService` 的构造函数中，可以找到对应的信号连接。

```cpp
connect(HttpManager::instance(), &HttpManager::apiResponse, this, &AuthService::onApiResponse);
```

沿这条连接进入 `onApiResponse()`，搜索 `url.contains("/auth/login")`。这里有两个名称相近的槽函数，文件末尾的 `onHttpResponse()` 没有参与这次调用。

```cpp
// 省略分支内部实现，只看同一条条件链中的判断顺序。
else if (url.contains("/auth/login"))
{
    // 先检查 success，再检查 data 和其中的 access_token
}
else if (url.contains("/auth/login"))
{
    // 这里还可以尝试读取顶层 access_token
}
```

两处注释分别写着扫码登录和账号密码登录，判断条件却完全相同。账号密码请求也会先命中第一处。即使这个分支处理失败，程序也不会再试第二处。

因此 B 会提示 `Invalid login response`。如果把 `access_token` 放进 `data`，但值为空字符串，程序就会通过结构检查，在第 3 项提示 `Token is empty`。

### 3. 成功后，凭据去了哪里？

Token 是服务端签发的访问凭据。以 A 为例，`AuthService` 读到 `DEMO` 后，在前面加上 `Bearer` 和一个空格，得到 `Bearer DEMO`。已有这个前缀时不会重复添加。

1. **更新内存中的凭据。** `AuthService` 调用 [UserContext.h](../../Net/Http/UserContext.h) 中的 `setToken()`，把 `Bearer DEMO` 写入当前会话。
2. **尝试保存用户信息。** `AuthService` 调用 [UserMgr.cpp](../../UI/Login/UserMgr.cpp) 中的 `saveUser()`。如果账号为空且用户 ID 为 0，函数会直接返回。即使这次没有写入用户记录，`AuthService` 仍会发出 `loginSuccess`。
3. **补齐账号并查询资料。** 账号密码登录时，登录窗口收到信号后会在 `handleLoginSuccess()` 中填入账号，再次调用 `saveUser()`，然后发起资料查询。`HttpManager::prepareRequest()` 从 `UserContext` 取出凭据，写入 `Authorization` 请求头。

**`loginSuccess` 表示客户端接受了登录响应。** 它不能证明用户记录已经写入文件，也不能说明资料查询已完成。首次启动时，[main.cpp](../../main.cpp) 要等登录窗口发出 `loginCompleted` 才会创建工作台。

## 四、实践验证

先只看下表的前三列，预测每组输入会停在哪一步，再与后两列对照。文末的离线脚本一次运行十组样例，首轮只需核对以下四组。

| 组别 | `success` | 响应正文 | 实验输出 | 判断依据 |
| --- | --- | --- | --- | --- |
| A | `true` | `{"data":{"access_token":"DEMO"}}` | `loginSuccess` | 三项都通过 |
| B | `true` | `{"access_token":"DEMO"}` | `Invalid login response` | 第 2 项，缺少 `data` |
| E | `true` | `{"data":{"access_token":""}}` | `Token is empty` | 第 3 项，字符串为空 |
| I | `false` | `{"msg":"request failed"}` | `loginFailed(errorMsg)` | 第 1 项，直接报告请求失败 |

比较 A 和 B，只有字段层级变了。比较 A 和 E，只有字符串内容变了。I 在第一步就停止了，正文里的 `msg` 可以影响错误提示，无法改变登录结果。

脚本使用 Qt 解析给定的正文，由 `result()` 模拟项目中的三个判断。`success` 是预设输入，实验不会发出网络请求。输出里的 `root` 表示顶层类型，`data` 一列中的 `missing` 表示缺少这个键，`other` 表示值的类型不符合要求。

## 五、学习检验

1. Qt 报告 `NoError`，正文是 `[]`。程序会继续等待数据吗？怎样区分这种情况和收到 HTML？
2. 客户端已经提示 `Token is empty`，应该先检查哪个字段？如果它的值是数字 `123`，会怎样？
3. 怎样向别人解释“登录成功了，却还没看到工作台”？

**参考答案**

1. `finished` 已经到达，无需等待。`[]` 能解析为数组，HTML 解析失败。在 `doc.object()` 前查看 `doc.isArray()` 和 `doc.isNull()`。转换之后两者都得到空对象，最终都因缺少 `data` 而失败。
2. 前两项已通过。查看 `data` 里 `access_token` 的原始值，区分字段缺失、类型不对和空字符串。对数字 `123` 调用 `toString()` 会得到空字符串，仍会触发这条提示。
3. 先确认 `AuthService` 发出了 `loginSuccess`，再看登录窗口是否已发出 `loginCompleted`。这两个信号之间还有资料查询等异步操作。

## 选读　离线实验脚本

在 **x64 开发者 PowerShell** 中复制整个代码块运行。脚本使用 Qt 6 MSVC x64 套件的 Debug 版 Qt Core。它先读取上一单元的 `$qt`，再尝试 `QTDIR`，都未设置时会提示输入套件根目录。编译产物位于系统临时目录，结束后恢复终端的 `PATH`。

```powershell
if (-not $qt) { $qt = $env:QTDIR }
if (-not $qt) { $qt = Read-Host '输入 Qt 6 的 MSVC x64 套件根目录' }
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { throw '请使用 x64 开发者 PowerShell' }
if (-not (Test-Path "$qt/lib/Qt6Cored.lib")) { throw '请核对 Qt 路径和 Debug 开发库' }

$lab = Join-Path $env:TEMP ("CourseStudio-01-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null
@'
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <cstdio>

const char* result(bool success, const QJsonObject& response)
{
    if (!success) return "loginFailed(errorMsg)";
    const auto data = response.value("data");
    if (!data.isObject()) return "Invalid login response";
    const auto token = data.toObject().value("access_token").toString();
    if (token.isEmpty()) return "Token is empty";
    return "loginSuccess";
}

void check(const char* id, bool success, const char* body)
{
    const auto doc = QJsonDocument::fromJson(body);
    const char* root = doc.isObject() ? "object" : (doc.isArray() ? "array" : "invalid");
    const auto response = doc.object();
    const auto data = response.value("data");
    const char* kind = data.isUndefined() ? "missing" : (data.isObject() ? "object" : "other");
    std::printf("%s   %-5s   %-7s   %-7s   %s\n", id, success ? "true" : "false",
                root, kind, result(success, response));
}

int main()
{
    std::puts("ID  success root      data      result");
    check("A", true,  R"({"data":{"access_token":"DEMO"}})");
    check("B", true,  R"({"access_token":"DEMO"})");
    check("C", true,  R"({"data":{}})");
    check("D", true,  R"({"data":{"access_token":123}})");
    check("E", true,  R"({"data":{"access_token":""}})");
    check("F", true,  R"({"data":[]})");
    check("G", true,  R"([])");
    check("H", true,  "<html>unavailable</html>");
    check("I", false, R"({"msg":"request failed"})");
    check("J", true,  R"({"msg":"request failed"})");
}
'@ | Set-Content -LiteralPath "$lab/demo.cpp" -Encoding UTF8

$files = @("/Fo$lab/demo.obj", "/Fe$lab/demo.exe", "$lab/demo.cpp", "$qt/lib/Qt6Cored.lib")
cl.exe /nologo /std:c++20 /Zc:__cplusplus /permissive- /EHsc /utf-8 /MDd "/I$qt/include" @files
if ($LASTEXITCODE -ne 0) { throw '编译失败，请查看上方错误' }
$oldPath = $env:Path
try {
    $env:Path = "$qt/bin;$oldPath"
    & "$lab/demo.exe"
    if ($LASTEXITCODE -ne 0) { throw '示例运行失败，请检查 Qt 运行库' }
} finally {
    $env:Path = $oldPath
}
```
