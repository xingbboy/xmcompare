cmake_minimum_required(VERSION 3.16)

project(xmcompare VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)

set(XMCOMPARE_SOURCES
    src/main.cpp
    src/comparetype.h
    src/icons.h
    src/icons.cpp
    src/sessiontree.h
    src/sessiontree.cpp
    src/welcomewidget.h
    src/welcomewidget.cpp
    src/mainwindow.h
    src/mainwindow.cpp
)

add_executable(xmcompare ${XMCOMPARE_SOURCES})

target_link_libraries(xmcompare PRIVATE Qt${QT_VERSION_MAJOR}::Widgets)

if (MSVC)
    # 源码为 UTF-8，中文界面字符串依赖该选项
    target_compile_options(xmcompare PRIVATE /utf-8)
endif()

set_target_properties(xmcompare PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE FALSE
)
