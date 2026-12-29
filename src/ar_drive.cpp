// ============================================================
//  ar_drive.cpp  ——  AR 开车小游戏（第一版：传统 CV 版）
//
//  流程：
//    摄像头 -> 肤色分割 -> 找两只手 -> 算手连线角度 -> 当方向盘转角
//           -> 画出虚拟方向盘 + 公路 -> 方向盘越大越快 / 转角决定弯
//
//  为什么第一版用肤色而不是深度学习？
//    · 全部是 OpenCV 基础 API，适合边玩边学
//    · 不需要下载任何模型文件
//    · 缺点：袖口、光照、背景里的木色/橙色会干扰 —— 这正是第二版换
//      MediaPipe 手部关键点模型的动机
//
//  运行：
//    ar_drive.exe                          默认摄像头
//    ar_drive.exe --cam 1 --size 640x480   指定设备号/分辨率
//    ar_drive.exe --url http://192.168.2.179:4747/video   手机 WiFi 摄像头
//    ar_drive.exe --url ... --save out --frames 30        网络流存 30 帧后退出（测试用）
//    ar_drive.exe --images calib_images --save out        离线处理图片（不开窗口）
//    ar_drive.exe ... --no-mirror --no-preview            关闭镜像 / 角落摄像头预览
//
//  按键：ESC 退出 | d 肤色掩码 | c 设零点 | v 摄像头预览 | m 镜像
//
//  为什么实时模式默认“镜像 + 预览”？
//    · 摄像头（尤其是后置）对着自己时，镜像后画面才像照镜子：
//      你的右手在画面右边，顺时针转方向盘 = 右转，方向不会反
//    · 后置摄像头时手机屏幕朝外看不到自己，所以在 PC 画面右下角放一个小预览
// ============================================================
// windows.h 会把 min/max 定义成宏，导致 std::max(...) 编译不过，
// 所以在包含任何 Windows 头之前先关掉它。
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <opencv2/opencv.hpp>
#include <iostream>
#include <iomanip>
#include <string>
#include <vector>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include "platform_init.h"
#include "mjpeg_http.h"

// ------------------------------------------------------------
//  0. 可调参数：玩的时候先改这里
// ------------------------------------------------------------
namespace {
const char* kWin = "AR Drive";

struct Config {
#ifdef _WIN32
    int    camIndex   = 1;              // Windows：DroidCam 在你这台机上是 1，普通摄像头一般是 0
#else
    int    camIndex   = 0;              // macOS / Linux：内置摄像头一般是 0
#endif
    std::string url;                    // 非空则连接网络 MJPEG（优先级高于 camIndex）
    bool   mirror     = true;           // 水平镜像，让摄像头画面像镜子（实时模式默认开）
    bool   showPreview = true;          // 右下角显示摄像头原始画面小窗（实时模式默认开）
    cv::Size frameSize{ 640, 480 };     // 想做高画质可改 1280x720，但帧率会掉
    double minHandArea = 0.004;         // 手的最小面积（占整帧比例），太小会把噪点当手
    double maxHandArea = 0.30;          // 手的最大面积
    float  deadZoneDeg = 2.0f;          // 转角死区，防止手抖
    float  smoothAlpha = 0.35f;         // 一阶低通滤波系数，越大越跟手、越小越平滑
    float  wheelGain   = 0.42f;         // 虚拟方向盘半径 = 双手间距 * 0.5 * 这个系数
};
} // namespace

