#include "mainwindow.h"

#include "comparepage.h"
#include "foldercomparepage.h"
#include "homepage.h"
#include "icons.h"
#include "textcomparepage.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QRadioButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <exception>

#include <algorithm>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowIcon(makeIcon(IconKind::App));
    setWindowTitle(QStringLiteral("XmCompare"));
    setMinimumSize(960, 620);

    m_store.load();
    buildUi();
    buildMenus();
    wireHomePage();
    loadViewSettings();
    loadRecentPaths();
    refreshHomeSessions();
    m_home->setSessionSortByName(m_sessionSortByName);
    m_home->setSidebarVisible(m_sessionPanelVisible);

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(1500);
    connect(m_saveTimer, &QTimer::timeout, this, &MainWindow::flushPendingSaves);

    QSettings settings;
    settings.beginGroup(QStringLiteral("window"));
    const QByteArray geometry = settings.value(QStringLiteral("geometry")).toByteArray();
    settings.endGroup();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    else
        resize(1280, 840);

    updateWindowTitle();
    updateMenuState();
}

void MainWindow::buildUi()
{
    m_stack = new QStackedWidget(this);

    m_tabs = new QTabWidget(m_stack);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(false);
    m_tabs->setElideMode(Qt::ElideRight);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setIconSize(QSize(16, 16));
    m_tabs->setTabBarAutoHide(true);

    m_home = new HomePage(m_stack);
    m_stack->addWidget(m_home);
    m_stack->addWidget(m_tabs);
    m_stack->setCurrentWidget(m_home);

    setCentralWidget(m_stack);

    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int) {
        updateWindowTitle();
        updateMenuState();
    });
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
}

