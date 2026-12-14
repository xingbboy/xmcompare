#include "mainwindow.h"

#include <QAction>
#include <QDir>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSplitter>
#include <QStringList>
#include <QVBoxLayout>

#include "icons.h"
#include "sessiontree.h"
#include "welcomewidget.h"

namespace {
// 参考截图中左侧面板约占窗口宽度的 26%
constexpr int kLeftPanelWidth = 270;
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("XmCompare"));
    resize(1024, 640);
    setMinimumSize(800, 520);

    setupCentralArea();
    setupMenus();
}

void MainWindow::setupCentralArea()
{
    QWidget *panel = new QWidget(this);
    QVBoxLayout *panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->setSpacing(0);

    QLabel *caption = new QLabel(QStringLiteral("会话"), panel);
    caption->setObjectName(QStringLiteral("sessionCaption"));
    caption->setStyleSheet(QStringLiteral(
        "QLabel#sessionCaption { background-color: #FFFFFF; color: #202020;"
        " padding: 3px 6px; border-bottom: 1px solid #C6CBD3; }"));

    m_sessionTree = new SessionTree(panel);
    panelLayout->addWidget(caption);
    panelLayout->addWidget(m_sessionTree, 1);

    m_welcome = new WelcomeWidget(this);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setHandleWidth(1);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->addWidget(panel);
    m_splitter->addWidget(m_welcome);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({kLeftPanelWidth, width() - kLeftPanelWidth});
    m_splitter->setStyleSheet(QStringLiteral(
        "QSplitter::handle { background-color: #A0A0A0; }"));
    setCentralWidget(m_splitter);

    connect(m_sessionTree, &SessionTree::newSessionRequested, this, &MainWindow::createSession);
    connect(m_sessionTree, &SessionTree::sessionActivated, this, &MainWindow::openSession);
    connect(m_welcome, &WelcomeWidget::shortcutActivated, this, &MainWindow::createSession);
    connect(m_welcome, &WelcomeWidget::pathsDropped, this, &MainWindow::handlePathsDropped);
}

void MainWindow::setupMenus()
{
    QMenu *sessionMenu = menuBar()->addMenu(QStringLiteral("会话(&S)"));
    QAction *newFolder = sessionMenu->addAction(QStringLiteral("%1(&F)").arg(compareTypeTitle(CompareType::FolderCompare)));
    newFolder->setIcon(icons::folderPair(16));
    connect(newFolder, &QAction::triggered, this, [this]() { createSession(CompareType::FolderCompare); });

    QAction *newText = sessionMenu->addAction(QStringLiteral("%1(&T)").arg(compareTypeTitle(CompareType::TextCompare)));
    newText->setIcon(icons::textPair(16));
    connect(newText, &QAction::triggered, this, [this]() { createSession(CompareType::TextCompare); });

    sessionMenu->addSeparator();
    QAction *quit = sessionMenu->addAction(QStringLiteral("退出(&X)"));
    connect(quit, &QAction::triggered, this, &QWidget::close);

    QMenu *viewMenu = menuBar()->addMenu(QStringLiteral("视图(&V)"));
    QAction *panelAction = viewMenu->addAction(QStringLiteral("会话面板(&P)"));
    panelAction->setCheckable(true);
    panelAction->setChecked(true);
    connect(panelAction, &QAction::toggled, this, [this](bool visible) {
        if (m_splitter && m_splitter->count() > 0)
            m_splitter->widget(0)->setVisible(visible);
    });

    QMenu *toolMenu = menuBar()->addMenu(QStringLiteral("工具(&T)"));
    QAction *options = toolMenu->addAction(QStringLiteral("选项(&O)..."));
    connect(options, &QAction::triggered, this, [this]() {
        m_welcome->showPlaceholder(QStringLiteral("选项：本轮仅提供主窗口骨架，设置项将在后续版本提供。"));
    });

    QMenu *helpMenu = menuBar()->addMenu(QStringLiteral("帮助(&H)"));
    QAction *about = helpMenu->addAction(QStringLiteral("关于 XmCompare(&A)"));
    connect(about, &QAction::triggered, this, [this]() {
        QMessageBox::about(this,
                           QStringLiteral("关于 XmCompare"),
                           QStringLiteral("<b>XmCompare</b> 0.1.0<br/>"
                                          "文件夹与文本比较工具<br/><br/>"
                                          "当前版本仅包含主窗口骨架：会话列表、拖拽入口与快捷图标。"));
    });
}

void MainWindow::createSession(CompareType type)
{
    m_welcome->showPlaceholder(QStringLiteral("已选择「%1」会话：本轮仅完成界面骨架，比较引擎将在下一轮接入。")
                                   .arg(compareTypeTitle(type)));
}

void MainWindow::openSession(const QString &title, const QString &leftPath, const QString &rightPath)
{
    m_welcome->showPlaceholder(QStringLiteral("会话：%1\n%2 <-> %3").arg(title, leftPath, rightPath));
}

void MainWindow::handlePathsDropped(const QList<QUrl> &urls)
{
    QStringList paths;
    for (const QUrl &url : urls) {
        if (url.isLocalFile())
            paths << QDir::toNativeSeparators(url.toLocalFile());
    }

    if (paths.isEmpty()) {
        m_welcome->showPlaceholder(QStringLiteral("未接收到本地文件夹或文件。"));
        return;
    }

    m_welcome->showPlaceholder(QStringLiteral("已接收 %1 个路径：%2（比较引擎尚未接入）")
                                   .arg(paths.size())
                                   .arg(paths.join(QStringLiteral("  <->  "))));
}
