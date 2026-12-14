#pragma once

#include "sessionstore.h"

#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <QStringList>

class QAction;
class QStackedWidget;
class QTabWidget;
class QTimer;
class HomePage;
class ComparePage;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    void openSession(SessionType type, const QString &left, const QString &right);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void buildUi();
    void buildMenus();
    void wireHomePage();

    ComparePage *addComparePage(ComparePage *page, bool activate);
    ComparePage *currentComparePage() const;
    void openSessionInternal(SessionType type, const QString &left, const QString &right,
                             const SessionInfo *record);
    void applySessionRecord(ComparePage *page, const SessionInfo &info);
    void openSessionById(const QString &id);
    void newSession(SessionType type);
    QString pickPath(SessionType type, bool leftSide, const QString &start);
    void goHome();
    void closeTab(int index);
    void closeAllSessions();
    void handlePathsChanged(ComparePage *page, const QString &left, const QString &right);
    void refreshHomeSessions();
    void loadRecentPaths();
    void rememberRecentPaths(const QString &left, const QString &right);
    void saveRecentPaths();
    void updateWindowTitle();
    void updateMenuState();
    void removePageMapping(ComparePage *page);

    void scheduleSave(ComparePage *page);
    void flushPage(ComparePage *page);
    void flushPendingSaves();
    void forgetPagesOfSession(const QString &id);

    QStackedWidget *m_stack = nullptr;
    QTabWidget *m_tabs = nullptr;
    HomePage *m_home = nullptr;
    SessionStore m_store;
    QHash<QString, ComparePage *> m_openPages;
    QHash<ComparePage *, QString> m_pageSessionIds;
    QSet<ComparePage *> m_pendingSaves;
    QTimer *m_saveTimer = nullptr;
    QStringList m_recentLeft;
    QStringList m_recentRight;

    QAction *m_closeAction = nullptr;
    QAction *m_closeAllAction = nullptr;
    QAction *m_openLeftAction = nullptr;
    QAction *m_openRightAction = nullptr;
    QAction *m_swapAction = nullptr;
    QAction *m_refreshAction = nullptr;
    QAction *m_copyAction = nullptr;
    QAction *m_findAction = nullptr;
    QAction *m_findNextAction = nullptr;
    QAction *m_homeAction = nullptr;
};
