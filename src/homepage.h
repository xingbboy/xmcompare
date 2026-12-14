#pragma once

#include "sessionstore.h"

#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QDragEnterEvent;
class QDropEvent;
class PathDropZone;

class HomePage : public QWidget {
    Q_OBJECT

public:
    explicit HomePage(QWidget *parent = nullptr);

    void setSessions(const QVector<SessionInfo> &sessions);
    void setRecentPaths(const QStringList &left, const QStringList &right);
    void clearDropZones();
    void setSidebarVisible(bool visible);
    void setSessionSortByName(bool byName);
    bool sessionSortByName() const { return m_sortByName; }

signals:
    void openFolderCompare(const QString &left, const QString &right);
    void openTextCompare(const QString &left, const QString &right);
    void newFolderRequested();
    void newTextRequested();
    void sessionChosen(const QString &id);
    void deleteSessionRequested(const QString &id);
    void favoriteSessionRequested(const QString &id, bool favorite);

private:
    QWidget *createSidebar();
    QWidget *createMainArea();
    QWidget *createDropZone(bool leftSide);
    QWidget *createQuickTiles();
    void rebuildSessionTree();
    void updateCompareButton();
    void openFromDropZones();
    void showSessionContextMenu(const QPoint &position);
    void handleDroppedPaths(const QStringList &paths);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

    QVector<SessionInfo> m_sessions;
    QWidget *m_sidebar = nullptr;
    QTreeWidget *m_sessionTree = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QToolButton *m_sortButton = nullptr;
    PathDropZone *m_leftZone = nullptr;
    PathDropZone *m_rightZone = nullptr;
    QPushButton *m_compareButton = nullptr;
    QPushButton *m_clearButton = nullptr;
    QLabel *m_hintLabel = nullptr;
    bool m_autoOpening = false;
    bool m_sortByName = false;
    QStringList m_recentLeft;
    QStringList m_recentRight;
};
