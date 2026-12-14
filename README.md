# xmcompare

Windows 桌面端文件比较工具，C++ + Qt 实现（Qt 5.15 LTS 或 Qt 6）。主界面采用会话式布局：左侧会话列表，右侧拖拽入口与快捷图标。本版本仅包含**文件夹比较**与**文本比较**两种会话。

## 已实现

- 主窗口：菜单（会话 / 操作 / 编辑 / 搜索 / 视图 / 工具 / 帮助）、会话标签页、左侧按日期分组的历史会话、右侧左右拖拽区与快捷图标。
- 会话自动保存：每个会话单独存为 JSON（Windows 位于 `%APPDATA%\XmCompare\sessions\`，其他平台位于 `QStandardPaths::AppDataLocation/sessions`），原子写入，记录比较选项与视图状态，1.5 秒防抖；关闭会话回主页并刷新列表，删除会话同时删除对应文件。
- 文件夹比较：左右目录树、路径栏、名称 / 大小 / 已修改列、全部 / 差异 / 相同 / 较新 / 较旧过滤、名称通配符过滤、规则、复制到另一侧、展开 / 折叠、批量选择、打开文件、刷新；底部两侧分别显示文件数、合计大小、磁盘可用空间；差异用颜色角标和文字颜色标识。
- 文本比较：左右双栏文本、路径栏、修改时间 / 大小 / 类型 / 编码 / 行尾信息、行号、差异行底色、上下同步滚动、次要差异、编码与字体设置、复制、编辑、上一 / 下一区段、区段列表、交换、重载；底部显示二进制是否相同、差异统计、光标位置和加载耗时。
- 比较引擎：真实读取磁盘目录与文件。文件夹比较默认按“大小 + 修改时间（2 秒容差）”判断，可在规则中开启逐字节内容比较；文本比较按行做 LCS 差异，支持忽略大小写 / 空白以及 UTF-8、UTF-16、GB18030、Latin-1 解码。

## 目录

```
src/
  main.cpp                 程序入口与 --folder / --text 命令行参数
  mainwindow.*             主窗口、菜单、会话标签页
  homepage.*               主页（会话列表、拖拽区、快捷图标）
  sessionstore.*           会话持久化
  foldercompareengine.*    目录扫描与比较
  foldercomparepage.*      文件夹比较界面
  textcompareengine.*      文件解码与行差异
  textcomparepage.*        文本比较界面
  codeeditor.*             带行号的文本编辑控件
  pathbar.*                路径栏
  icons.*                  程序内绘制的工具栏图标
  common.*                 公共类型与全局样式
```

## 构建

依赖：CMake ≥ 3.16、支持 C++17 的编译器、Qt 5.15 LTS 或 Qt 6（Widgets 模块）。工程会先查找 Qt 6，找不到时回退到 Qt 5.15。

Windows 7 需要 Qt 5.15（Qt 6 不支持 Windows 7），推荐 MSVC 2019 x64 或 Qt 5.15 的 MinGW 8.1 构建；系统需 Windows 7 SP1 并安装 VC++ 2015-2022 运行库与 KB2999226（通用 C 运行库）。

Windows + Qt 5.15 + MSVC 2019（可运行于 Windows 7）：

```bat
cmake -S . -B build -G "Visual Studio 16 2019" -A x64 -DCMAKE_PREFIX_PATH=C:\Qt\5.15.2\msvc2019_64
cmake --build build --config Release
build\Release\xmcompare.exe
```

Windows + Qt 5.15 + MinGW 8.1：

```bat
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_PREFIX_PATH=C:\Qt\5.15.2\mingw81_64
cmake --build build
build\xmcompare.exe
```

Windows + Qt 6（Windows 10 及以上）：

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\msvc2022_64
cmake --build build --config Release
build\Release\xmcompare.exe
```

Linux（用于开发/验证）：

```bash
cmake -S . -B build
cmake --build build -j
./build/xmcompare
```

也可以直接带路径启动对应比较界面：

```bash
./build/xmcompare --folder <左侧文件夹> <右侧文件夹>
./build/xmcompare --text <左侧文件> <右侧文件>
```

## 说明

- 文件夹比较会跳过符号链接目录，避免循环；单次最多加载 20000 个条目。
- 文本文件大于 100 MB 时拒绝在文本比较中打开。
- GB18030 解码：Qt 5.15 通过 QTextCodec 支持；Qt 6 的 QStringConverter 只内置 UTF-8/UTF-16/Latin-1，未引入 Core5Compat 时 GB18030 会回退为其他编码检测。
- Windows 7：需使用 Qt 5.15（Qt 6 最低要求 Windows 10）。工程仅依赖 QtCore / QtGui / QtWidgets，不依赖 WebEngine、Multimedia、QtCharts 等模块。
- Windows 7 的 DPI 缩放为系统级（per-monitor 需 Windows 8.1 及以上）；Qt 5 下由启动代码开启 High DPI 缩放与高分辨率图标。
- 文本比较的“编辑”仅在“全部”视图可用，修改不会写回磁盘；“重载”可恢复文件内容。
