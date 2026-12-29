# AR 开车小游戏 · OpenCV 学习笔记

> 目标：摄像头看到你的双手 → 双手像握方向盘一样转动 → 画面里的虚拟方向盘跟着转、公路跟着弯。

第一版（现在这个）**完全不用深度学习**，全部是 OpenCV 基础 API。等这套跑顺了，再把「找手」换成手部关键点模型。

---

## 1. 怎么跑

在项目根目录（`D:\DevProgram\opencv`）：

```powershell
# 真实摄像头（DroidCam 在你这台机上是 index 1）
.\build\Debug\ar_drive.exe

# 手机 WiFi 摄像头（DroidCam 的 MJPEG 地址）；实际玩用 Release 版
.\build\Release\ar_drive.exe --url http://192.168.2.179:4747/video

# 指定设备号 / 分辨率
.\build\Debug\ar_drive.exe --cam 0 --size 1280x720

# 不用摄像头，拿样例图跑一遍（会自动存到 samples/out）
.\build\Debug\ar_drive.exe --images samples/synth --save samples/out
```

按键：`ESC` 退出 · `d` 肤色掩码 · `c` 设方向盘零点 ·
`v` 开关右下角摄像头预览 · `m` 开关镜像。

实时摄像头模式（`--cam` / `--url`）默认打开**镜像**和**右下角 CAMERA 小窗**，
离线图片模式默认都关。想固定关闭用 `--no-mirror` / `--no-preview`。

> 调试版（Debug）的 OpenCV 没有优化，帧率很低。同一组 3 张合成图：
> Debug 总耗时约 536 ms，Release 约 134 ms（Release 画面 FPS 27）。
> 所以正式玩请用 `build\Release\ar_drive.exe`。

重新编译：

```powershell
# 调试版
cmake --build build --config Debug --target ar_drive

# 实际玩的 Release 版
cmake --build build --config Release --target ar_drive
```

> 如果遇到 `TRK0002: 未能执行命令 CL.exe`，是 MSBuild 的文件跟踪器在受限环境里起不来，
> 加参数即可：`cmake --build build --config Debug --target ar_drive -- /p:TrackFileAccess=false`

---

## 2. 手机 WiFi 摄像头（DroidCam）

手机和电脑要连同一个 WiFi。先用 `find_cap` 探测，确认能取到一帧再开游戏：

```powershell
# 探测 URL；成功会保存一帧画面为 cap_url.png
.\build\Debug\find_cap.exe --url http://192.168.2.179:4747/video

# 正式玩
.\build\Release\ar_drive.exe --url http://192.168.2.179:4747/video

# 自动抓 30 帧存图后退出（不开窗口，适合测试）
.\build\Release\ar_drive.exe --url http://192.168.2.179:4747/video --save samples/out_url --frames 30
```

URL 模式的分辨率由手机端 DroidCam 的设置决定，`--size` 只对本地摄像头生效。

### 用后置摄像头时看不到自己

后置相机对着自己时，手机屏幕朝外，根本看不到构图。现在实时模式默认在
PC 游戏窗口右下角显示 `CAMERA` 小窗：里面是**摄像头原始画面 + 检测轮廓/绿点**，
按 `v` 开关。这样能直接看出绿点到底落在手上还是手臂上。

同时实时模式默认打开镜像（HUD 显示 `MIRROR ON`）。摄像头对着人时原始画面是左右反的：
镜像后你的右手在画面右边，双手顺时针转 = 正角 = 右转，方向才符合直觉。
如果 DroidCam 自身已经镜像过导致方向反了，按 `m` 切到 `MIRROR OFF`。

> 小窗显示的是摄像头画面，不是把摄像头当游戏背景。背景仍然是整屏虚拟公路。

### 坑 A：摄像头被占用，返回 “DroidCam is Busy”

`/video` 的 HTTP 状态码虽然是 200，但 Content-Type 是 `text/html`，正文是
`DroidCam is Busy`，不是视频流。DroidCam 同一时间只允许一个客户端取画面：
电脑上的 DroidCam 客户端、浏览器预览页或其它程序占着它，手机端就会报 Busy。

