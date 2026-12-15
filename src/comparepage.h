#pragma once

#include "common.h"

#include <QJsonObject>
#include <QWidget>

class ComparePage : public QWidget {
    Q_OBJECT

public:
    explicit ComparePage(QWidget *parent = nullptr)
        : QWidget(parent)
    {
    }

    ~ComparePage() override = default;

    virtual SessionType sessionType() const = 0;
    virtual QString leftPath() const = 0;
    virtual QString rightPath() const = 0;
    virtual void setPaths(const QString &left, const QString &right) = 0;
    virtual QString sessionTitle() const = 0;

    virtual void browseLeft() = 0;
    virtual void browseRight() = 0;
    virtual void swapSides() = 0;
    virtual void refreshCompare() = 0;
    virtual void copySelection() = 0;
    virtual bool supportsFind() const { return false; }
    virtual void findText() { }
    // 查找下一个：没有查找面板时等同于打开查找。
    virtual void findNextMatch() { findText(); }

    virtual bool supportsSyntaxHighlight() const { return false; }
    virtual bool syntaxHighlightEnabled() const { return false; }
    virtual void setSyntaxHighlightEnabled(bool enabled) { Q_UNUSED(enabled) }
    virtual void setToolBarVisible(bool visible) { Q_UNUSED(visible) }
    virtual void setStatusBarVisible(bool visible) { Q_UNUSED(visible) }
    virtual void setToolBarIconSize(int size) { Q_UNUSED(size) }
    virtual void setEditorFontSize(int pointSize) { Q_UNUSED(pointSize) }
    virtual void setDefaultEncoding(const QString &encoding) { Q_UNUSED(encoding) }

    virtual QJsonObject sessionOptions() const { return {}; }
    virtual void applySessionOptions(const QJsonObject &options) { Q_UNUSED(options) }
    virtual QJsonObject viewState() const { return {}; }
    virtual void applyViewState(const QJsonObject &state) { Q_UNUSED(state) }

signals:
    void homeRequested();
    void pathsChanged(const QString &left, const QString &right);
    void stateChanged();
};
