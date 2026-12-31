cmake_minimum_required(VERSION 3.21)
project(WxRemoteDesktop VERSION 0.1.12 LANGUAGES CXX)
if(NOT ANDROID)
    message(FATAL_ERROR "Android client needs an Android Qt kit and NDK")
endif()
set(CMAKE_CXX_STANDARD 17)
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Network OpenGL OpenGLWidgets)
qt_standard_project_setup()
qt_add_executable(WxRemoteDesktop main.cpp target_picker.hpp target_profiles.hpp stream_receiver.hpp decoder.hpp native_live.cpp native_live.hpp)
target_link_libraries(WxRemoteDesktop PRIVATE Qt6::Widgets Qt6::Network Qt6::OpenGL Qt6::OpenGLWidgets mediandk android EGL GLESv2)
set_target_properties(WxRemoteDesktop PROPERTIES
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
    QT_ANDROID_PACKAGE_NAME "com.colindyckes.wxremotedesktop"
    QT_ANDROID_MIN_SDK_VERSION 30
    QT_ANDROID_TARGET_SDK_VERSION 35
    QT_ANDROID_VERSION_CODE 13
    QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}")
