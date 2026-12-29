// ============================================================
//  mjpeg_http.h —— 读取网络摄像头 MJPEG 流（例如 DroidCam）
//                  http://<手机IP>:4747/video
//
//  同一个类 HttpMjpeg 在两个平台上用不同实现，调用方式完全一样：
//    cap.open(url, err) / cap.read(frame)
//
//  · Windows：自己用 WinHTTP 发 HTTP 请求，拿到 JPEG 字节流，
//    再用 cv::imdecode 解码成一帧 cv::Mat。
//    为什么？这台机器的 OpenCV 是 vcpkg 装的，没有带 FFmpeg 插件
//    （bin 目录里没有 opencv_videoio_ffmpeg4120_64d.dll），
//    VideoCapture 打不开 http:// 地址，只会退化成 CAP_IMAGES 去“找文件”。
//  · macOS / Linux：直接交给 OpenCV 的 cv::VideoCapture（需要 OpenCV 带 FFmpeg）。
//
//  数据流：
//    HTTP GET /video
//      -> WinHTTP 自动处理 HTTP 头、分块传输(chunked)
//      -> 字节流里夹着一帧一帧的 JPEG（FF D8 ... FF D9）
//      -> 按标记切出完整 JPEG -> cv::imdecode -> cv::Mat
//
//  教学点：
//    · cv::imdecode 的作用：内存里的压缩图片字节 -> Mat
//    · JPEG 文件以 FF D8 开头、FF D9 结尾（SOI / EOI 标记）
//    · WinHTTP 是 Windows 内置库，不用额外安装 ffmpeg
//
//  链接提示：MSVC 下用 #pragma comment 自动链上 winhttp.lib，
//  如果用别的编译器，需要自己加 -lwinhttp。
// ============================================================
#pragma once

// 两个平台的实现用 #ifdef 隔开，调用方（ar_drive / ar_drive_manual 等）不用改代码。
#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <winhttp.h>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

class HttpMjpeg {
public:
    HttpMjpeg() = default;
    ~HttpMjpeg() { close(); }

    // 不允许拷贝：句柄和缓冲区的所有权是唯一的
    HttpMjpeg(const HttpMjpeg&) = delete;
    HttpMjpeg& operator=(const HttpMjpeg&) = delete;

    // 连接并开始读取。失败时返回 false，原因写进 err。
    bool open(const std::string& url, std::string& err) {
        close();

        // ---------- 1. 解析 URL：主机、端口、路径 ----------
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[512] = {};
        wchar_t pathBuf[2048] = {};
        uc.lpszHostName   = hostBuf;
        uc.dwHostNameLength = _countof(hostBuf);
        uc.lpszUrlPath    = pathBuf;
        uc.dwUrlPathLength  = _countof(pathBuf);

        const std::wstring wurl = toWide(url);
        if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
            err = "URL 解析失败，应形如 http://192.168.2.179:4747/video";
            return false;
        }
        if (uc.nScheme != INTERNET_SCHEME_HTTP) {
            err = "目前只支持 http:// 地址（HTTPS 需另开 WinHTTP 的 secure 选项）";
            return false;
        }
        // WinHTTP 返回的长度不一定带结尾 0，这里自己转成 std::wstring
        const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
        std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
        if (path.empty()) path = L"/";

        // ---------- 2. 建立会话、连接和请求 ----------
        // NO_PROXY：局域网地址不走系统代理，否则容易被代理拦截
        session_ = WinHttpOpen(L"ARDrive/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session_) { err = lastErrorText("WinHttpOpen"); return false; }
        setTimeouts(session_);

        connect_ = WinHttpConnect(session_, host.c_str(), uc.nPort, 0);
        if (!connect_) { err = lastErrorText("WinHttpConnect"); close(); return false; }

        request_ = WinHttpOpenRequest(connect_, L"GET", path.c_str(), nullptr, nullptr, nullptr, 0);
        if (!request_) { err = lastErrorText("WinHttpOpenRequest"); close(); return false; }
        setTimeouts(request_);

        if (!WinHttpSendRequest(request_, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request_, nullptr)) {
            err = lastErrorText("发送请求/等待响应");
            close();
            return false;
        }

        // ---------- 3. 检查 HTTP 状态码 ----------
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request_, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        if (status != HTTP_STATUS_OK) {
            err = "HTTP 状态码 " + std::to_string(status) + "（正常应为 200）";
            close();
            return false;
        }

        // ---------- 4. 检查 Content-Type ----------
        // 正常是一条 MJPEG 流；如果打不开摄像头，DroidCam 会返回一个
        // “DroidCam is Busy” 的 HTML 页面（状态码仍然是 200），必须单独识别，
        // 否则看起来就像程序“连上了但读不到画面”。
        wchar_t typeBuf[256] = {};
        size = sizeof(typeBuf);
        WinHttpQueryHeaders(request_, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                            typeBuf, &size, WINHTTP_NO_HEADER_INDEX);
        const std::string contentType = toUtf8(std::wstring(typeBuf));

        std::string lower = contentType;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        const bool looksLikeJpeg = lower.find("multipart") != std::string::npos ||
                                   lower.find("image/jpeg") != std::string::npos ||
                                   lower.find("mjpeg") != std::string::npos ||
                                   lower.find("video") != std::string::npos;
        if (!looksLikeJpeg) {
            // 把 HTTP 正文读一点出来：里面通常会写 “DroidCam is Busy”
            std::string body;
            for (int i = 0; i < 8; ++i) {
                char tmp[1024];
                DWORD got = 0;
                if (!WinHttpReadData(request_, tmp, sizeof(tmp), &got) || got == 0) break;
                body.append(tmp, got);
            }
            if (body.find("Busy") != std::string::npos ||
                body.find("busy") != std::string::npos) {
                err = "DroidCam 摄像头正被占用（服务器返回 DroidCam is Busy）。\n"
                      "  请关闭电脑上的 DroidCam 客户端、浏览器预览页或其它正在看摄像头的程序，再重试。";
            } else {
                err = "服务器返回的不是 MJPEG 流，Content-Type=" + contentType;
                if (!body.empty()) err += "\n  返回内容开头：" + body.substr(0, 120);
            }
            close();
            return false;
        }

        buf_.clear();                 // 上一次连接残留的数据
        return true;
    }

