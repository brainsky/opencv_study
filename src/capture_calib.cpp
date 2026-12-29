#include <opencv2/opencv.hpp>
#include <opencv2/core/utils/filesystem.hpp>
#include <iostream>
#include <cstdio>
#include "platform_init.h"

int main() {
    initConsole();

    const cv::Size boardSize(10, 7);               // 内角点数量（列 x 行），按你打印的棋盘格改
    const std::string outDir = "calib_images";
    cv::utils::fs::createDirectories(outDir);

    cv::VideoCapture cap(1, cv::CAP_MSMF);        // 编号和后端以探测结果为准
    cap.set(cv::CAP_PROP_FRAME_WIDTH, 1280);
    cap.set(cv::CAP_PROP_FRAME_HEIGHT, 720);
    if (!cap.isOpened()) {
        std::cout << "摄像头打开失败" << std::endl;
        return -1;
    }

    cv::Mat frame;
    int saved = 0;
    bool sizePrinted = false;

    while (true)
    {
     
        static int emptyCount = 0;
        cap >> frame;
        if (frame.empty()) {
            if (++emptyCount > 100) {
                std::cout << "连续读取失败，退出" << std::endl;
                break;
            }
            cv::waitKey(10);
            continue;
        }
        emptyCount = 0;

        if (!sizePrinted) {
            std::cout << "实际分辨率: " << frame.cols << "x" << frame.rows << std::endl;
            sizePrinted = true;
        }

        cv::Mat gray;
        cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);

        std::vector<cv::Point2f> corners;

        bool found = cv::findChessboardCorners(gray, boardSize, corners,
                                     cv::CALIB_CB_ADAPTIVE_THRESH | cv::CALIB_CB_NORMALIZE_IMAGE | cv::CALIB_CB_FAST_CHECK);
        cv::Mat display  = frame.clone();

        if(found){
            cv::cornerSubPix(gray, corners, cv::Size(11, 11), cv::Size(-1, -1),
                             cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 30, 0.01));
            cv::drawChessboardCorners(display, boardSize, corners, found);
        }

        std::string status = std::string(found ? "FOUND" : "NOT FOUND")
                           + "  saved: " + std::to_string(saved)
                           + "  [SPACE] save  [ESC] quit";
        cv::putText(display, status, cv::Point(20, 40), cv::FONT_HERSHEY_SIMPLEX, 0.9,
                    found ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 2);
        cv::imshow("calibration capture", display);

        int key = cv::waitKey(1);
        if (key == 27) break;

        if (key == ' ' && found) {
            char name[64];
            std::snprintf(name, sizeof(name), "%s/img_%03d.png", outDir.c_str(), saved);
            cv::imwrite(name, frame);              // 存原始画面，不含画上去的角点
            std::cout << "已保存 " << name << std::endl;
            saved++;
        }
    }
    return 0;
}