#include <opencv2/opencv.hpp>
using namespace cv;
using namespace std;

int main() {
    VideoCapture cap(0);
    if(!cap.isOpened()){
        cout << "摄像头打开失败" << endl;
        return -1;
    }

    Mat frame;
    while (true)
    {
        cap >> frame;
        if(frame.empty()) break;
        imshow("Camera", frame);
        if(waitKey(30) == 27) break;
    }

    return 0;
    
}