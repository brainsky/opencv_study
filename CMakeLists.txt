cmake_minimum_required(VERSION 3.10)
project(OpenCV)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# macOS / Linux 的单配置生成器（Makefile、Ninja）默认不带优化，
# 不指定的话实时画面会很卡，所以默认用 Release。
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(OpenCV REQUIRED)

function(add_practice name)
    add_executable(${name} src/${name}.cpp)
    target_link_libraries(${name} ${OpenCV_LIBS})
endfunction()

add_practice(main)
add_practice(camera_test)
add_practice(calibrate)
add_practice(ar_drive)
add_practice(ar_drive_manual)

# 下面三个只用到了 Windows 的摄像头后端（MSMF / DSHOW）或 WinHTTP 探测逻辑，
# 只在 Windows 上构建；macOS / Linux 上不生成它们。
if(WIN32)
    add_practice(find_cap)
    add_practice(cam_cap)
    add_practice(capture_calib)
endif()