void MainWindow::buildMenus()
{
    QMenuBar *bar = menuBar();

    QMenu *sessionMenu = bar->addMenu(QStringLiteral("会话(&S)"));
    QAction *newFolder = sessionMenu->addAction(makeIcon(IconKind::CompareFolder),
                                                QStringLiteral("新建文件夹比较(&F)"));
    newFolder->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
    connect(newFolder, &QAction::triggered, this, [this]() { newSession(SessionType::Folder); });

    QAction *newText = sessionMenu->addAction(makeIcon(IconKind::CompareText),
                                              QStringLiteral("新建文本比较(&T)"));
    newText->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
    connect(newText, &QAction::triggered, this, [this]() { newSession(SessionType::Text); });

    sessionMenu->addSeparator();
    m_closeAction = sessionMenu->addAction(QStringLiteral("关闭当前会话(&C)"));
    m_closeAction->setShortcut(QKeySequence::Close);
    connect(m_closeAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage())
            closeTab(m_tabs->indexOf(page));
    });

    m_closeAllAction = sessionMenu->addAction(QStringLiteral("关闭全部会话"));
    connect(m_closeAllAction, &QAction::triggered, this, &MainWindow::closeAllSessions);

    sessionMenu->addSeparator();
    QAction *quit = sessionMenu->addAction(QStringLiteral("退出(&X)"));
    quit->setShortcut(QKeySequence(QStringLiteral("Ctrl+Q")));
    connect(quit, &QAction::triggered, this, &QWidget::close);

    QMenu *actionMenu = bar->addMenu(QStringLiteral("操作(&A)"));
    m_openLeftAction = actionMenu->addAction(QStringLiteral("打开左侧路径…"));
    connect(m_openLeftAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage())
            page->browseLeft();
    });
    m_openRightAction = actionMenu->addAction(QStringLiteral("打开右侧路径…"));
    connect(m_openRightAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage())
            page->browseRight();
    });
    actionMenu->addSeparator();

    m_swapAction = actionMenu->addAction(makeIcon(IconKind::Swap), QStringLiteral("交换左右"));
    m_swapAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+X")));
    connect(m_swapAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage())
            page->swapSides();
    });

    m_refreshAction = actionMenu->addAction(makeIcon(IconKind::Refresh), QStringLiteral("刷新"));
    m_refreshAction->setShortcut(QKeySequence::Refresh);
    connect(m_refreshAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage())
            page->refreshCompare();
    });

    QMenu *editMenu = bar->addMenu(QStringLiteral("编辑(&E)"));
    m_copyAction = editMenu->addAction(makeIcon(IconKind::Copy), QStringLiteral("复制(&C)"));
    m_copyAction->setShortcut(QKeySequence::Copy);
    connect(m_copyAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage())
            page->copySelection();
    });

    QMenu *searchMenu = bar->addMenu(QStringLiteral("搜索(&S)"));
    m_findAction = searchMenu->addAction(QStringLiteral("查找…"));
    m_findAction->setShortcut(QKeySequence::Find);
    connect(m_findAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage(); page && page->supportsFind())
            page->findText();
    });
    m_findNextAction = searchMenu->addAction(QStringLiteral("查找下一个(&N)"));
    m_findNextAction->setShortcut(QKeySequence(QStringLiteral("F3")));
    connect(m_findNextAction, &QAction::triggered, this, [this]() {
        if (ComparePage *page = currentComparePage(); page && page->supportsFind())
            page->findNextMatch();
    });

    QMenu *viewMenu = bar->addMenu(QStringLiteral("视图(&V)"));

    m_toolBarAction = viewMenu->addAction(QStringLiteral("工具栏(&T)"));
    m_toolBarAction->setCheckable(true);
    m_toolBarAction->setChecked(m_toolBarVisible);
    connect(m_toolBarAction, &QAction::toggled, this, &MainWindow::setToolBarVisible);

    m_statusBarAction = viewMenu->addAction(QStringLiteral("状态栏(&U)"));
    m_statusBarAction->setCheckable(true);
    m_statusBarAction->setChecked(m_statusBarVisible);
    connect(m_statusBarAction, &QAction::toggled, this, &MainWindow::setStatusBarVisible);

    m_sessionPanelAction = viewMenu->addAction(QStringLiteral("会话面板(&P)"));
    m_sessionPanelAction->setCheckable(true);
    m_sessionPanelAction->setChecked(m_sessionPanelVisible);
    connect(m_sessionPanelAction, &QAction::toggled, this, [this](bool checked) {
        m_sessionPanelVisible = checked;
        if (m_home)
            m_home->setSidebarVisible(checked);
        saveViewSettings();
    });

    viewMenu->addSeparator();

    QMenu *iconMenu = viewMenu->addMenu(QStringLiteral("图标大小"));
    auto *iconGroup = new QActionGroup(this);
    iconGroup->setExclusive(true);
    m_iconGroup = iconGroup;
    for (int size : {16, 24, 32}) {
        QAction *action = iconMenu->addAction(QStringLiteral("%1 像素").arg(size));
        action->setCheckable(true);
        action->setData(size);
        action->setChecked(m_iconSize == size);
        iconGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, size]() { setIconSize(size); });
    }

    QMenu *fontMenu = viewMenu->addMenu(QStringLiteral("字号"));
    auto *fontGroup = new QActionGroup(this);
    fontGroup->setExclusive(true);
    m_fontGroup = fontGroup;
    for (int size : {8, 9, 10, 11, 12, 14}) {
        QAction *action = fontMenu->addAction(QStringLiteral("%1 磅").arg(size));
        action->setCheckable(true);
        action->setData(size);
        action->setChecked(m_uiFontSize == size);
        fontGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, size]() { setUiFontSize(size); });
    }

    viewMenu->addSeparator();
    m_syntaxAction = viewMenu->addAction(QStringLiteral("语法着色(&G)"));
    m_syntaxAction->setCheckable(true);
    m_syntaxAction->setChecked(m_syntaxEnabled);
    connect(m_syntaxAction, &QAction::toggled, this,
            &MainWindow::setSyntaxHighlightEnabled);

    m_homeAction = viewMenu->addAction(makeIcon(IconKind::Home), QStringLiteral("主页(&H)"));
    m_homeAction->setShortcut(QKeySequence(QStringLiteral("Alt+Home")));
    connect(m_homeAction, &QAction::triggered, this, &MainWindow::goHome);

    QMenu *toolsMenu = bar->addMenu(QStringLiteral("工具(&T)"));
    QAction *options = toolsMenu->addAction(makeIcon(IconKind::Settings),
                                            QStringLiteral("选项…(&O)"));
    connect(options, &QAction::triggered, this, &MainWindow::showOptionsDialog);
    toolsMenu->addSeparator();
    QAction *clearSessions = toolsMenu->addAction(QStringLiteral("打开会话目录"));
    connect(clearSessions, &QAction::triggered, this, [this]() {
        const QString directory = SessionStore::sessionsDirectory();
        QDir().mkpath(directory);
        QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
    });
    QAction *clearHistory = toolsMenu->addAction(QStringLiteral("清空会话记录…"));
    connect(clearHistory, &QAction::triggered, this, [this]() {
        if (m_store.sessions().isEmpty()) {
            QMessageBox::information(this, QStringLiteral("会话"),
                                     QStringLiteral("当前没有历史会话记录。"));
            return;
        }
        if (QMessageBox::question(this, QStringLiteral("清空会话记录"),
                                  QStringLiteral("清空全部历史会话记录？\n不会删除磁盘上的文件。\n"
                                                 "收藏的会话也会一起清除。"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes) {
            return;
        }
        const QVector<SessionInfo> sessions = m_store.sessions();
        for (const SessionInfo &session : sessions) {
            forgetPagesOfSession(session.id);
            m_store.remove(session.id);
        }
        refreshHomeSessions();
    });

    QMenu *helpMenu = bar->addMenu(QStringLiteral("帮助(&H)"));
    QAction *shortcuts = helpMenu->addAction(QStringLiteral("快捷键一览(&K)"));
    shortcuts->setShortcut(QKeySequence(QStringLiteral("F1")));
    connect(shortcuts, &QAction::triggered, this, &MainWindow::showShortcutsDialog);
    QAction *about = helpMenu->addAction(QStringLiteral("关于 XmCompare(&A)"));
    connect(about, &QAction::triggered, this, &MainWindow::showAboutDialog);
}

void MainWindow::wireHomePage()
{
    connect(m_home, &HomePage::openFolderCompare, this,
            [this](const QString &left, const QString &right) {
                openSession(SessionType::Folder, left, right);
            });
    connect(m_home, &HomePage::openTextCompare, this,
            [this](const QString &left, const QString &right) {
                openSession(SessionType::Text, left, right);
            });
    connect(m_home, &HomePage::newFolderRequested, this,
            [this]() { newSession(SessionType::Folder); });
    connect(m_home, &HomePage::newTextRequested, this,
            [this]() { newSession(SessionType::Text); });
    connect(m_home, &HomePage::sessionChosen, this, &MainWindow::openSessionById);
    connect(m_home, &HomePage::deleteSessionRequested, this, [this](const QString &id) {
        forgetPagesOfSession(id);
        if (m_store.remove(id))
            refreshHomeSessions();
    });
    connect(m_home, &HomePage::favoriteSessionRequested, this,
            [this](const QString &id, bool favorite) {
                if (m_store.setFavorite(id, favorite))
                    refreshHomeSessions();
            });
}

ComparePage *MainWindow::addComparePage(ComparePage *page, bool activate)
{
    const int index = m_tabs->addTab(page, makeIcon(page->sessionType() == SessionType::Folder
                                                       ? IconKind::CompareFolder
                                                       : IconKind::CompareText),
                                     page->sessionTitle());
    m_tabs->setTabToolTip(index, QStringLiteral("%1\n%2\n%3")
                                    .arg(sessionTypeName(page->sessionType()),
                                         QFileInfo(page->leftPath()).filePath(),
                                         QFileInfo(page->rightPath()).filePath()));

    connect(page, &ComparePage::homeRequested, this, &MainWindow::goHome);
    connect(page, &ComparePage::pathsChanged, this,
            [this, page](const QString &left, const QString &right) {
                handlePathsChanged(page, left, right);
            });
    connect(page, &ComparePage::stateChanged, this, [this, page]() { scheduleSave(page); });

    if (auto *folderPage = qobject_cast<FolderComparePage *>(page)) {
        connect(folderPage, &FolderComparePage::textCompareRequested, this,
                [this](const QString &left, const QString &right) {
                    openSession(SessionType::Text, left, right);
                });
        connect(folderPage, &FolderComparePage::newFolderViewRequested, this,
                [this](const QString &left, const QString &right) {
                    openSession(SessionType::Folder, left, right);
                });
    }

    if (activate) {
        m_tabs->setCurrentIndex(index);
        m_stack->setCurrentWidget(m_tabs);
    }

    applyViewSettingsToPage(page);
    handlePathsChanged(page, page->leftPath(), page->rightPath());
    rememberRecentPaths(page->leftPath(), page->rightPath());
    updateWindowTitle();
    updateMenuState();
    return page;
}

void MainWindow::openSession(SessionType type, const QString &left, const QString &right)
{
    openSessionInternal(type, left, right, nullptr);
}

void MainWindow::openSessionInternal(SessionType type, const QString &left, const QString &right,
                                     const SessionInfo *record)
{
    const QString leftPath = left.trimmed();
    const QString rightPath = right.trimmed();

    if (!leftPath.isEmpty() && !rightPath.isEmpty()) {
        const QString key = SessionStore::sessionKey(type, leftPath, rightPath);
        if (ComparePage *existing = m_openPages.value(key, nullptr)) {
            m_tabs->setCurrentWidget(existing);
            m_stack->setCurrentWidget(m_tabs);
            m_store.touch(type, leftPath, rightPath);
            scheduleSave(existing);
            refreshHomeSessions();
            updateWindowTitle();
            updateMenuState();
            return;
        }
    }

    ComparePage *page = nullptr;
    try {
        if (type == SessionType::Folder)
            page = new FolderComparePage(leftPath, rightPath, m_tabs);
        else
            page = new TextComparePage(leftPath, rightPath, m_tabs);

        addComparePage(page, true);
        if (record)
            applySessionRecord(page, *record);
    } catch (const std::exception &exception) {
        if (page) {
            delete page;
            page = nullptr;
        }
        showErrorDialog(this, QStringLiteral("打开会话"),
                        QString::fromUtf8(exception.what()));
    } catch (...) {
        if (page) {
            delete page;
            page = nullptr;
        }
        showErrorDialog(this, QStringLiteral("打开会话"),
                        QStringLiteral("打开会话时发生未知错误"));
    }
}

void MainWindow::applySessionRecord(ComparePage *page, const SessionInfo &info)
{
    if (!page)
        return;
    if (!info.options.isEmpty())
        page->applySessionOptions(info.options);
    if (!info.viewState.isEmpty())
        page->applyViewState(info.viewState);
}

void MainWindow::openSessionById(const QString &id)
{
    const SessionInfo *found = m_store.find(id);
    if (!found)
        return;
    const SessionInfo record = *found;
    openSessionInternal(record.type, record.leftPath, record.rightPath, &record);
}

void MainWindow::newSession(SessionType type)
{
    const QString left = pickPath(type, true, QDir::homePath());
    if (left.isEmpty())
        return;

    const QFileInfo leftInfo(left);
    const QString rightStart = leftInfo.isDir() ? leftInfo.absoluteFilePath()
                                                : leftInfo.absolutePath();
    const QString right = pickPath(type, false, rightStart);
    if (right.isEmpty())
        return;
    openSession(type, left, right);
}

QString MainWindow::pickPath(SessionType type, bool leftSide, const QString &start)
{
    const bool folder = type == SessionType::Folder;
    const QString title = QStringLiteral("%1比较 - 选择%2%3")
                              .arg(folder ? QStringLiteral("文件夹") : QStringLiteral("文本"),
                                   leftSide ? QStringLiteral("左侧") : QStringLiteral("右侧"),
                                   folder ? QStringLiteral("文件夹") : QStringLiteral("文件"));
    QString directory = start;
    if (directory.isEmpty() || !QFileInfo::exists(directory))
        directory = QDir::homePath();

    if (folder) {
        return QFileDialog::getExistingDirectory(
            this, title, directory,
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    }
    return QFileDialog::getOpenFileName(this, title, directory);
}

void MainWindow::handlePathsChanged(ComparePage *page, const QString &left, const QString &right)
{
    const int index = m_tabs->indexOf(page);
    if (index >= 0) {
        m_tabs->setTabText(index, page->sessionTitle());
        m_tabs->setTabToolTip(index, QStringLiteral("%1\n%2\n%3")
                                        .arg(sessionTypeName(page->sessionType()),
                                             QDir::toNativeSeparators(left),
                                             QDir::toNativeSeparators(right)));
    }

    removePageMapping(page);

    if (!left.isEmpty() && !right.isEmpty()) {
        const QString key = SessionStore::sessionKey(page->sessionType(), left, right);
        if (ComparePage *other = m_openPages.value(key, nullptr); other && other != page) {
            // Keep the existing mapping; this page remains accessible as a tab.
        } else {
            m_openPages.insert(key, page);
        }
        const SessionInfo info = m_store.touch(page->sessionType(), left, right);
        m_pageSessionIds.insert(page, info.id);
        refreshHomeSessions();
        scheduleSave(page);
    } else {
        m_pageSessionIds.remove(page);
    }

    updateWindowTitle();
    updateMenuState();
}

void MainWindow::scheduleSave(ComparePage *page)
{
    if (!page || !m_saveTimer)
        return;
    m_pendingSaves.insert(page);
    m_saveTimer->start();
}

void MainWindow::flushPage(ComparePage *page)
{
    if (!page)
        return;
    const QString id = m_pageSessionIds.value(page);
    if (id.isEmpty())
        return;
    const SessionInfo *info = m_store.find(id);
    if (!info)
        return;

    SessionInfo updated = *info;
    updated.leftPath = page->leftPath();
    updated.rightPath = page->rightPath();
    updated.options = page->sessionOptions();
    updated.viewState = page->viewState();
    m_store.update(updated);
}

void MainWindow::flushPendingSaves()
{
    const QSet<ComparePage *> pending = m_pendingSaves;
    m_pendingSaves.clear();
    for (ComparePage *page : pending) {
        if (m_tabs->indexOf(page) >= 0)
            flushPage(page);
        else
            m_pageSessionIds.remove(page);
    }
    refreshHomeSessions();
}

void MainWindow::forgetPagesOfSession(const QString &id)
{
    for (auto it = m_pageSessionIds.begin(); it != m_pageSessionIds.end();) {
        if (it.value() == id) {
            m_pendingSaves.remove(it.key());
            it = m_pageSessionIds.erase(it);
        } else {
            ++it;
        }
    }
}

void MainWindow::removePageMapping(ComparePage *page)
{
    for (auto it = m_openPages.begin(); it != m_openPages.end();) {
        if (it.value() == page)
            it = m_openPages.erase(it);
        else
            ++it;
    }
}

ComparePage *MainWindow::currentComparePage() const
{
    if (m_stack && m_stack->currentWidget() != m_tabs)
        return nullptr;
    return qobject_cast<ComparePage *>(m_tabs->currentWidget());
}

void MainWindow::goHome()
{
    if (!m_stack || !m_home)
        return;
    m_stack->setCurrentWidget(m_home);
    refreshHomeSessions();
    updateWindowTitle();
    updateMenuState();
}

void MainWindow::closeTab(int index)
{
    if (index < 0 || index >= m_tabs->count())
        return;

    QWidget *widget = m_tabs->widget(index);
    m_tabs->removeTab(index);
    if (auto *page = qobject_cast<ComparePage *>(widget)) {
        m_pendingSaves.remove(page);
        flushPage(page);
        m_pageSessionIds.remove(page);
        removePageMapping(page);
    }
    widget->deleteLater();

    goHome();
}

void MainWindow::closeAllSessions()
{
    for (int i = m_tabs->count() - 1; i >= 0; --i) {
        QWidget *widget = m_tabs->widget(i);
        m_tabs->removeTab(i);
        if (auto *page = qobject_cast<ComparePage *>(widget)) {
            m_pendingSaves.remove(page);
            flushPage(page);
            m_pageSessionIds.remove(page);
            removePageMapping(page);
        }
        widget->deleteLater();
    }
    goHome();
}

void MainWindow::refreshHomeSessions()
{
    if (!m_home)
        return;
    m_home->setSessions(m_store.sessions());
    m_home->setRecentPaths(m_recentLeft, m_recentRight);
}

void MainWindow::loadRecentPaths()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("recentPaths"));
    m_recentLeft = settings.value(QStringLiteral("left")).toStringList();
    m_recentRight = settings.value(QStringLiteral("right")).toStringList();
    settings.endGroup();
    for (QStringList *list : {&m_recentLeft, &m_recentRight}) {
        while (list->size() > recentPathLimit())
            list->removeLast();
    }
    if (m_home)
        m_home->setRecentPaths(m_recentLeft, m_recentRight);
}

