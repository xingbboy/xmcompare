#include "pageui.h"

#include <QAction>
#include <QFileInfo>
#include <QFont>
#include <QSize>
#include <QToolBar>
#include <QWidget>

QToolBar *createCompareToolBar(QWidget *parent, const QString &objectName)
{
    auto *toolbar = new QToolBar(parent);
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setIconSize(QSize(24, 24));
    toolbar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    toolbar->setFixedHeight(50);
    toolbar->setObjectName(objectName);
    QFont toolbarFont = toolbar->font();
    toolbarFont.setPointSizeF(8.0);
    toolbar->setFont(toolbarFont);
    toolbar->setStyleSheet(QStringLiteral(
        "QToolBar { spacing: 0px; padding: 2px 4px; }"
        "QToolButton { padding: 1px 4px; min-width: 24px; }"));
    return toolbar;
}

QAction *addCompareToolBarAction(QToolBar *toolBar, QWidget *owner, IconKind icon,
                                 const QString &text, const QString &tip)
{
    auto *action = new QAction(makeIcon(icon), text, owner);
    action->setToolTip(tip.isEmpty() ? text : tip);
    toolBar->addAction(action);
    return action;
}

QString comparePageTitle(const QString &leftPath, const QString &rightPath,
                         const QString &fallback)
{
    QString left = QFileInfo(leftPath).fileName();
    QString right = QFileInfo(rightPath).fileName();
    if (left.isEmpty())
        left = leftPath;
    if (right.isEmpty())
        right = rightPath;
    if (left.isEmpty() && right.isEmpty())
        return fallback;
    if (left.isEmpty())
        return right;
    if (right.isEmpty())
        return left;
    if (left.compare(right, Qt::CaseInsensitive) == 0)
        return left;
    return QStringLiteral("%1 <-> %2").arg(left, right);
}
