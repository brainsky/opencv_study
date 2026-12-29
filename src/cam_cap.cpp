
#include <opencv2/opencv.hpp>
#include <iostream>

int main() {
    cv::VideoCapture cap(1, cv::CAP_MSMF);
    if (!cap.isOpened()) {
        std::cout << "MSMF open failed\n";
        return -1;
    }

    
    cv::Mat frame;
    while (true) {
        cap >> frame;
        if (frame.empty()) break;
        std::cout << "设备分辨率：" <<
                    frame.cols << "x" << frame.rows << std::endl;
        cv::imshow("phone", frame);
        if (cv::waitKey(30) == 27) break;
    }
    return 0;
}