void MainWindow::rememberRecentPaths(const QString &left, const QString &right)
{
    const auto remember = [this](QStringList &list, const QString &path) {
        const QString clean = QDir::cleanPath(path.trimmed());
        if (clean.isEmpty())
            return false;
        for (int i = list.size() - 1; i >= 0; --i) {
            if (list.at(i).compare(clean, Qt::CaseInsensitive) == 0)
                list.removeAt(i);
        }
        list.prepend(clean);
        while (list.size() > recentPathLimit())
            list.removeLast();
        return true;
    };

    const bool changed = remember(m_recentLeft, left) | remember(m_recentRight, right);
    if (!changed)
        return;
    saveRecentPaths();
    if (m_home)
        m_home->setRecentPaths(m_recentLeft, m_recentRight);
}

void MainWindow::saveRecentPaths()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("recentPaths"));
    settings.setValue(QStringLiteral("left"), m_recentLeft);
    settings.setValue(QStringLiteral("right"), m_recentRight);
    settings.endGroup();
}

void MainWindow::updateWindowTitle()
{
    ComparePage *page = currentComparePage();
    if (!page) {
        setWindowTitle(QStringLiteral("XmCompare"));
        return;
    }
    setWindowTitle(QStringLiteral("XmCompare - %1 - %2")
                       .arg(page->sessionTitle(), sessionTypeName(page->sessionType())));
}

