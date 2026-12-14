# xmcompare

Windows 桌面端文件比较工具，C++ + Qt 6 实现。主界面采用会话式布局：左侧会话列表，右侧拖拽入口与快捷图标。本版本仅包含**文件夹比较**与**文本比较**两种会话。

## 已实现

- 主窗口：菜单（会话 / 操作 / 编辑 / 搜索 / 视图 / 工具 / 帮助）、会话标签页、左侧按日期分组的历史会话、右侧左右拖拽区与快捷图标。
- 会话自动保存：打开或切换比较路径后写入本机 `QSettings`，下次启动可从左侧列表直接打开。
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

依赖：CMake ≥ 3.16、支持 C++17 的编译器、Qt 6.2+（Widgets 模块）。

Windows（MSVC 示例）：

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\msvc2022_64
cmake --build build --config Release
build\Release\xmcompare.exe
```

MinGW 示例：

```bat
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\mingw_64
cmake --build build
build\xmcompare.exe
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
- GB18030 等非 Unicode 编码依赖 Qt 构建时的 ICU 支持；未启用时回退为 UTF-8 / Latin-1 检测。
- 文本比较的“编辑”仅在“全部”视图可用，修改不会写回磁盘；“重载”可恢复文件内容。