**现在程序会直接打印这个原因**。处理办法：关掉电脑端 DroidCam 客户端、
关掉浏览器里打开 `:4747` 的标签页、退出其它正在看摄像头的程序（必要时重启手机 App），
再重试。如果想保留电脑客户端预览，就别走 URL——客户端会把手机画面变成一个普通摄像头设备，
这时用 `find_cap.exe` 找它的 index，再用 `--cam N`。两种方式互斥。

### 坑 B：本机 OpenCV 没有 FFmpeg 插件，`VideoCapture("http://...")` 打不开

日志先显示 `FFMPEG(1000)` 优先级最高，随后出现：

```
load ...\opencv_videoio_ffmpeg4120_64d.dll => FAILED
CAP_IMAGES: File does not exist: http://192.168.2.179:4747/video
```

`CAP_IMAGES` 是 OpenCV 最后兜底的后端，把 URL 当图片文件名去“找文件”了。
这是这台机器的 vcpkg 安装没带 FFmpeg 插件 DLL，不是代码写法问题。

**解决**：不折腾 FFmpeg，直接用 Windows 自带的 WinHTTP 发 GET 请求拿字节流，
再用 `cv::imdecode` 解码，见 `src/mjpeg_http.h`。顺便学到：

- HTTP 请求与响应头、状态码（`WinHttpOpenRequest` / `WinHttpSendRequest` / `WinHttpReceiveResponse`）
- 分块传输 chunked（WinHTTP 自动解开，我们拿到的就是正文）
- MJPEG = `multipart/x-mixed-replace` 里一帧帧 JPEG
- JPEG 以 `FF D8` 开头、`FF D9` 结尾，按标记切帧
- `cv::imdecode(vector<uchar>, IMREAD_COLOR)`：内存里的压缩图片字节 → `cv::Mat`

### 顺手修的 `find_cap.cpp`

旧代码里循环变量 `i` 没被使用，`cv::VideoCapture cap(0, cv::CAP_DSHOW)`
十次都在开同一个 0 号设备。现在每个 index 都各试一次 MSMF 和 DSHOW，
打开后读一帧存成 `cap_<index>_<API>.png`；URL 用 `--url` 单独测。
不再调用 `imshow` + `waitKey(0)`，避免测试时卡在窗口里。

---

## 3. 数据流

```
摄像头帧 (BGR)
   │
   ├─ GaussianBlur           去噪，抑制孤立亮点
   ├─ cvtColor(BGR2YCrCb)    肤色在 YCrCb 里聚成一团，比 RGB 稳
   ├─ inRange                阈值分割 → 二值掩码
   ├─ cvtColor(BGR2HSV) + 两段 inRange + and   再用 HSV 兜一层（橙/红两段）
   ├─ morphologyEx(OPEN)     去掉小噪点
   ├─ morphologyEx(CLOSE)    补掉手上的洞
   │
   ├─ findContours           找连通块
   ├─ contourArea / boundingRect 过滤太小太大的块
   ├─ 取两块（左、右），算重心
   │
   ├─ atan2(dy, dx)          双手连线角度 = 方向盘转角
   ├─ 一阶低通滤波 + 死区    防抖
   │
   └─ 绘制：fillPoly 路面 / polylines 车道线 / circle+line 方向盘 / addWeighted 半透明
```

---

## 4. 代码地图：哪一段对应哪个知识点

