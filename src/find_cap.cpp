// ============================================================
//  find_cap.cpp —— 找出这台电脑上能用的摄像头
//
//  用法：
//    find_cap.exe                              枚举 index 0~5（MSMF 和 DSHOW 各试一次）
//    find_cap.exe --max 10                     枚举到 index 10
//    find_cap.exe --url http://192.168.2.179:4747/video
//                                              测试 WiFi 手机摄像头（DroidCam）
//
//  找到设备/流以后会把第一帧存成 cap_*.png，方便直接打开看。
//  不用 imshow+waitKey(0) 是因为那样会卡在窗口里，不太好自动化测试。
//
//  为什么不是简单用 cv::VideoCapture(url) ?
//    这台机器的 OpenCV 没有编译 FFmpeg 插件，打不开 http:// 地址；
//    网络流改由 mjpeg_http.h 里的 WinHTTP 读取器处理。
// ============================================================
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <opencv2/opencv.hpp>
#include <iostream>
#include <string>
#include <vector>
#include "platform_init.h"
#include "mjpeg_http.h"

static bool testLocalCamera(int index, int api, const char* apiName) {
    cv::VideoCapture cap;
    if (!cap.open(index, api)) {
        std::cout << "  index " << index << "  " << apiName << "  打不开" << std::endl;
        return false;
    }

    cap.set(cv::CAP_PROP_FRAME_WIDTH, 640);
    cap.set(cv::CAP_PROP_FRAME_HEIGHT, 480);

    cv::Mat frame;
    if (!cap.read(frame) || frame.empty()) {
        std::cout << "  index " << index << "  " << apiName
                  << "  打开了但读不到画面" << std::endl;
        return false;
    }

    std::cout << "  index " << index << "  " << apiName << "  可用  "
              << frame.cols << "x" << frame.rows << std::endl;

    const std::string file = "cap_" + std::to_string(index) + "_" + apiName + ".png";
    if (cv::imwrite(file, frame))
        std::cout << "  已保存: " << file << std::endl;
    return true;
}

int main(int argc, char** argv) {
    initConsole();

    std::string url;
    int maxIndex = 5;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--url" && i + 1 < argc)       url = argv[++i];
        else if (a == "--max" && i + 1 < argc)  maxIndex = std::atoi(argv[++i]);
    }

    // ---------- 模式 1：测试网络摄像头 ----------
    if (!url.empty()) {
        HttpMjpeg cam;
        std::string err;
        if (!cam.open(url, err)) {
            std::cout << "网络摄像头不可用：\n" << err << std::endl;
            return 1;
        }

        // 取几帧，跳过可能的起始不完整帧
        cv::Mat frame;
        for (int i = 0; i < 5; ++i) {
            if (!cam.read(frame)) {
                std::cout << "连上了，但读帧失败（手机端断开？）" << std::endl;
                return 1;
            }
        }
        if (frame.empty()) {
            std::cout << "读到的画面是空的" << std::endl;
            return 1;
        }

        std::cout << "网络摄像头可用  " << frame.cols << "x" << frame.rows << std::endl;
        const std::string file = "cap_url.png";
        if (cv::imwrite(file, frame))
            std::cout << "已保存: " << file << std::endl;
        return 0;
    }

    // ---------- 模式 2：枚举本机摄像头 ----------
    std::cout << "枚举本机摄像头 index 0~" << maxIndex
              << "（每种 API 都试一次）" << std::endl;
    int found = 0;
    for (int i = 0; i <= maxIndex; ++i) {
        if (testLocalCamera(i, cv::CAP_MSMF,  "MSMF"))  ++found;
        if (testLocalCamera(i, cv::CAP_DSHOW, "DSHOW")) ++found;
    }
    std::cout << "共找到 " << found << " 个可用的设备/接口组合" << std::endl;
    if (found == 0) {
        std::cout << "提示：Windows 设置 -> 隐私 -> 摄像头，确认允许桌面应用访问；"
                     "手机摄像头还要确认 DroidCam 客户端已连接或 URL 未被占用。" << std::endl;
    }
    return 0;
}
