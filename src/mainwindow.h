#pragma once

#include "sessionstore.h"

#include <QHash>
#include <QMainWindow>

class QAction;
class QStackedWidget;
class QTabWidget;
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
    void openSessionById(const QString &id);
    void newSession(SessionType type);
    void goHome();
    void closeTab(int index);
    void closeAllSessions();
    void handlePathsChanged(ComparePage *page, const QString &left, const QString &right);
    void refreshHomeSessions();
    void updateWindowTitle();
    void updateMenuState();
    void removePageMapping(ComparePage *page);
    void startBrowse(ComparePage *page);

    QStackedWidget *m_stack = nullptr;
    QTabWidget *m_tabs = nullptr;
    HomePage *m_home = nullptr;
    SessionStore m_store;
    QHash<QString, ComparePage *> m_openPages;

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
