cmake_minimum_required(VERSION 3.16)

project(XmCompare VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# 同时支持 Qt 5.15 LTS 与 Qt 6：默认优先 Qt6，找不到时回退 Qt5；
# 可用 -DXMCOMPARE_QT_MAJOR=5 强制选用 Qt5（Windows 7 构建时常用）。
set(XMCOMPARE_QT_MAJOR "" CACHE STRING "指定 Qt 主版本（5 或 6），留空则优先 Qt6")

if(XMCOMPARE_QT_MAJOR)
    find_package(Qt${XMCOMPARE_QT_MAJOR} REQUIRED COMPONENTS Widgets Network)
    set(QT_VERSION_MAJOR ${XMCOMPARE_QT_MAJOR})
else()
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)
endif()

if(QT_VERSION_MAJOR EQUAL 5 AND Qt5_VERSION VERSION_LESS 5.15)
    message(FATAL_ERROR "需要 Qt 5.15 或更高版本（当前 ${Qt5_VERSION}）。")
endif()
if(QT_VERSION_MAJOR EQUAL 6 AND Qt6_VERSION VERSION_LESS 6.2)
    message(FATAL_ERROR "需要 Qt 6.2 或更高版本（当前 ${Qt6_VERSION}）。")
endif()

set(XMCOMPARE_SOURCES
    src/main.cpp
    src/common.cpp
    src/common.h
    src/icons.cpp
    src/icons.h
    src/sessionstore.cpp
    src/sessionstore.h
    src/comparepage.h
    src/pageui.cpp
    src/pageui.h
    src/pathbar.cpp
    src/pathbar.h
    src/codeeditor.cpp
    src/codeeditor.h
    src/syntaxhighlighter.cpp
    src/syntaxhighlighter.h
    src/foldercompareengine.cpp
    src/foldercompareengine.h
    src/foldercomparepage.cpp
    src/foldercomparepage.h
    src/foldercomparepage_p.h
    src/foldercomparepagemodel.cpp
    src/foldercomparepagescan.cpp
    src/foldercomparepageactions.cpp
    src/foldercomparepagedialogs.cpp
    src/foldercompareresults.cpp
    src/textcompareengine.cpp
    src/textcompareengine.h
    src/textcomparepage.cpp
    src/textcomparepage.h
    src/textcomparepagediff.cpp
    src/textcomparepageactions.cpp
    src/textcomparepagedialogs.cpp
    src/textcomparepagefile.cpp
    src/textcomparepagefind.cpp
    src/textcomparepagesession.cpp
    src/homepage.cpp
    src/homepage.h
    src/mainwindow.cpp
    src/mainwindow.h
    resources/resources.qrc
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_add_executable(xmcompare ${XMCOMPARE_SOURCES})
else()
    add_executable(xmcompare ${XMCOMPARE_SOURCES})
endif()

target_link_libraries(xmcompare PRIVATE Qt${QT_VERSION_MAJOR}::Widgets
                                        Qt${QT_VERSION_MAJOR}::Network)

if(WIN32)
    # Windows 版本资源（VERSIONINFO）与应用图标。
    target_sources(xmcompare PRIVATE resources/xmcompare.rc)
endif()

if(MSVC)
    target_compile_options(xmcompare PRIVATE /utf-8)
endif()

set_target_properties(xmcompare PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE FALSE
)

# 单元测试与性能基线（默认不构建，验证时用 -DXMCOMPARE_BUILD_TESTS=ON）。
option(XMCOMPARE_BUILD_TESTS "构建单元测试与性能基线" OFF)
if(XMCOMPARE_BUILD_TESTS)
    add_executable(xmcompare_tests
        tests/test_main.cpp
        src/common.cpp
        src/common.h
        src/sessionstore.cpp
        src/sessionstore.h
        src/foldercompareengine.cpp
        src/foldercompareengine.h
        src/textcompareengine.cpp
        src/textcompareengine.h
    )
    target_include_directories(xmcompare_tests PRIVATE src)
    target_link_libraries(xmcompare_tests PRIVATE Qt${QT_VERSION_MAJOR}::Widgets)
    if(MSVC)
        target_compile_options(xmcompare_tests PRIVATE /utf-8)
    endif()
endif()
