#include <opencv2/opencv.hpp>
#include <iostream>
#include <cmath>
#include "platform_init.h"

int main() {
    initConsole();

    const cv::Size boardSize(10, 7);          // 内角点：10 列 x 7 行
    const float squareSize = 15.0f;           // 格子实际边长，单位 mm，量完后改成真实值
    const std::string imageGlob = "calib_images/*.png";
    const std::string outFile = "camera_params.yml";

    std::vector<cv::String> files;
    cv::glob(imageGlob, files);
    if (files.empty()) {
        std::cout << "没找到图片，请在项目根目录运行" << std::endl;
        return -1;
    }

    // 棋盘格在世界坐标系里的角点（Z=0 的平面）
    std::vector<cv::Point3f> objTemplate;
    for (int r = 0; r < boardSize.height; r++)
        for (int c = 0; c < boardSize.width; c++)
            objTemplate.emplace_back(c * squareSize, r * squareSize, 0.f);

    std::vector<std::vector<cv::Point3f>> objectPoints;
    std::vector<std::vector<cv::Point2f>> imagePoints;
    std::vector<std::string> usedFiles;
    cv::Size imageSize;

    for (const auto& f : files) {
        cv::Mat img = cv::imread(f);
        if (img.empty()) continue;

        if (imageSize == cv::Size()) imageSize = img.size();
        else if (img.size() != imageSize) {
            std::cout << "尺寸不一致，跳过: " << f << std::endl;
            continue;
        }

        cv::Mat gray;
        cv::cvtColor(img, gray, cv::COLOR_BGR2GRAY);
        std::vector<cv::Point2f> corners;
        bool found = cv::findChessboardCorners(
            gray, boardSize, corners,
            cv::CALIB_CB_ADAPTIVE_THRESH | cv::CALIB_CB_NORMALIZE_IMAGE);
        if (!found) {
            std::cout << "没检测到角点，跳过: " << f << std::endl;
            continue;
        }
        cv::cornerSubPix(gray, corners, cv::Size(11, 11), cv::Size(-1, -1),
                         cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 30, 0.01));

        imagePoints.push_back(corners);
        objectPoints.push_back(objTemplate);
        usedFiles.push_back(f);
    }

    std::cout << "有效图片: " << usedFiles.size() << " / " << files.size() << std::endl;
    if (usedFiles.size() < 10) {
        std::cout << "有效图片太少，至少需要 10 张" << std::endl;
        return -1;
    }

    cv::Mat K, dist;
    std::vector<cv::Mat> rvecs, tvecs;
    int flags = cv::CALIB_FIX_K3 | cv::CALIB_ZERO_TANGENT_DIST;
    double rms = cv::calibrateCamera(objectPoints, imagePoints, imageSize, K, dist, rvecs, tvecs, flags);

    std::cout << "\n整体重投影误差 RMS: " << rms << " 像素" << std::endl;
    std::cout << "内参矩阵 K:\n" << K << std::endl;
    std::cout << "畸变系数 (k1 k2 p1 p2 k3):\n" << dist << std::endl;

    // 每张图单独的误差，找出拖后腿的图片
    std::cout << "\n每张图的重投影误差:" << std::endl;
    for (size_t i = 0; i < objectPoints.size(); i++) {
        std::vector<cv::Point2f> proj;
        cv::projectPoints(objectPoints[i], rvecs[i], tvecs[i], K, dist, proj);
        double err = cv::norm(imagePoints[i], proj, cv::NORM_L2);
        double e = std::sqrt(err * err / proj.size());
        std::cout << "  " << usedFiles[i] << "  " << e << std::endl;
    }

    cv::FileStorage fs(outFile, cv::FileStorage::WRITE);
    fs << "image_width" << imageSize.width << "image_height" << imageSize.height
       << "camera_matrix" << K << "dist_coeffs" << dist << "rms" << rms;
    fs.release();
    std::cout << "\n已保存到 " << outFile << std::endl;

    // 去畸变前后对比
    cv::Mat orig = cv::imread(usedFiles[0]), und, both;
    cv::undistort(orig, und, K, dist);
    cv::putText(orig, "original", cv::Point(20, 40), cv::FONT_HERSHEY_SIMPLEX, 1.2, cv::Scalar(0, 255, 0), 2);
    cv::putText(und, "undistorted", cv::Point(20, 40), cv::FONT_HERSHEY_SIMPLEX, 1.2, cv::Scalar(0, 255, 0), 2);
    cv::hconcat(orig, und, both);
    cv::resize(both, both, cv::Size(), 0.5, 0.5);
    cv::imshow("compare", both);
    cv::waitKey(0);
    return 0;
}