// ------------------------------------------------------------
//  1. 肤色分割：BGR -> YCrCb 阈值（并用 HSV 兜一层）
//     学到的东西：cvtColor / inRange / bitwise_* / morphologyEx
// ------------------------------------------------------------
cv::Mat skinMask(const cv::Mat& bgr) {
    cv::Mat blurred;
    cv::GaussianBlur(bgr, blurred, cv::Size(5, 5), 0);   // 先模糊，抑制噪点

    // YCrCb 空间里肤色聚在很窄的一块，比 RGB 稳定得多
    cv::Mat ycrcb;
    cv::cvtColor(blurred, ycrcb, cv::COLOR_BGR2YCrCb);
    cv::Mat mask;
    cv::inRange(ycrcb, cv::Scalar(0, 133, 77), cv::Scalar(255, 173, 127), mask);

    // HSV 空间再算一次，两者取交集：能挡掉大部分“暖色物体”
    cv::Mat hsv, h1, h2, hsvMask;
    cv::cvtColor(blurred, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(0,   40, 60), cv::Scalar(25,  255, 255), h1); // 橙色系
    cv::inRange(hsv, cv::Scalar(160, 40, 60), cv::Scalar(180, 255, 255), h2); // 红色跨 0 度，补一段
    cv::bitwise_or(h1, h2, hsvMask);
    cv::bitwise_and(mask, hsvMask, mask);

    // 形态学：开运算去小噪点，闭运算补洞
    const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(7, 7));
    cv::morphologyEx(mask, mask, cv::MORPH_OPEN,  kernel);
    cv::morphologyEx(mask, mask, cv::MORPH_CLOSE, kernel);
    return mask;
}

// ------------------------------------------------------------
//  2. 在掩码里找两只手
//     学到的东西：findContours / boundingRect / moments / contourArea
// ------------------------------------------------------------
struct HandPair {
    bool found = false;
    cv::Point2f pt[2];                            // [0] 左手, [1] 右手（按 x 排序）
    std::vector<std::vector<cv::Point>> shapes;   // 命中的两个轮廓，用来画轮廓
};

// 手臂通常连在手上一起被算成肤色块，这里取“轮廓上半部分”的重心当作手的位置。
// 这是个便宜的小技巧，第二版换成关键点后就删掉。
cv::Point2f handPointOf(const std::vector<cv::Point>& contour) {
    const cv::Rect r = cv::boundingRect(contour);
    const int yLimit = r.y + static_cast<int>(r.height * 0.40);
    cv::Point2f sum(0.f, 0.f);
    int n = 0;
    for (const cv::Point& p : contour) {
        if (p.y <= yLimit) { sum.x += p.x; sum.y += p.y; ++n; }
    }
    if (n > 0) return { sum.x / n, sum.y / n };

    const cv::Moments m = cv::moments(contour);
    return { static_cast<float>(m.m10 / m.m00), static_cast<float>(m.m01 / m.m00) };
}