| 代码位置 | 用到的 API | 学到什么 | 常见坑 |
|---|---|---|---|
| `skinMask()` | `GaussianBlur` | 卷积核越大越糊，5×5 是常用起点 | 模糊过度会让手指轮廓消失 |
| `skinMask()` | `cvtColor` + `inRange` | 颜色空间选择直接决定分割质量 | `inRange` 的上下界是 `Scalar`，三通道逐通道判断 |
| `skinMask()` | `bitwise_and/or` | 两个掩码取交集/并集 | 掩码必须是 `CV_8UC1` |
| `skinMask()` | `morphologyEx` | 开运算去噪、闭运算补洞 | 核太大会把细手指吃掉 |
| `findHands()` | `findContours` | `RETR_EXTERNAL` 只要外轮廓 | 它会**修改**输入图像，所以要 `mask.clone()` |
| `findHands()` | `contourArea` / `boundingRect` | 面积和包围盒做筛选 | `contourArea` 对自相交轮廓不准 |
| `findHands()` | `moments` | `m10/m00`、`m01/m00` 就是重心 | 面积为 0 会除零 |
| `steeringDeg()` | `atan2` | 图像坐标 y 向下，正角 = 屏幕上顺时针 | 别用 `atan`，会丢象限 |
| `LowPass` | 一阶滤波 | `v += α(target - v)`，α 越大越跟手 | α=1 等于不滤波，α→0 会拖影 |
| `drawWheel()` | `Mat::zeros` + `addWeighted` | 图层叠加做半透明 | `addWeighted` 要求两张图 size/type 一致 |
| `drawWheel()` | `circle/line/ellipse` | `LINE_AA` 抗锯齿，粗细为负表示填充 | 线宽必须 >0 才能画线 |
| `drawRoad()` | `fillPoly/polylines` | 多边形填充 + 折线 | 点类型要 `vector<Point>` |
| `drawRoad()` | `row().setTo()` | 原地改一块 ROI | 这是**原地修改**，会改到原图 |
| `main()` | `getTickCount/getTickFrequency` | 高精度计时，算 FPS | 用 `clock()` 分辨率不够 |
| `main()` | `VideoCapture::set` | 分辨率只是"请求"，驱动可以拒绝 | 要用 `frame.cols/rows` 读真实值 |
| `main()` | `cv::flip(frame, frame, 1)` | 水平镜像摄像头画面 | 摄像头对着自己时要镜像，否则左右和转向容易反 |
| `main()` | `cv::resize` + ROI `copyTo` | 把摄像头画面缩小贴到角落 | ROI 的宽高必须和源图一致 |
| `mjpeg_http.h open()` | `WinHttpOpen/Connect/OpenRequest/SendRequest/ReceiveResponse` | 发一个 HTTP GET，检查 200 与 Content-Type | 局域网地址要绕过系统代理；一定要设超时 |
| `mjpeg_http.h read()` | `WinHttpReadData` + `imdecode` | 流式收字节、按 JPEG 标记切帧、解码 | 数据是分块到达的，要自己缓冲；坏帧丢弃继续读 |
| `find_cap.cpp` | `VideoCapture::open(index, api)` | MSMF 与 DSHOW 是两个独立后端 | 同一个设备可能只被其中一个打开；循环变量别写漏 |

---

## 5. 这次真踩到的三个坑

**① `cv::glob` 每次调用都会清空输出 vector**

```cpp
cv::glob("dir/*.png", files);   // files 里有 3 个
cv::glob("dir/*.jpg", files);   // files 变成 0 个 —— png 被冲掉了
```
正确写法是每次用临时 vector 再合并（见 `main()` 里的循环）。

**② `windows.h` 把 `max` 定义成宏**

`std::max(3, x)` 会被展开成 `std::(3, x)`，报 `C2589: “(” 后面的非法标记`。
在包含任何 Windows 头之前 `#define NOMINMAX`（`platform_init.h` 里包含了 `windows.h`）。

**③ `cv::putText` 不支持中文**

它会画成 `????`。想显示中文得用 `opencv_contrib` 的 `freetype` 模块，或者把文字做成图片贴上去。所以界面先用英文。

另外几个容易忽略的点：

- `cv::Mat` 是**引用计数**的浅拷贝，`cv::Mat b = a;` 之后改 `b` 会改到 `a`；要独立副本用 `a.clone()`。
- 自己写死的中文路径 `std::string` 在 MSVC 下要 `/utf-8` 编译选项，`CMakeLists.txt` 里已经有了。
- `windows.h` 里还有 `#define small char`。变量名不能叫 `small`，
  否则 `cv::Mat small;` 会变成 `cv::Mat char;`，报 `C2628`。