void MainWindow::updateMenuState()
{
    ComparePage *page = currentComparePage();
    const bool hasPage = page != nullptr;
    if (m_closeAction)
        m_closeAction->setEnabled(hasPage);
    if (m_closeAllAction)
        m_closeAllAction->setEnabled(m_tabs->count() > 0);
    if (m_openLeftAction)
        m_openLeftAction->setEnabled(hasPage);
    if (m_openRightAction)
        m_openRightAction->setEnabled(hasPage);
    if (m_swapAction)
        m_swapAction->setEnabled(hasPage);
    if (m_refreshAction)
        m_refreshAction->setEnabled(hasPage);
    if (m_copyAction)
        m_copyAction->setEnabled(hasPage);
    if (m_findAction)
        m_findAction->setEnabled(page && page->supportsFind());
    if (m_findNextAction)
        m_findNextAction->setEnabled(page && page->supportsFind());
}

void MainWindow::loadViewSettings()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("view"));
    m_toolBarVisible = settings.value(QStringLiteral("toolBar"), true).toBool();
    m_statusBarVisible = settings.value(QStringLiteral("statusBar"), true).toBool();
    m_sessionPanelVisible = settings.value(QStringLiteral("sessionPanel"), true).toBool();
    m_syntaxEnabled = settings.value(QStringLiteral("syntaxHighlight"), true).toBool();
    m_sessionSortByName = settings.value(QStringLiteral("sessionSortByName"), false).toBool();
    m_iconSize = settings.value(QStringLiteral("iconSize"), 24).toInt();
    m_uiFontSize = qBound(8, settings.value(QStringLiteral("uiFontSize"), 9).toInt(), 14);
    settings.endGroup();

    if (m_iconSize != 16 && m_iconSize != 24 && m_iconSize != 32)
        m_iconSize = 24;

    if (m_toolBarAction) {
        const QSignalBlocker blocker(m_toolBarAction);
        m_toolBarAction->setChecked(m_toolBarVisible);
    }
    if (m_statusBarAction) {
        const QSignalBlocker blocker(m_statusBarAction);
        m_statusBarAction->setChecked(m_statusBarVisible);
    }
    if (m_sessionPanelAction) {
        const QSignalBlocker blocker(m_sessionPanelAction);
        m_sessionPanelAction->setChecked(m_sessionPanelVisible);
    }
    if (m_syntaxAction) {
        const QSignalBlocker blocker(m_syntaxAction);
        m_syntaxAction->setChecked(m_syntaxEnabled);
    }
    if (m_iconGroup) {
        for (QAction *action : m_iconGroup->actions()) {
            const QSignalBlocker blocker(action);
            action->setChecked(action->data().toInt() == m_iconSize);
        }
    }
    if (m_fontGroup) {
        for (QAction *action : m_fontGroup->actions()) {
            const QSignalBlocker blocker(action);
            action->setChecked(action->data().toInt() == m_uiFontSize);
        }
    }

    applyViewSettingsToAllPages();
}

