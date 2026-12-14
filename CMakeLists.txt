cmake_minimum_required(VERSION 3.16)

project(XmCompare VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets)

qt_add_executable(xmcompare
    src/main.cpp
    src/common.cpp
    src/common.h
    src/icons.cpp
    src/icons.h
    src/sessionstore.cpp
    src/sessionstore.h
    src/comparepage.h
    src/pathbar.cpp
    src/pathbar.h
    src/codeeditor.cpp
    src/codeeditor.h
    src/foldercompareengine.cpp
    src/foldercompareengine.h
    src/foldercomparepage.cpp
    src/foldercomparepage.h
    src/textcompareengine.cpp
    src/textcompareengine.h
    src/textcomparepage.cpp
    src/textcomparepage.h
    src/homepage.cpp
    src/homepage.h
    src/mainwindow.cpp
    src/mainwindow.h
)

target_link_libraries(xmcompare PRIVATE Qt6::Widgets)

if(MSVC)
    target_compile_options(xmcompare PRIVATE /utf-8)
endif()

set_target_properties(xmcompare PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE FALSE
)
