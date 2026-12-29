#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <opencv2/opencv.hpp>
#include <iostream>
#include <vector>
#include "platform_init.h"
#include "mjpeg_http.h"

int main(){
    //获取相机
    initConsole();
#ifdef _WIN32
    // Windows：手机 DroidCam 和电脑连在同一个 WiFi 时，直接读取手机的视频流。
    // 手机 IP 变了的话，把下面的地址改掉。
    const std::string url = "http://192.168.2.179:4747/video";
    HttpMjpeg cap;
    std::string err;
    if (!cap.open(url, err)) {
        std::cerr << "打开手机摄像头失败：\n" << err << std::endl;
        return -1;
    }
#else
    // macOS / Linux：直接打开本机摄像头（macOS 上一般是内置摄像头）。
    // macOS 第一次运行前，要在 系统设置 -> 隐私与安全性 -> 摄像头 里允许终端访问。
    cv::VideoCapture cap(0);
    if (!cap.isOpened()) {
        std::cerr << "打开摄像头失败" << std::endl;
        return -1;
    }
#endif

    cv::Mat frame;
    while (true)
    {
      
       bool hasData = cap.read(frame);
       if(!hasData){
            std::cerr << "读取不到帧" << std::endl;
            break;
       }

       cv::Mat flipFrame;

       cv::flip(frame, flipFrame, 1);

       cv::imshow("win", flipFrame);

       cv::Mat blured;
       
       //模糊图像，把图像颜色平均
       cv::GaussianBlur(flipFrame, blured, cv::Size(5,5), 0);
      

       //把颜色转换，从bgr 转为y cr cb
       cv::Mat ycc;
       cv::cvtColor(blured, ycc, cv::COLOR_BGR2YCrCb); 

       //筛选颜色
       cv::Mat mask; 
       cv::inRange(ycc, cv::Scalar(0, 133, 77), cv::Scalar(255, 173, 127), mask); 

       cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(7, 7));

       cv::morphologyEx(mask, mask, cv::MORPH_OPEN, kernel);

       cv::morphologyEx(mask, mask, cv::MORPH_CLOSE, kernel);

       cv::imshow("mask", mask);

       std::vector<std::vector<cv::Point>> counters;

       cv::findContours(mask.clone(), counters, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

       cv::drawContours(flipFrame, counters, -1, cv::Scalar(0, 255, 2), 2);

       cv::imshow("counters", flipFrame);

       int key = cv::waitKey(1);

       if(key == 27){
          break;
       }

    }

    return 0;
    

}
