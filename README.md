# XmCompare

Windows 桌面端文件比较工具，C++17 + Qt Widgets 实现，界面参考 Beyond Compare 的会话式主界面：左侧会话列表，右侧拖拽入口与快捷图标，顶部为会话 / 视图 / 工具 / 帮助菜单。本期只包含**文件夹比较**与**文本比较**两种会话，不为其他比较类型预留入口。

## 功能

### 主界面与会话
- 会话式主界面：左侧历史会话按日期分组，收藏（固定）的会话置顶显示 `★`；支持按名称 / 时间排序、关键字搜索、右键收藏 / 删除。
- 每个会话独立保存为 JSON（比较选项、视图状态、书签、滚动位置），1.5 秒防抖自动保存；删除会话时同步删除文件。收藏会话不参与历史上限淘汰。
- 主页拖拽：拖入两个路径自动判断类型创建会话；拖入一个包含两个子目录的文件夹时自动组成文件夹对；超过两个路径给出提示。
- 左右路径输入框各记录最近路径（默认 10 条，可在选项中调整），随会话持久化。
- 视图菜单：工具栏、状态栏、会话面板、图标大小（16/24/32）、字号（8–14 磅）、语法着色。
- 单实例运行：再次启动会把路径转发给已运行的窗口，避免多个进程争用会话文件。
- 文件日志：`%APPDATA%\XmCompare\xmcompare.log`（其他平台为 `QStandardPaths::AppDataLocation`），满 1 MB 滚动保留一份历史；关键路径有异常捕获，错误统一弹窗并写入日志。

### 文件夹比较
- 左右目录树、路径栏、名称 / 大小 / 已修改列、状态颜色；点击表头按名称 / 大小 / 时间排序（目录优先，同名同大小按路径兜底）。
- 显示过滤：全部 / 仅差异 / 仅左侧独有 / 仅右侧独有 / 相同，可与名称过滤叠加；过滤切换保留选中项。
- 比较规则：文件名包含 / 排除（通配符 `*` `?`，分号分隔）、文件类型（扩展名）、时间容差（秒）、大小比较方式（精确 / 忽略 / 允许差值）、包含隐藏与系统文件、递归与最大深度、逐字节内容比较、编码无关的文本内容比较；规则随会话保存。
- 进度与取消：扫描分片执行，大目录不阻塞界面；工具栏显示已扫描文件夹数与条目数，可随时取消并保留已完成部分。
- 增量刷新：目录摘要缓存复用目录项列表，只重新读取变化的目录与条目元数据；刷新后保留展开状态、滚动位置与选中项。
- 拖拽换侧：把文件夹拖到窗口左 / 右半边即替换该侧；一次拖入两个文件夹同时替换两侧；拖入文件时若另一侧也是文件会转为文本比较。
- 同步滚动与同步选中：两个独立开关，默认开启。
- 条目操作：双击文件条目在同一个主窗口新开文本比较标签；右键菜单（比较、复制到左侧、复制到右侧、删除、在资源管理器中打开）按选中项所在侧启用；批量复制 / 删除前确认。
- 错误呈现：无权限、路径过长、符号链接（未跟随以避免目录环）、云占位文件在条目名称后显示 `⚠`，状态栏汇总数量，工具栏“问题”按钮可查看明细，不中断整体比较。

### 文本比较
- 左右双栏、行号、差异行底色与行内字符级高亮、次要差异（忽略空白 / 大小写）、上下同步滚动、二进制文件提示、编码切换与行尾信息、加载耗时。
- 视图：全部 / 差异 / 相同 / 仅显示冲突（两侧都修改的区段）。
- 合并输出：以左侧或右侧为基准生成合并结果，保存为新文件、覆盖左侧或覆盖右侧；覆盖前二次确认。
- 上下文折叠：把连续相同区块折叠为“⋯ 相同 N 行（双击展开）⋯”，可逐段双击展开、全部展开、全部折叠。
- 语法着色：C/C++、Lua、XML、JSON，按扩展名自动选择；纯文本不着色；可在格式菜单或视图菜单关闭。
- 显示选项：行号、自动换行、空白字符（空格显示为 `·`、制表符显示为 `→`）、字体大小，均随会话持久化。
- 超大文件只读：超过 100 MB 或 200 万行的文件自动进入只读模式，状态栏给出原因；查找、差异导航、折叠与语法着色仍可用。
- 编辑与保存：默认只读，工具栏“编辑”开关进入编辑；`Ctrl+S` 按原编码、行尾与 BOM 写回对应一侧（可配置保存前确认）。保存后重新比较并保留滚动位置与当前区段。
- 区段操作：复制当前区段到左 / 右、全部复制到左 / 右（执行前提示影响区段数）。
- 查找：`Ctrl+F`，支持区分大小写、向上 / 向下、循环查找与高亮，`Esc` 关闭。
- 差异导航：`Alt+↓` / `Alt+↑` 跳转区段；书签 `F2` 标记 / 取消、`Shift+F2` 下一个、`Ctrl+Shift+F2` 上一个，书签随会话保存。

