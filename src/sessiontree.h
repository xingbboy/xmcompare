#pragma once

#include <QTreeWidget>

#include "comparetype.h"

// 左侧会话列表：新建会话入口 + 自动保存的历史会话（按日期分组）。
class SessionTree : public QTreeWidget
{
    Q_OBJECT

public:
    enum ItemKind {
        KindRoot = 0,
        KindGroup,
        KindNewSession,
        KindSession
    };

    enum DataRole {
        KindRole = Qt::UserRole,
        TypeRole,
        LeftPathRole,
        RightPathRole
    };

    explicit SessionTree(QWidget *parent = nullptr);

signals:
    void newSessionRequested(CompareType type);
    void sessionActivated(const QString &title, const QString &leftPath, const QString &rightPath);

private slots:
    void handleItemClicked(QTreeWidgetItem *item, int column);

private:
    void buildNewSection();
    void buildSavedSection();
    QTreeWidgetItem *addGroup(QTreeWidgetItem *parent, const QString &title, bool expanded);
    void addSession(QTreeWidgetItem *parent,
                    const QString &title,
                    const QString &leftPath,
                    const QString &rightPath,
                    bool isFolder);
};