void MainWindow::saveViewSettings()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("view"));
    settings.setValue(QStringLiteral("toolBar"), m_toolBarVisible);
    settings.setValue(QStringLiteral("statusBar"), m_statusBarVisible);
    settings.setValue(QStringLiteral("sessionPanel"), m_sessionPanelVisible);
    settings.setValue(QStringLiteral("syntaxHighlight"), m_syntaxEnabled);
    settings.setValue(QStringLiteral("sessionSortByName"), m_sessionSortByName);
    settings.setValue(QStringLiteral("iconSize"), m_iconSize);
    settings.setValue(QStringLiteral("uiFontSize"), m_uiFontSize);
    settings.endGroup();
    settings.sync();
}

void MainWindow::applyViewSettingsToPage(ComparePage *page)
{
    if (!page)
        return;
    page->setToolBarVisible(m_toolBarVisible);
    page->setStatusBarVisible(m_statusBarVisible);
    page->setToolBarIconSize(m_iconSize);
    page->setEditorFontSize(m_uiFontSize);
    if (page->supportsSyntaxHighlight())
        page->setSyntaxHighlightEnabled(m_syntaxEnabled);
}

void MainWindow::applyViewSettingsToAllPages()
{
    if (!m_tabs)
        return;
    for (int i = 0; i < m_tabs->count(); ++i)
        applyViewSettingsToPage(qobject_cast<ComparePage *>(m_tabs->widget(i)));
}

