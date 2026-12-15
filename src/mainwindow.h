#pragma once

#include "sessionstore.h"

#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <QStringList>

class QAction;
class QActionGroup;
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

    void showOptionsDialog();
    void showShortcutsDialog();
    void showAboutDialog();
    void loadViewSettings();
    void saveViewSettings();
    void applyViewSettingsToPage(ComparePage *page);
    void applyViewSettingsToAllPages();
    void setToolBarVisible(bool visible);
    void setStatusBarVisible(bool visible);
    void setIconSize(int size);
    void setUiFontSize(int pointSize);
    void setSyntaxHighlightEnabled(bool enabled);
    void setSessionSortByName(bool byName);
    int recentPathLimit() const;
    int defaultTimestampTolerance() const;
    QString defaultFolderContentMode() const;
    QString defaultEncoding() const;
    bool autoSaveWithoutConfirm() const;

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
    QAction *m_toolBarAction = nullptr;
    QAction *m_statusBarAction = nullptr;
    QAction *m_sessionPanelAction = nullptr;
    QAction *m_syntaxAction = nullptr;
    QAction *m_sortByTimeAction = nullptr;
    QAction *m_sortByNameAction = nullptr;
    QActionGroup *m_iconGroup = nullptr;
    QActionGroup *m_fontGroup = nullptr;

    bool m_toolBarVisible = true;
    bool m_statusBarVisible = true;
    bool m_sessionPanelVisible = true;
    bool m_syntaxEnabled = true;
    bool m_sessionSortByName = false;
    int m_iconSize = 24;
    int m_uiFontSize = 9;
};