## 命令行

```
xmcompare --folder <左侧目录> <右侧目录>
xmcompare --text   <左侧文件> <右侧文件>
xmcompare --help
xmcompare --version
```

不带 `--folder/--text` 时按路径类型自动判断；只给一个路径时填充对应侧。再次启动会把参数转发给已运行实例并退出。

## 目录

```
src/
  main.cpp                 程序入口、命令行、单实例转发
  mainwindow.*             主窗口、菜单、会话标签页、选项与帮助
  homepage.*               主页（会话列表、搜索/排序、拖拽区、快捷图标）
  sessionstore.*           会话持久化
  foldercompareengine.*    目录扫描（增量/缓存/错误收集）与比较
  foldercomparepage.*      文件夹比较界面
  textcompareengine.*      文件解码、行差异、写回编码
  textcomparepage.*        文本比较界面
  codeeditor.*             带行号 / 书签 / 折叠占位的编辑控件
  syntaxhighlighter.*      轻量语法着色
  pathbar.*                路径栏
  icons.*                  程序内绘制的工具栏图标
  common.*                 公共类型、全局样式、日志
resources/                 应用图标、Qt 资源、Windows VERSIONINFO
installer/xmcompare.nsi    NSIS 安装脚本
tests/test_main.cpp        单元测试与性能基线
docs/用户手册.md           用户手册
```

## 构建

依赖：CMake ≥ 3.16、支持 C++17 的编译器、Qt 5.15 LTS 或 Qt 6.2+（Widgets 与 Network 模块）。工程优先查找 Qt 6，找不到时回退 Qt 5.15；也可用 `-DXMCOMPARE_QT_MAJOR=5` 强制 Qt 5。

Windows 7 需要 Qt 5.15（Qt 6 不支持 Windows 7）；Windows 10/11 推荐 Qt 6。

Windows + Qt 5.15 + MSVC 2019（可运行于 Windows 7 SP1，需 VC++ 运行库与 KB2999226）：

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

Linux / 交叉验证：

```bash
cmake -S . -B build
cmake --build build -j
./build/xmcompare
```

### 单元测试与性能基线

```bash
cmake -S . -B build -DXMCOMPARE_BUILD_TESTS=ON
cmake --build build -j
./build/xmcompare_tests          # 单元测试
./build/xmcompare_tests --perf   # 性能基线（10 万条目文件夹 / 100 万行文本）
```

单元测试覆盖路径归一化、过滤规则、差异区段、会话读写、行尾与编码写回。基线数据（Debian 13 沙箱，Qt 5.15.15）：

| 场景 | 结果 |
| --- | --- |
| 10 万文件（100 目录 × 1000）首次扫描 | 约 5.9 s，100100 节点 |
| 同上，第二次（目录摘要缓存） | 约 6.4 s（仍逐条刷新元数据以保证正确性） |
| 100 万行文本（100 处修改） | 约 0.92 s，100 个区段 |

## 打包

1. 用 `windeployqt --release build\Release\xmcompare.exe` 生成可分发目录（或复制 Qt DLL 到 `deploy/`）。
2. 安装 [NSIS](https://nsis.sourceforge.io/)，执行 `makensis installer\xmcompare.nsi`，产出 `XmCompare-1.0.0-setup.exe`。
3. 安装包包含开始菜单与桌面快捷方式、卸载信息与版本资源；如需签名请对 exe 与安装包分别签名。

## 已知限制

- 文件夹比较不跟随符号链接目录（避免环），会在条目上标注；云占位文件只在 Windows 上通过文件属性识别。
- 目录摘要缓存复用“目录项列表”，但每个条目的元数据仍会重新读取，因此增量刷新主要节省目录枚举成本；极深目录树受路径长度限制（Windows 260 字符传统限制）。
- 文本比较的差异算法在差异非常分散的大文件中会退化为按行配对，结果仍确定但区段可能偏大。
- Qt 6 的 `QStringConverter` 不内置 GB18030；未引入 Core5Compat 时该编码会回退到 UTF-8 / Latin-1 检测。
- 超大文件只读阈值（100 MB / 200 万行）按整文件载入内存，受可用内存限制。
- Windows 7 仅支持 Qt 5.15 构建；DPI 为系统级缩放（per-monitor 需 Windows 8.1+）。
- 真实资源管理器右键菜单、真实拖放（OLE）、MSVC 编译与 Windows 7 渲染需要在 Windows 实机验证。