void MainWindow::setToolBarVisible(bool visible)
{
    m_toolBarVisible = visible;
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i) {
        if (auto *page = qobject_cast<ComparePage *>(m_tabs->widget(i)))
            page->setToolBarVisible(visible);
    }
    saveViewSettings();
}

void MainWindow::setStatusBarVisible(bool visible)
{
    m_statusBarVisible = visible;
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i) {
        if (auto *page = qobject_cast<ComparePage *>(m_tabs->widget(i)))
            page->setStatusBarVisible(visible);
    }
    saveViewSettings();
}

void MainWindow::setIconSize(int size)
{
    if (size <= 0)
        return;
    m_iconSize = size;
    if (m_iconGroup) {
        for (QAction *action : m_iconGroup->actions()) {
            const QSignalBlocker blocker(action);
            action->setChecked(action->data().toInt() == size);
        }
    }
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i) {
        if (auto *page = qobject_cast<ComparePage *>(m_tabs->widget(i)))
            page->setToolBarIconSize(size);
    }
    saveViewSettings();
}

void MainWindow::setUiFontSize(int pointSize)
{
    m_uiFontSize = qBound(8, pointSize, 14);
    if (m_fontGroup) {
        for (QAction *action : m_fontGroup->actions()) {
            const QSignalBlocker blocker(action);
            action->setChecked(action->data().toInt() == m_uiFontSize);
        }
    }
    saveViewSettings();
    if (qApp)
        applyAppStyle(*qApp);
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i) {
        if (auto *page = qobject_cast<ComparePage *>(m_tabs->widget(i)))
            page->setEditorFontSize(m_uiFontSize);
    }
}