    // 从字节流里切出下一帧完整 JPEG 并解码。失败返回 false。
    bool read(cv::Mat& frame) {
        if (!request_) return false;
        frame.release();

        for (;;) {
            // ---------- 找 JPEG 起始标记 FF D8 ----------
            size_t start = std::string::npos;
            for (size_t i = 0; i + 1 < buf_.size(); ++i) {
                if (buf_[i] == 0xFF && buf_[i + 1] == 0xD8) { start = i; break; }
            }

            if (start != std::string::npos) {
                // 起始标记前面是上一帧的尾巴或 multipart 分隔符，扔掉
                if (start > 0) buf_.erase(buf_.begin(), buf_.begin() + start);

                // ---------- 找结束标记 FF D9 ----------
                size_t end = std::string::npos;
                for (size_t i = 2; i + 1 < buf_.size(); ++i) {
                    if (buf_[i] == 0xFF && buf_[i + 1] == 0xD9) { end = i + 2; break; }
                }
                if (end != std::string::npos) {
                    // 直接拿这段内存解码：cv::imdecode 接受 vector<uchar>
                    const std::vector<uchar> jpg(buf_.begin(), buf_.begin() + end);
                    buf_.erase(buf_.begin(), buf_.begin() + end);
                    frame = cv::imdecode(jpg, cv::IMREAD_COLOR);
                    if (!frame.empty()) return true;
                    continue;        // 坏帧就丢掉，接着找下一帧
                }
            } else if (buf_.size() > 2) {
                // 还没找到开头：只保留最后一个字节（它可能是被截断的 FF）
                buf_.erase(buf_.begin(), buf_.end() - 1);
            }

            // 防止流不对时缓冲区无限增长
            if (buf_.size() > 16 * 1024 * 1024) {
                buf_.clear();
                return false;
            }

            // ---------- 从网络再读一块字节 ----------
            unsigned char tmp[64 * 1024];
            DWORD got = 0;
            if (!WinHttpReadData(request_, tmp, sizeof(tmp), &got)) return false;
            if (got == 0) return false;        // 服务器关闭了连接
            buf_.insert(buf_.end(), tmp, tmp + got);
        }
    }

    void close() {
        if (request_) { WinHttpCloseHandle(request_); request_ = nullptr; }
        if (connect_) { WinHttpCloseHandle(connect_); connect_ = nullptr; }
        if (session_) { WinHttpCloseHandle(session_); session_ = nullptr; }
        buf_.clear();
    }

private:
    static void setTimeouts(HINTERNET h) {
        // 解析、连接、发送、接收(每次调用) 的超时，单位毫秒；
        // 不设置的话网络断开会卡住很久
        WinHttpSetTimeouts(h, 5000, 5000, 5000, 6000);
    }

    static std::wstring toWide(const std::string& s) {
        if (s.empty()) return std::wstring();
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring w(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
        return w;
    }

    static std::string toUtf8(const std::wstring& w) {
        if (w.empty()) return std::string();
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                          nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                            &s[0], n, nullptr, nullptr);
        return s;
    }

    static std::string lastErrorText(const char* where) {
        return std::string(where) + " 失败，WinHTTP 错误码 " + std::to_string(GetLastError());
    }

    HINTERNET session_ = nullptr;
    HINTERNET connect_ = nullptr;
    HINTERNET request_ = nullptr;
    std::vector<unsigned char> buf_;     // 还没拼成完整 JPEG 的字节
};

#else  // !_WIN32

#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>

#include <string>

class HttpMjpeg {
public:
    bool open(const std::string& url, std::string& err) {
        if (cap_.open(url, cv::CAP_FFMPEG) || cap_.open(url)) return true;
        err = "无法打开网络视频流：" + url + "\n"
              "  macOS/Linux 上 HttpMjpeg 使用的是 cv::VideoCapture，需要 OpenCV 带 FFmpeg 支持。\n"
              "  可以 `brew install opencv`，也可以直接用本机摄像头（ar_drive --cam 0）。";
        return false;
    }

    bool read(cv::Mat& frame) { return cap_.read(frame); }

private:
    cv::VideoCapture cap_;
};

#endif  // _WIN32
