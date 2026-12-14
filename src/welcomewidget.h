#pragma once

#include <QList>
#include <QUrl>
#include <QWidget>

#include "comparetype.h"

class QLabel;
class QToolButton;

// 右侧主区域：空白态提示文字、快捷图标、拖拽落点。
class WelcomeWidget : public QWidget
{
    Q_OBJECT

public:
    explicit WelcomeWidget(QWidget *parent = nullptr);

    void showPlaceholder(const QString &text);

signals:
    void shortcutActivated(CompareType type);
    void pathsDropped(const QList<QUrl> &urls);

protected:
    void paintEvent(QPaintEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    QToolButton *createShortcut(CompareType type);
    void setDragActive(bool active);

    QLabel *m_hintLabel = nullptr;
    QLabel *m_placeholderLabel = nullptr;
    bool m_dragActive = false;
};