void MainWindow::setSyntaxHighlightEnabled(bool enabled)
{
    m_syntaxEnabled = enabled;
    if (m_syntaxAction && m_syntaxAction->isChecked() != enabled) {
        const QSignalBlocker blocker(m_syntaxAction);
        m_syntaxAction->setChecked(enabled);
    }
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i) {
        if (auto *page = qobject_cast<ComparePage *>(m_tabs->widget(i));
            page && page->supportsSyntaxHighlight()) {
            page->setSyntaxHighlightEnabled(enabled);
        }
    }
    saveViewSettings();
}

void MainWindow::setSessionSortByName(bool byName)
{
    m_sessionSortByName = byName;
    if (m_home)
        m_home->setSessionSortByName(byName);
    saveViewSettings();
}

int MainWindow::recentPathLimit() const
{
    QSettings settings;
    return qBound(5, settings.value(QStringLiteral("defaults/recentPathCount"), 10).toInt(), 30);
}

int MainWindow::defaultTimestampTolerance() const
{
    QSettings settings;
    return qBound(0,
                  settings.value(QStringLiteral("defaults/timestampToleranceSeconds"), 2).toInt(),
                  86400);
}

QString MainWindow::defaultFolderContentMode() const
{
    QSettings settings;
    const QString value =
        settings.value(QStringLiteral("defaults/folderContentMode"), QStringLiteral("quick"))
            .toString();
    if (value == QLatin1String("crc") || value == QLatin1String("binary")
        || value == QLatin1String("rules") || value == QLatin1String("quick")) {
        return value;
    }
    // 旧版本保存的是布尔值：true 代表逐字节比较。
    return value == QLatin1String("true") ? QStringLiteral("binary") : QStringLiteral("quick");
}

QString MainWindow::defaultEncoding() const
{
    QSettings settings;
    const QString value = settings.value(QStringLiteral("defaults/defaultEncoding")).toString();
    return value == QLatin1String("自动") ? QString() : value;
}

bool MainWindow::autoSaveWithoutConfirm() const
{
    QSettings settings;
    return settings.value(QStringLiteral("defaults/savePolicy"), QStringLiteral("confirm"))
               .toString()
        == QLatin1String("auto");
}

void MainWindow::showOptionsDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("选项"));
    dialog.setMinimumWidth(440);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto *folderGroup = new QGroupBox(QStringLiteral("文件夹比较默认值"), &dialog);
    auto *folderForm = new QFormLayout(folderGroup);
    auto *contentCombo = new QComboBox(folderGroup);
    contentCombo->addItem(QStringLiteral("快速比较（大小 + 时间戳）"), QStringLiteral("quick"));
    contentCombo->addItem(QStringLiteral("CRC 比较"), QStringLiteral("crc"));
    contentCombo->addItem(QStringLiteral("二进制比较"), QStringLiteral("binary"));
    contentCombo->addItem(QStringLiteral("基于规则的比较"), QStringLiteral("rules"));
    const int contentIndex = contentCombo->findData(defaultFolderContentMode());
    contentCombo->setCurrentIndex(contentIndex >= 0 ? contentIndex : 0);
    folderForm->addRow(QStringLiteral("默认比较方式"), contentCombo);

    auto *toleranceSpin = new QSpinBox(folderGroup);
    toleranceSpin->setRange(0, 86400);
    toleranceSpin->setSuffix(QStringLiteral(" 秒"));
    toleranceSpin->setValue(defaultTimestampTolerance());
    folderForm->addRow(QStringLiteral("时间容差"), toleranceSpin);
    layout->addWidget(folderGroup);

    auto *textGroup = new QGroupBox(QStringLiteral("文本比较默认值"), &dialog);
    auto *textForm = new QFormLayout(textGroup);
    auto *encodingCombo = new QComboBox(textGroup);
    encodingCombo->addItems({QStringLiteral("自动"), QStringLiteral("UTF-8"),
                             QStringLiteral("GB18030"), QStringLiteral("Latin-1")});
    const QString currentEncoding = defaultEncoding();
    encodingCombo->setCurrentText(currentEncoding.isEmpty() ? QStringLiteral("自动")
                                                           : currentEncoding);
    textForm->addRow(QStringLiteral("默认编码"), encodingCombo);

    auto *saveCombo = new QComboBox(textGroup);
    saveCombo->addItem(QStringLiteral("保存前逐侧确认"), QStringLiteral("confirm"));
    saveCombo->addItem(QStringLiteral("直接保存（不确认）"), QStringLiteral("auto"));
    saveCombo->setCurrentIndex(autoSaveWithoutConfirm() ? 1 : 0);
    textForm->addRow(QStringLiteral("编辑保存策略"), saveCombo);
    layout->addWidget(textGroup);

    auto *recentGroup = new QGroupBox(QStringLiteral("最近路径"), &dialog);
    auto *recentForm = new QFormLayout(recentGroup);
    auto *recentSpin = new QSpinBox(recentGroup);
    recentSpin->setRange(5, 30);
    recentSpin->setSuffix(QStringLiteral(" 条"));
    recentSpin->setValue(recentPathLimit());
    recentForm->addRow(QStringLiteral("主页记录条数"), recentSpin);
    layout->addWidget(recentGroup);

    layout->addStretch(1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const QString contentModeKey = contentCombo->currentData().toString();
    const bool compareContents = contentModeKey != QLatin1String("quick");
    const QString encoding = encodingCombo->currentText() == QStringLiteral("自动")
        ? QString()
        : encodingCombo->currentText();
    const QString savePolicy = saveCombo->currentData().toString();

    QSettings settings;
    settings.beginGroup(QStringLiteral("defaults"));
    settings.setValue(QStringLiteral("folderContentMode"), contentModeKey);
    settings.setValue(QStringLiteral("timestampToleranceSeconds"), toleranceSpin->value());
    settings.setValue(QStringLiteral("defaultEncoding"), encoding);
    settings.setValue(QStringLiteral("savePolicy"), savePolicy);
    settings.setValue(QStringLiteral("recentPathCount"), recentSpin->value());
    settings.endGroup();
    settings.sync();

    // 即时生效：更新已打开的比较页。
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i) {
        QWidget *widget = m_tabs->widget(i);
        if (auto *folderPage = qobject_cast<FolderComparePage *>(widget)) {
            FolderCompareOptions options = folderPage->compareOptions();
            options.compareContents = compareContents;
            if (compareContents)
                options.contentMode = contentCompareModeFromKey(contentModeKey);
            options.timestampToleranceSeconds = toleranceSpin->value();
            folderPage->setCompareOptions(options);
        } else if (auto *textPage = qobject_cast<TextComparePage *>(widget)) {
            textPage->setDefaultEncoding(encoding);
        }
    }

    for (QStringList *list : {&m_recentLeft, &m_recentRight}) {
        while (list->size() > recentPathLimit())
            list->removeLast();
    }
    saveRecentPaths();
    if (m_home)
        m_home->setRecentPaths(m_recentLeft, m_recentRight);
}

