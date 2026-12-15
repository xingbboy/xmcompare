#pragma once

#include "icons.h"

#include <QString>

class QAction;
class QToolBar;
class QWidget;

// 两个比较页共用的工具栏骨架：高度、图标尺寸、字体与按钮样式保持一致。
QToolBar *createCompareToolBar(QWidget *parent, const QString &objectName);

// 工具栏动作：图标 + 文本 + 提示；没有单独提示时沿用文本。
QAction *addCompareToolBarAction(QToolBar *toolBar, QWidget *owner, IconKind icon,
                                 const QString &text, const QString &tip = QString());

// 会话标题：取两侧文件名；同名只显示一次，缺一侧时显示另一侧。
QString comparePageTitle(const QString &leftPath, const QString &rightPath,
                         const QString &fallback);
