#include <opencv2/opencv.hpp>
#include <iostream>

int main() {
    std::cout << "OpenCV版本: " << CV_VERSION << std::endl;
    cv::Mat img = cv::Mat::zeros(300, 300, CV_8UC3);
    cv::putText(img, "Hello OpenCV", cv::Point(30, 150),
                cv::FONT_HERSHEY_SIMPLEX, 1, cv::Scalar(0, 255, 0), 2);
    cv::imshow("Test", img);
    cv::waitKey(0);
    return 0;
}