void MainWindow::showShortcutsDialog()
{
    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("快捷键一览"));
    box.setIcon(QMessageBox::Information);
    box.setText(QStringLiteral("XmCompare 快捷键"));
    box.setInformativeText(
        QStringLiteral("会话\n"
                       "  Ctrl+Shift+F    新建文件夹比较\n"
                       "  Ctrl+Shift+T    新建文本比较\n"
                       "  Ctrl+W          关闭当前会话\n"
                       "  Ctrl+Q          退出\n\n"
                       "比较\n"
                       "  F5              刷新比较\n"
                       "  Ctrl+Shift+X    交换左右\n"
                       "  Alt+↓ / Alt+↑   下一个 / 上一个差异区段\n"
                       "  F2              完整编辑（文本比较）\n"
                       "  Ctrl+F2         切换书签\n"
                       "  Shift+F2        下一个书签\n"
                       "  Ctrl+Shift+F2   上一个书签\n"
                       "  F7              对齐方式（文本比较）\n"
                       "  Ctrl+R          复制区段到另一侧（文本比较）\n"
                       "  Ctrl+Shift+R    复制行到另一侧（文本比较）\n"
                       "  Ctrl+D          选择当前区段内容（文本比较）\n"
                       "  Delete          删除所选条目（文件夹比较）\n\n"
                       "查找与编辑\n"
                       "  Ctrl+F          查找\n"
                       "  F3              查找下一个\n"
                       "  Esc             关闭查找条\n"
                       "  Ctrl+S          保存修改（文本比较编辑模式）\n\n"
                       "视图\n"
                       "  Alt+Home        返回主页\n"
                       "  F1              快捷键一览"));
    box.exec();
}

void MainWindow::showAboutDialog()
{
    QMessageBox::about(
        this, QStringLiteral("关于 XmCompare"),
        QStringLiteral("<b>XmCompare %1</b><br><br>"
                       "Windows 桌面端文件比较工具（C++ / Qt），"
                       "以会话方式管理文件夹比较与文本比较。<br><br>"
                       "构建时间：%2<br>"
                       "Qt 编译版本：%3<br>"
                       "Qt 运行时版本：%4<br><br>"
                       "本版本支持文件夹比较与文本比较。")
            .arg(QApplication::applicationVersion(),
                 QStringLiteral(__DATE__ " " __TIME__), QStringLiteral(QT_VERSION_STR),
                 QString::fromLatin1(qVersion())));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_saveTimer)
        m_saveTimer->stop();
    m_pendingSaves.clear();
    for (int i = 0; i < m_tabs->count(); ++i)
        flushPage(qobject_cast<ComparePage *>(m_tabs->widget(i)));

    QSettings settings;
    settings.beginGroup(QStringLiteral("window"));
    settings.setValue(QStringLiteral("geometry"), saveGeometry());
    settings.endGroup();
    settings.sync();
    event->accept();
}
