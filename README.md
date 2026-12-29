# AR Drive · OpenCV 手写练习

用摄像头看双手，把两只手的连线当作方向盘，在画面里画出虚拟方向盘和公路。

这个仓库包含：

| 文件 | 说明 |
|---|---|
| [src/ar_drive.cpp](src/ar_drive.cpp) | 完整参考版（第一版传统 CV：肤色分割 → 轮廓 → 两只手 → 角度 → 方向盘/公路） |
| [src/ar_drive_manual.cpp](src/ar_drive_manual.cpp) | 从零手写的学习版，目前做到肤色 mask + 轮廓 |
| [src/mjpeg_http.h](src/mjpeg_http.h) | 网络摄像头（DroidCam MJPEG）读取器，Windows 用 WinHTTP，macOS/Linux 用 OpenCV `VideoCapture` |
| [src/platform_init.h](src/platform_init.h) | 控制台 UTF-8 初始化（非 Windows 上是空函数） |
| [src/find_cap.cpp](src/find_cap.cpp)、[src/cam_cap.cpp](src/cam_cap.cpp)、[src/capture_calib.cpp](src/capture_calib.cpp) | Windows 摄像头探测/采集小工具（只在 Windows 构建） |
| [docs/ar_drive_notes.md](docs/ar_drive_notes.md) | 详细的原理与调试笔记 |
| `samples/synth/` | 不用摄像头也能跑的合成测试图 |

## 需要的环境

- CMake ≥ 3.10
- OpenCV 4.x（带 C++ 头文件和库）
- 支持 C++17 的编译器

### Windows

- Visual Studio（或 VS Build Tools）的 C++ 工具链
- OpenCV（本项目在 Windows 上用 vcpkg 安装）

首次配置（把 `<vcpkg>` 换成你的 vcpkg 路径）：

```powershell
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
```

构建单个程序（`-- /p:TrackFileAccess=false` 是可选的，用于绕开受限环境里 MSBuild 文件跟踪器的问题）：

```powershell
cmake --build build --config Release --target ar_drive_manual -- /p:TrackFileAccess=false
cmake --build build --config Release --target ar_drive        -- /p:TrackFileAccess=false
```

运行（在当前这台 Windows 机器上，手机 DroidCam 是视频源）：

```powershell
# 手写学习版：读取手机 MJPEG 流
.\build\Release\ar_drive_manual.exe

# 完整参考版：手机流
.\build\Release\ar_drive.exe --url http://<手机IP>:4747/video

# 完整参考版：本机摄像头（HP 内置摄像头在这台机器上目前被 Windows 拒绝，DroidCam 虚拟摄像头编号是 1）
.\build\Release\ar_drive.exe --cam 0
```

> 用手机 DroidCam 时：手机和电脑连同一个 WiFi，手机上的 DroidCam 保持打开；
> **电脑上的 DroidCam Client 不要打开**，否则手机会返回 "DroidCam is Busy"。
> 手机 IP 变了要改 [src/ar_drive_manual.cpp](src/ar_drive_manual.cpp) 里的 URL，或在 `ar_drive` 命令行用 `--url` 传新地址。

### macOS

```bash
xcode-select --install
brew install cmake opencv
```

配置与构建（Homebrew 的 OpenCV 自带 FFmpeg；`brew --prefix` 会给出正确的 Intel/Apple Silicon 路径）：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DOpenCV_DIR="$(brew --prefix opencv)/lib/cmake/opencv4"
cmake --build build -j
```

运行：

```bash
# 手写学习版：macOS 上自动使用内置摄像头（0 号）
./build/ar_drive_manual

# 完整参考版：内置摄像头
./build/ar_drive --cam 0

# 完整参考版：手机 DroidCam 网络流（依赖 OpenCV 的 FFmpeg 支持；不行就用内置摄像头）
./build/ar_drive --url http://<手机IP>:4747/video
```

macOS 第一次运行时会弹出摄像头授权请求，也可以到 **系统设置 → 隐私与安全性 → 摄像头** 里给终端（或 VS Code）打勾。如果第一次没弹出、画面打不开，先检查这一项再重开程序。

> 说明：其他平台（Linux 等）也能编译 `ar_drive` / `ar_drive_manual`，本机摄像头走 `cv::VideoCapture(0)`；
> 上面三个 Windows 专用小工具不会生成。macOS 的构建路径没有在本仓库的 Windows 开发机上实际跑过，
> 如果 `find_package(OpenCV)` 找不到 OpenCV，优先用上面带 `-DOpenCV_DIR=...` 的配置命令。

## 普通按键（完整版 `ar_drive`）

| 按键 | 作用 |
|---|---|
| `ESC` | 退出 |
| `d` | 显示/隐藏肤色掩码 |
| `c` | 以当前双手角度为零点 |
| `v` | 开关右下角摄像头预览小窗 |
| `m` | 开关镜像 |

常用命令行参数：`--cam N`、`--url URL`、`--size 1280x720`、`--images 目录 --save 输出目录`、`--frames N`。

## 提交到 Git 的注意事项

- `build/`、`.vscode/`、运行时抓图 `cap_*.png`、`calib_images_old/` 已在 [.gitignore](.gitignore) 中排除；
- 标定棋盘格照片 `calib_images/` 约 6.6 MB，体积较大且只用于相机标定练习，也不放进 Git（本地文件保留，需要时自己拷贝）；
- 不同系统的编译产物不能混用，克隆后请在本机重新配置、重新构建；
- 本机摄像头相关路径和编号是跟着机器变的：Windows 上手机 DroidCam 在 `ar_drive_manual.cpp` 里写的是局域网 IP，Mac 上默认用 0 号内置摄像头。