HandPair findHands(const cv::Mat& mask) {
    HandPair res;
    const double frameArea = static_cast<double>(mask.rows) * mask.cols;
    const double minArea = frameArea * 0.004;    // Config.minHandArea 同步改这里
    const double maxArea = frameArea * 0.30;

    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(mask.clone(), contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

    struct Cand { double area; cv::Point2f c; std::vector<cv::Point> shape; };
    std::vector<Cand> cands;
    for (const auto& c : contours) {
        const double a = cv::contourArea(c);
        if (a < minArea || a > maxArea) continue;
        cands.push_back({ a, handPointOf(c), c });
    }

    // 面积大的优先，但要保证两只手在水平方向上有一定间隔，否则可能只是同一只手
    std::sort(cands.begin(), cands.end(),
              [](const Cand& a, const Cand& b) { return a.area > b.area; });

    const float minSep = mask.cols * 0.08f;
    Cand picked[2];
    int got = 0;
    for (const Cand& c : cands) {
        if (got == 1 && std::abs(c.c.x - picked[0].c.x) < minSep) continue;
        picked[got++] = c;
        if (got == 2) break;
    }
    if (got < 2) return res;

    // 按 x 排成 左 / 右
    if (picked[0].c.x > picked[1].c.x) std::swap(picked[0], picked[1]);
    for (int i = 0; i < 2; ++i) {
        res.pt[i] = picked[i].c;
        res.shapes.push_back(picked[i].shape);
    }
    res.found = true;
    return res;
}

// ------------------------------------------------------------
//  3. 双手连线角度 -> 方向盘转角
//     图像坐标 y 轴向下，所以 atan2 得到的正角 = 屏幕上顺时针 = 右打方向
// ------------------------------------------------------------
float steeringDeg(const HandPair& h) {
    const float dx = h.pt[1].x - h.pt[0].x;
    const float dy = h.pt[1].y - h.pt[0].y;
    return std::atan2(dy, dx) * 180.f / static_cast<float>(CV_PI);
}

// ------------------------------------------------------------
//  4. 一阶低通滤波：让方向盘不抖但也不迟钝
// ------------------------------------------------------------
struct LowPass {
    float value = 0.f;
    bool  primed = false;
    float push(float v, float alpha) {
        if (!primed) { value = v; primed = true; return value; }
        value += alpha * (v - value);
        return value;
    }
};

// ------------------------------------------------------------
//  5. 画虚拟方向盘（半透明叠加）
//     学到的东西：Mat 图层 / circle / line / addWeighted
// ------------------------------------------------------------
void drawWheel(cv::Mat& img, cv::Point2f center, float radius, float angleDeg) {
    if (radius < 20.f) return;
    cv::Mat layer = cv::Mat::zeros(img.size(), img.type());
    const cv::Scalar rim(235, 235, 235), body(70, 70, 70), spoke(220, 220, 220);

    cv::circle(layer, center, cvRound(radius), body, cv::FILLED, cv::LINE_AA);
    cv::circle(layer, center, cvRound(radius), rim, std::max(3, cvRound(radius * 0.09f)), cv::LINE_AA);

    for (int k = 0; k < 3; ++k) {                       // 三根辐条，整体随角度旋转
        const float a = static_cast<float>((angleDeg - 90.0 + k * 120.0) * CV_PI / 180.0);
        const cv::Point2f p(center.x + std::cos(a) * radius * 0.95f,
                            center.y + std::sin(a) * radius * 0.95f);
        cv::line(layer, center, p, spoke, std::max(4, cvRound(radius * 0.10f)), cv::LINE_AA);
    }

    const float a0 = static_cast<float>((angleDeg - 90.0) * CV_PI / 180.0);  // 顶部红点，看清转了多少
    cv::circle(layer, cv::Point2f(center.x + std::cos(a0) * radius * 0.84f,
                                  center.y + std::sin(a0) * radius * 0.84f),
               std::max(4, cvRound(radius * 0.07f)), cv::Scalar(0, 60, 255), cv::FILLED, cv::LINE_AA);

    cv::addWeighted(img, 1.0, layer, 0.55, 0.0, img);    // 55% 不透明度
}

// ------------------------------------------------------------
//  5.5 把检测结果画到任意一张图上（游戏画面和摄像头预览共用）
//      绿色点 = 算法认为的“手的位置”，橙色 = 命中的肤色轮廓，
//      紫色 = 双手原始连线。方向盘用的是滤波后的角度，所以紫线和轮子
//      短暂不一致是正常的（平滑滞后）。
// ------------------------------------------------------------
void drawHands(cv::Mat& img, const HandPair& hands) {
    if (!hands.found) return;
    for (int i = 0; i < 2; ++i) {
        cv::circle(img, hands.pt[i], 6, cv::Scalar(0, 255, 0), cv::FILLED, cv::LINE_AA);
        cv::polylines(img, hands.shapes[i], true, cv::Scalar(0, 200, 255), 2, cv::LINE_AA);
    }
    cv::line(img, hands.pt[0], hands.pt[1], cv::Scalar(255, 0, 255), 2, cv::LINE_AA);
}

// ------------------------------------------------------------
//  6. 画公路：越靠近底部越宽 = 透视假象；远处随 curve 弯，近处随 lateral 漂
//     学到的东西：fillPoly / polylines / fmod 做滚动动画
// ------------------------------------------------------------
void drawRoad(cv::Mat& img, float lateral, float curve, float scroll) {
    const int W = img.cols, H = img.rows;
    const int horizon = cvRound(H * 0.44);
    const float horizonF = static_cast<float>(horizon);
    const float spanF = static_cast<float>(H - horizon);

    // 天空 / 草地
    for (int y = 0; y < horizon; ++y) {                      // 简单渐变天空
        const float k = y / horizonF;
        img.row(y).setTo(cv::Scalar(150 - 40 * k, 120 - 30 * k, 90 - 20 * k));
    }
    img.rowRange(horizon, H).setTo(cv::Scalar(70, 105, 70));

    // 路面中心线：t=0 在灭点，t=1 在画面底部（车头位置）
    auto centerAt = [&](float t) {
        const float bend = (1.f - t) * (1.f - t);            // 越远弯得越多
        return W * 0.5f + curve * bend * W * 0.55f - lateral * t * W * 0.28f;
    };

    std::vector<cv::Point> left, right;
    for (int y = horizon; y < H; ++y) {
        const float t = (y - horizon) / spanF;
        const float halfW = 4.f + std::pow(t, 1.4f) * W * 0.40f;   // 路面半宽
        const float cx = centerAt(t);
        left .emplace_back(cvRound(cx - halfW), y);
        right.emplace_back(cvRound(cx + halfW), y);
    }
    std::vector<cv::Point> poly = left;
    poly.insert(poly.end(), right.rbegin(), right.rend());
    cv::fillPoly(img, std::vector<std::vector<cv::Point>>{ poly }, cv::Scalar(78, 78, 82), cv::LINE_8);

    cv::polylines(img, std::vector<std::vector<cv::Point>>{ left },  false, cv::Scalar(235, 235, 235), 2, cv::LINE_AA);
    cv::polylines(img, std::vector<std::vector<cv::Point>>{ right }, false, cv::Scalar(235, 235, 235), 2, cv::LINE_AA);

    // 中间虚线：scroll 让它们朝观众跑
    for (int i = 0; i < 12; ++i) {
        float t0 = std::fmod(i / 12.f + scroll, 1.f);
        float t1 = std::min(1.f, t0 + 0.05f);
        if (t0 < 0.03f) continue;
        const int y0 = horizon + cvRound(t0 * spanF);
        const int y1 = horizon + cvRound(t1 * spanF);
        cv::line(img, cv::Point(cvRound(centerAt(t0)), y0),
                      cv::Point(cvRound(centerAt(t1)), y1),
                 cv::Scalar(240, 240, 240), 2, cv::LINE_AA);
    }

    // 车头：底部一块深色，营造“坐在车里”的感觉
    cv::ellipse(img, cv::Point(W / 2, H + cvRound(H * 0.16)),
                cv::Size(cvRound(W * 0.62), cvRound(H * 0.22)),
                0, 0, 180, cv::Scalar(40, 40, 44), cv::FILLED, cv::LINE_AA);
}

// ------------------------------------------------------------
//  main：采集 -> 处理 -> 显示
// ------------------------------------------------------------
int main(int argc, char** argv) {
    initConsole();
    Config cfg;

    std::string imageDir, saveDir;      // 非空表示走离线模式
    int maxFrames = 0;                  // >0 时处理这么多帧后退出（测试/截图用）
    int mirrorFlag = -1;                // -1=未指定，0/1=显式关闭/开启
    int previewFlag = -1;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--cam" && i + 1 < argc)        cfg.camIndex = std::atoi(argv[++i]);
        else if (a == "--url" && i + 1 < argc)   cfg.url     = argv[++i];
        else if (a == "--frames" && i + 1 < argc) maxFrames  = std::atoi(argv[++i]);
        else if (a == "--mirror")                 mirrorFlag = 1;
        else if (a == "--no-mirror")              mirrorFlag = 0;
        else if (a == "--preview")                previewFlag = 1;
        else if (a == "--no-preview")             previewFlag = 0;
        else if (a == "--images" && i + 1 < argc) imageDir = argv[++i];
        else if (a == "--save" && i + 1 < argc)   saveDir  = argv[++i];
        else if (a == "--size" && i + 1 < argc) {
            const std::string s = argv[++i];                 // 形如 1280x720
            const size_t x = s.find('x');
            if (x != std::string::npos) {
                try {
                    const int w = std::stoi(s.substr(0, x));
                    const int h = std::stoi(s.substr(x + 1));
                    if (w > 0 && h > 0) cfg.frameSize = cv::Size(w, h);
                } catch (const std::exception&) {
                    std::cout << "分辨率格式不对，应写成 1280x720" << std::endl;
                }
            }
        }
    }

    // 实时摄像头（本地或网络）默认：镜像 + 角落预览；
    // 离线图片默认都不开（要的话显式加 --mirror / --preview）
    const bool live = imageDir.empty();
    cfg.mirror     = (mirrorFlag  >= 0) ? (mirrorFlag  != 0) : live;
    cfg.showPreview = (previewFlag >= 0) ? (previewFlag != 0) : live;

    // ---- 取帧来源：图片目录 / 网络摄像头 / 本地摄像头 ----
    cv::VideoCapture cap;
    HttpMjpeg httpCam;
    std::vector<cv::String> files;
    if (!imageDir.empty()) {
        // 注意：cv::glob 每次调用都会先清空输出向量，所以多个扩展名要各自收集再合并
        for (const char* ext : { "/*.png", "/*.jpg", "/*.bmp" }) {
            std::vector<cv::String> tmp;
            cv::glob(imageDir + ext, tmp, false);
            files.insert(files.end(), tmp.begin(), tmp.end());
        }
        std::cout << "离线模式，图片数: " << files.size() << std::endl;
    } else if (!cfg.url.empty()) {
        // WiFi 手机摄像头：统一走 HttpMjpeg。Windows 用 WinHTTP 实现，
        // macOS/Linux 用 OpenCV 自带的 VideoCapture 实现，见 mjpeg_http.h
        std::string err;
        if (!httpCam.open(cfg.url, err)) {
            std::cout << "网络摄像头打开失败：\n" << err << std::endl;
            return -1;
        }
        std::cout << "网络摄像头: " << cfg.url << std::endl;
    } else {
#ifdef _WIN32
        // Windows：依次尝试 (camIndex,MSMF) (0,MSMF) (0,DSHOW)，哪个能开用哪个
        const int idx[] = { cfg.camIndex, 0, 0 };
        const int api[] = { cv::CAP_MSMF, cv::CAP_MSMF, cv::CAP_DSHOW };
        const int attempts = 3;
#else
        // macOS / Linux：用 OpenCV 默认后端（macOS 上就是 AVFoundation）
        const int idx[] = { cfg.camIndex, 0 };
        const int api[] = { cv::CAP_ANY, cv::CAP_ANY };
        const int attempts = 2;
#endif
        for (int k = 0; k < attempts && !cap.isOpened(); ++k) {
            if (k == 1 && cfg.camIndex == 0) continue;
            cap.open(idx[k], api[k]);
            if (cap.isOpened()) std::cout << "摄像头: index=" << idx[k] << " api=" << api[k] << std::endl;
        }
        if (!cap.isOpened()) { std::cout << "摄像头打开失败" << std::endl; return -1; }
        cap.set(cv::CAP_PROP_FRAME_WIDTH,  cfg.frameSize.width);
        cap.set(cv::CAP_PROP_FRAME_HEIGHT, cfg.frameSize.height);
        cap.set(cv::CAP_PROP_FPS, 30);
    }

    LowPass   angleFilter;
    float     zeroOffset = 0.f;         // 按 c 设零点
    float     steer = 0.f;              // 平滑后的方向盘角度（度）
    float     lateral = 0.f;            // 车在路上的横向位置，积分得到
    float     curve = 0.f;              // 当前弯道强度（会缓慢跟随 steer）
    float     scroll = 0.f;             // 虚线滚动偏移
    float     speedKmh = 70.f;          // 车速（会自己慢慢加到上限，打方向会掉速）
    bool      showMask = false;
    int       missFrames = 0;
    cv::Mat   frame;
    size_t    idx = 0;
    size_t    savedCount = 0;
    int       framesDone = 0;
    double    fps = 0;
    cv::namedWindow("AR Drive", cv::WINDOW_NORMAL);
    cv::resizeWindow("AR Drive", 1280, 720);
    while (true) {
        const int64 t0 = cv::getTickCount();

        // ---------- 取一帧 ----------
        if (!files.empty()) {
            if (idx >= files.size()) break;
            frame = cv::imread(files[idx++]);
            if (frame.empty()) continue;
        } else if (!cfg.url.empty()) {
            if (!httpCam.read(frame)) {
                std::cout << "网络摄像头读帧失败：手机端断开或 MJPEG 流结束" << std::endl;
                break;
            }
        } else {
            cap >> frame;
            if (frame.empty()) { std::cout << "读帧失败" << std::endl; break; }
        }

        // 水平镜像：后置摄像头对着自己时，镜像后的画面才像照镜子。
        // 这同时决定了转向的正负：镜像后双手顺时针转 = 正角 = 右转。
        if (cfg.mirror) cv::flip(frame, frame, 1);

        // ---------- 手部检测 ----------
        const cv::Mat mask = skinMask(frame);
        const HandPair hands = findHands(mask);

        // ---------- 角度 ----------
        if (hands.found) {
            missFrames = 0;
            const float raw = steeringDeg(hands) - zeroOffset;
            angleFilter.push(raw, cfg.smoothAlpha);
        } else {
            ++missFrames;
            if (missFrames > 15) angleFilter.push(0.f, 0.12f);   // 手离开画面就慢慢回正
        }
        steer = angleFilter.value;
        if (std::abs(steer) < cfg.deadZoneDeg) steer = 0.f;      // 死区

        // ---------- 画 ----------
        cv::Mat canvas = frame.clone();
        speedKmh = std::clamp(speedKmh + 0.25f - std::abs(steer) * 0.02f, 55.f, 180.f);
        curve  += 0.06f * (steer * 0.022f - curve);              // 弯道缓慢跟随，手感更顺
        scroll += speedKmh * 0.00022f;                           // 越快虚线跑得越快
        if (scroll > 1.f) scroll -= 1.f;
        lateral = std::clamp(lateral * 0.995f + steer * 0.0012f, -0.85f, 0.85f);

        drawRoad(canvas, lateral, curve, scroll);

        if (hands.found) {
            const float span = static_cast<float>(cv::norm(hands.pt[1] - hands.pt[0]));
            const cv::Point2f mid((hands.pt[0].x + hands.pt[1].x) * 0.5f,
                                  (hands.pt[0].y + hands.pt[1].y) * 0.5f);
            const float radius = std::clamp(span * 0.5f * cfg.wheelGain,
                                            55.f, canvas.rows * 0.42f);
            drawWheel(canvas, mid, radius, steer);
            drawHands(canvas, hands);
        } else {
            cv::putText(canvas, "Show both hands to the camera", cv::Point(20, canvas.rows / 2),
                        cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(0, 200, 255), 2, cv::LINE_AA);
        }

        // ---------- HUD ----------
        const double dt = (cv::getTickCount() - t0) / cv::getTickFrequency();
        fps = fps * 0.9 + (dt > 0 ? 1.0 / dt : 0.0) * 0.1;

        const int speedShow = cvRound(speedKmh);
        cv::putText(canvas, cv::format("STEER %+6.1f deg", steer), cv::Point(20, 30),
                    cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 255), 2, cv::LINE_AA);
        cv::putText(canvas, cv::format("SPEED %3d km/h", speedShow), cv::Point(20, 62),
                    cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 255), 2, cv::LINE_AA);
        cv::putText(canvas, cv::format("FPS %4.1f", fps), cv::Point(canvas.cols - 150, 30),
                    cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(200, 255, 200), 2, cv::LINE_AA);
        cv::putText(canvas, cfg.mirror ? "MIRROR ON" : "MIRROR OFF",
                    cv::Point(canvas.cols - 160, 62),
                    cv::FONT_HERSHEY_SIMPLEX, 0.55, cv::Scalar(180, 220, 255), 1, cv::LINE_AA);
        cv::putText(canvas, "ESC quit | d mask | c zero | v cam | m mirror",
                    cv::Point(20, canvas.rows - 16),
                    cv::FONT_HERSHEY_SIMPLEX, 0.55, cv::Scalar(180, 180, 180), 1, cv::LINE_AA);

        // ---------- 摄像头原画面小窗 ----------
        // 后置摄像头对着自己时，手机屏幕朝外看不到画面；这个右下角小窗把
        // 摄像头真实画面（含检测轮廓/绿点）显示出来，默认实时模式开启。
        if (cfg.showPreview) {
            cv::Mat preview = frame.clone();
            drawHands(preview, hands);              // 让小窗里也能看出绿点落在哪

            int pw = std::min(canvas.cols / 3, 320);
            int ph = cvRound(pw * static_cast<double>(frame.rows) / frame.cols);
            const int maxPh = canvas.rows / 3;
            if (ph > maxPh) {
                ph = maxPh;
                pw = cvRound(ph * static_cast<double>(frame.cols) / frame.rows);
            }
            if (pw > 0 && ph > 0) {
                // 注意：变量不能叫 small —— windows.h 里有 #define small char
                cv::Mat thumb;
                cv::resize(preview, thumb, cv::Size(pw, ph), 0, 0, cv::INTER_AREA);
                const int x = canvas.cols - pw - 12;
                const int y = canvas.rows - ph - 36;
                if (x >= 0 && y >= 0) {
                    thumb.copyTo(canvas(cv::Rect(x, y, pw, ph)));
                    cv::rectangle(canvas, cv::Rect(x, y, pw, ph),
                                  cv::Scalar(235, 235, 235), 1);
                    cv::putText(canvas, "CAMERA", cv::Point(x + 6, y + 18),
                                cv::FONT_HERSHEY_SIMPLEX, 0.45, cv::Scalar(0, 0, 0), 3, cv::LINE_AA);
                    cv::putText(canvas, "CAMERA", cv::Point(x + 6, y + 18),
                                cv::FONT_HERSHEY_SIMPLEX, 0.45, cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
                }
            }
        }

        // ---------- 输出 ----------
        if (!saveDir.empty()) {
            ++savedCount;
            const std::string out = saveDir + "/frame_" + std::to_string(savedCount) + ".png";
            cv::imwrite(out, canvas);
            std::cout << "frame " << savedCount << "  hands=" << (hands.found ? 1 : 0)
                      << "  steer=" << std::fixed << std::setprecision(1) << steer << std::endl;
        } else {
            cv::imshow(kWin, showMask ? mask : canvas);
            const int key = cv::waitKey(1);
            if (key == 27) break;
            if (key == 'd' || key == 'D') showMask = !showMask;
            if (key == 'c' || key == 'C') { if (hands.found) zeroOffset = steeringDeg(hands); }
            if (key == 'v' || key == 'V') cfg.showPreview = !cfg.showPreview;
            if (key == 'm' || key == 'M') cfg.mirror = !cfg.mirror;
        }

        ++framesDone;
        if (maxFrames > 0 && framesDone >= maxFrames) break;
    }
    return 0;
}