---

## 6. 学习路线（按这个顺序做，每步都能看到效果）

**阶段 1 · 今天的代码** —— 颜色空间、阈值、形态学、轮廓、绘制。
把 `Config` 里的阈值当参数玩：`minHandArea` 调大调小、`smoothAlpha` 从 0.1 到 0.9 感受跟手程度。

**阶段 2 · 让它变稳** —— 手部检测的鲁棒性。
- 加 `cv::createTrackbar` 实时调肤色阈值（比改代码重编译快得多）
- 轮廓再加两个筛选：长宽比 `w/h`、凸包实心度 `area/convexHullArea`
- 用 `cv::calcHist` + 反向投影 `calcBackProject` 做自适应肤色（不同光照下更稳）
- 用 `cv::CamShift` 跟踪上一帧的手，减少逐帧全图搜索

**阶段 3 · 手部关键点（第二版的核心）** —— 引入 `cv::dnn`。
- 下载 MediaPipe 的 `palm_detection` + `hand_landmark` ONNX 模型
- `blobFromImage` → `net.setInput` → `net.forward` → 自己写 anchor 解码 + NMS
- 拿到 21 个关键点后，方向盘角度用「左右手食指根」连线，比肤色重心稳得多
- 顺带能识别张开/握拳，做「握住才生效」「松手回正」

**阶段 4 · 交互手感** —— 这是游戏好不好玩的关键。
- 平滑：指数滤波 → One Euro Filter（慢速时更稳、快速时更跟手）
- 丢帧：检测不到手时保持 N 帧再回正（代码里 `missFrames`）
- 延迟：本地摄像头可设 `CAP_PROP_BUFFERSIZE=1`；WiFi 摄像头本身延迟高，
  优先在手机端降分辨率/码率

**阶段 5 · 工程化**
- 采集与推理分线程（`std::thread` + 一个有界的帧队列）
- 参数外置到 yaml（用 `cv::FileStorage`，正好复用你 `camera_params.yml` 的写法）
- 性能剖析：`cv::getTickCount` 分段计时，先看哪一步最贵

---

## 7. 练习题（改完立刻能看到差别）

1. 把肤色阈值接到 6 个 trackbar 上，边拍边调，记录一组适合你房间光照的参数。
2. 在 `d` 掩码视图下，试着只保留 `YCrCb` 或只保留 `HSV`，比较哪个在背光时更稳。
3. 用 `cv::convexHull` + `cv::convexityDefects` 数一只手伸出了几根手指（经典课堂练习，配合阶段 2 的轮廓知识）。
4. 把 `drawWheel()` 的纯色轮毂换成一张 PNG 贴图：`warpAffine` 旋转 + `addWeighted` 叠加。
5. 给公路加「撞到路边就扣速」的规则：`|lateral| > 0.8` 时让 `speedKmh` 掉下来，屏幕闪红。
6. 把 `samples/synth` 里的图换成你自己拍的几张，验证角度算得对不对（这才是真正的测试）。

---

## 8. 当前版本的已知局限（别奇怪它为什么偶尔抽风）

- **靠肤色**：袖口、木桌、橙色杯子、暖色灯光都会骗过它。
- **手臂会被当成手**：`handPointOf()` 里"取轮廓上部 40% 的重心"是个权宜之计。
- **背景里有大面积肤色时会多出一个"手"**，于是角度乱跳。
- **深色皮肤 / 逆光**时阈值会失效，需要重新调。
- **网络流延迟**：目前是“读一帧 → 处理 → 再读一帧”，如果处理比手机推流慢，
  数据会在系统缓冲区里积压，延迟会慢慢变大；下一版可以加独立的抓帧线程并丢弃旧帧。

这些正是阶段 3 换关键点模型的理由——模型给的是"手在哪、几根手指"，不是"这块颜色像不像皮肤"。
