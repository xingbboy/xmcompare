#pragma once

#include <QIcon>

// 界面图标全部用 QPainter 绘制，避免依赖外部资源文件。
namespace icons {

QIcon folder(int size);
QIcon folderPair(int size);
QIcon document(int size);
QIcon textPair(int size);
QIcon newSession(int size);

} // namespace icons
