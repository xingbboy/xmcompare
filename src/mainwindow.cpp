#include "mainwindow.h"

#include "comparepage.h"
#include "foldercomparepage.h"
#include "homepage.h"
#include "icons.h"
#include "textcomparepage.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>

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
    loadRecentPaths();
    refreshHomeSessions();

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
            page->findText();
    });

    QMenu *viewMenu = bar->addMenu(QStringLiteral("视图(&V)"));
    m_homeAction = viewMenu->addAction(makeIcon(IconKind::Home), QStringLiteral("主页(&H)"));
    m_homeAction->setShortcut(QKeySequence(QStringLiteral("Alt+Home")));
    connect(m_homeAction, &QAction::triggered, this, &MainWindow::goHome);

    QMenu *toolsMenu = bar->addMenu(QStringLiteral("工具(&T)"));
    QAction *clearSessions = toolsMenu->addAction(QStringLiteral("清空会话记录…"));
    connect(clearSessions, &QAction::triggered, this, [this]() {
        if (m_store.sessions().isEmpty()) {
            QMessageBox::information(this, QStringLiteral("会话"),
                                     QStringLiteral("当前没有历史会话记录。"));
            return;
        }
        if (QMessageBox::question(this, QStringLiteral("清空会话记录"),
                                  QStringLiteral("清空全部历史会话记录？\n不会删除磁盘上的文件。"),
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
    toolsMenu->addSeparator();
    QAction *openConfig = toolsMenu->addAction(QStringLiteral("打开会话目录"));
    connect(openConfig, &QAction::triggered, this, [this]() {
        const QString directory = SessionStore::sessionsDirectory();
        QDir().mkpath(directory);
        QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
    });

    QMenu *helpMenu = bar->addMenu(QStringLiteral("帮助(&H)"));
    QAction *shortcuts = helpMenu->addAction(QStringLiteral("快捷键"));
    connect(shortcuts, &QAction::triggered, this, [this]() {
        QMessageBox::information(
            this, QStringLiteral("快捷键"),
            QStringLiteral("Ctrl+Shift+F  新建文件夹比较\n"
                           "Ctrl+Shift+T  新建文本比较\n"
                           "Ctrl+W        关闭当前会话\n"
                           "Ctrl+Shift+X  交换左右\n"
                           "F5            刷新比较\n"
                           "Ctrl+F / F3   查找\n"
                           "Alt+Home      返回主页"));
    });
    QAction *about = helpMenu->addAction(QStringLiteral("关于 XmCompare"));
    connect(about, &QAction::triggered, this, [this]() {
        QMessageBox::about(
            this, QStringLiteral("关于 XmCompare"),
            QStringLiteral("<b>XmCompare 1.0</b><br><br>"
                           "Windows 桌面端文件比较工具（C++ / Qt）。<br>"
                           "本版本支持文件夹比较与文本比较。"));
    });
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
    }

    if (activate) {
        m_tabs->setCurrentIndex(index);
        m_stack->setCurrentWidget(m_tabs);
    }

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
    if (type == SessionType::Folder)
        page = new FolderComparePage(leftPath, rightPath, m_tabs);
    else
        page = new TextComparePage(leftPath, rightPath, m_tabs);

    if (record)
        applySessionRecord(page, *record);

    addComparePage(page, true);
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
        while (list->size() > 10)
            list->removeLast();
    }
    if (m_home)
        m_home->setRecentPaths(m_recentLeft, m_recentRight);
}

void MainWindow::rememberRecentPaths(const QString &left, const QString &right)
{
    const auto remember = [](QStringList &list, const QString &path) {
        const QString clean = QDir::cleanPath(path.trimmed());
        if (clean.isEmpty())
            return false;
        for (int i = list.size() - 1; i >= 0; --i) {
            if (list.at(i).compare(clean, Qt::CaseInsensitive) == 0)
                list.removeAt(i);
        }
        list.prepend(clean);
        while (list.size() > 10)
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
