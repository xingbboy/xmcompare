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
#include <QFileInfo>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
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
    refreshHomeSessions();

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
    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(false);
    m_tabs->setElideMode(Qt::ElideRight);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setIconSize(QSize(16, 16));

    m_home = new HomePage(m_tabs);
    const int homeIndex = m_tabs->addTab(m_home, makeIcon(IconKind::Home), QStringLiteral("主页"));
    m_tabs->setTabToolTip(homeIndex, QStringLiteral("XmCompare 会话主页"));
    m_tabs->tabBar()->setTabButton(homeIndex, QTabBar::RightSide, nullptr);
    m_tabs->tabBar()->setTabButton(homeIndex, QTabBar::LeftSide, nullptr);

    setCentralWidget(m_tabs);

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
        for (const SessionInfo &session : sessions)
            m_store.remove(session.id);
        m_store.save();
        refreshHomeSessions();
    });
    toolsMenu->addSeparator();
    QAction *openConfig = toolsMenu->addAction(QStringLiteral("打开配置目录"));
    connect(openConfig, &QAction::triggered, this, [this]() {
        const QFileInfo info(QSettings().fileName());
        QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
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
        if (m_store.remove(id)) {
            m_store.save();
            refreshHomeSessions();
        }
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
    m_tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
    m_tabs->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);

    connect(page, &ComparePage::homeRequested, this, &MainWindow::goHome);
    connect(page, &ComparePage::pathsChanged, this,
            [this, page](const QString &left, const QString &right) {
                handlePathsChanged(page, left, right);
            });

    if (activate)
        m_tabs->setCurrentIndex(index);

    handlePathsChanged(page, page->leftPath(), page->rightPath());
    updateWindowTitle();
    updateMenuState();
    return page;
}

void MainWindow::openSession(SessionType type, const QString &left, const QString &right)
{
    const QString leftPath = left.trimmed();
    const QString rightPath = right.trimmed();

    if (!leftPath.isEmpty() && !rightPath.isEmpty()) {
        const QString key = SessionStore::sessionKey(type, leftPath, rightPath);
        if (ComparePage *existing = m_openPages.value(key, nullptr)) {
            m_tabs->setCurrentWidget(existing);
            const SessionInfo info = m_store.touch(type, leftPath, rightPath);
            Q_UNUSED(info)
            m_store.save();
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

    addComparePage(page, true);
}

void MainWindow::openSessionById(const QString &id)
{
    const SessionInfo *info = m_store.find(id);
    if (!info)
        return;
    openSession(info->type, info->leftPath, info->rightPath);
}

void MainWindow::newSession(SessionType type)
{
    ComparePage *page = nullptr;
    if (type == SessionType::Folder)
        page = new FolderComparePage(QString(), QString(), m_tabs);
    else
        page = new TextComparePage(QString(), QString(), m_tabs);

    addComparePage(page, true);
    startBrowse(page);
}

void MainWindow::startBrowse(ComparePage *page)
{
    QTimer::singleShot(0, page, [page]() { page->browseLeft(); });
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
        m_store.touch(page->sessionType(), left, right);
        m_store.save();
        refreshHomeSessions();
    }

    updateWindowTitle();
    updateMenuState();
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
    return qobject_cast<ComparePage *>(m_tabs->currentWidget());
}

void MainWindow::goHome()
{
    if (m_tabs->indexOf(m_home) < 0)
        return;
    m_tabs->setCurrentWidget(m_home);
    refreshHomeSessions();
    updateWindowTitle();
    updateMenuState();
}

void MainWindow::closeTab(int index)
{
    if (index <= 0 || index >= m_tabs->count())
        return;

    QWidget *widget = m_tabs->widget(index);
    m_tabs->removeTab(index);
    if (auto *page = qobject_cast<ComparePage *>(widget))
        removePageMapping(page);
    widget->deleteLater();

    updateWindowTitle();
    updateMenuState();
}

void MainWindow::closeAllSessions()
{
    for (int i = m_tabs->count() - 1; i > 0; --i) {
        QWidget *widget = m_tabs->widget(i);
        m_tabs->removeTab(i);
        if (auto *page = qobject_cast<ComparePage *>(widget))
            removePageMapping(page);
        widget->deleteLater();
    }
    goHome();
}

void MainWindow::refreshHomeSessions()
{
    if (m_home)
        m_home->setSessions(m_store.sessions());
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
        m_closeAllAction->setEnabled(m_tabs->count() > 1);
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
    QSettings settings;
    settings.beginGroup(QStringLiteral("window"));
    settings.setValue(QStringLiteral("geometry"), saveGeometry());
    settings.endGroup();
    settings.sync();
    m_store.save();
    event->accept();
}
