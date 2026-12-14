#include "homepage.h"

#include "icons.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QHash>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <exception>

#include <algorithm>

class PathDropZone : public QFrame {
    Q_OBJECT

public:
    explicit PathDropZone(bool leftSide, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_leftSide(leftSide)
    {
        setObjectName(QStringLiteral("pathDropZone"));
        setAcceptDrops(true);
        setAttribute(Qt::WA_StyledBackground, true);
        setMinimumHeight(178);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setStyleSheet(QStringLiteral(
            "QFrame#pathDropZone { background: #fbfcfd; border: 2px dashed #b9c6d4;"
            " border-radius: 5px; }"
            "QFrame#pathDropZone[dragActive=\"true\"] { background: #e8f2fd;"
            " border-color: #4a90d9; }"
            "QFrame#pathDropZone[filled=\"true\"] { background: #f5faff;"
            " border: 1px solid #9fc2e6; }"
            "QLabel { background: transparent; }"));

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(12, 10, 12, 10);
        layout->setSpacing(6);

        auto *iconLabel = new QLabel(this);
        iconLabel->setPixmap(makeIcon(IconKind::CompareFolder).pixmap(40, 40));
        iconLabel->setAlignment(Qt::AlignCenter);
        layout->addWidget(iconLabel);

        m_titleLabel = new QLabel(leftSide ? QStringLiteral("左侧") : QStringLiteral("右侧"), this);
        QFont titleFont = m_titleLabel->font();
        titleFont.setPointSizeF(10.0);
        titleFont.setBold(true);
        m_titleLabel->setFont(titleFont);
        m_titleLabel->setAlignment(Qt::AlignCenter);
        layout->addWidget(m_titleLabel);

        auto *hint = new QLabel(QStringLiteral("拖放文件夹或文件到此处"), this);
        hint->setStyleSheet(QStringLiteral("color: #7a828b;"));
        hint->setAlignment(Qt::AlignCenter);
        layout->addWidget(hint);

        m_pathEdit = new QComboBox(this);
        m_pathEdit->setEditable(true);
        m_pathEdit->setInsertPolicy(QComboBox::NoInsert);
        m_pathEdit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        m_pathEdit->setFixedHeight(21);
        m_pathEdit->lineEdit()->setAlignment(Qt::AlignCenter);
        m_pathEdit->lineEdit()->setPlaceholderText(QStringLiteral("尚未选择"));
        m_pathEdit->setToolTip(QStringLiteral("可直接输入路径，或从最近路径中选择"));
        m_pathEdit->setStyleSheet(QStringLiteral(
            "QComboBox { background: transparent; border: none; color: #8a9098; }"
            "QComboBox QAbstractItemView { background: #ffffff; border: 1px solid #c3ccd6;"
            " selection-background-color: #cfe3f7; selection-color: #10233a; }"));
        layout->addWidget(m_pathEdit);
        connect(m_pathEdit, QOverload<int>::of(&QComboBox::activated), this,
                [this](int) { setPath(m_pathEdit->currentText()); });
        connect(m_pathEdit->lineEdit(), &QLineEdit::returnPressed, this,
                [this]() { setPath(m_pathEdit->currentText()); });

        auto *browseButton = new QToolButton(this);
        browseButton->setText(QStringLiteral("浏览…"));
        browseButton->setIcon(makeIcon(IconKind::Browse));
        browseButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        browseButton->setIconSize(QSize(16, 16));
        browseButton->setPopupMode(QToolButton::InstantPopup);

        auto *browseMenu = new QMenu(browseButton);
        browseMenu->addAction(QStringLiteral("选择文件夹…"), this, [this]() {
            const QString start = m_path.isEmpty() ? QDir::homePath() : m_path;
            const QString path = QFileDialog::getExistingDirectory(
                this, m_leftSide ? QStringLiteral("选择左侧文件夹")
                                 : QStringLiteral("选择右侧文件夹"),
                start);
            if (!path.isEmpty())
                setPath(path);
        });
        browseMenu->addAction(QStringLiteral("选择文件…"), this, [this]() {
            const QString start = m_path.isEmpty() ? QDir::homePath()
                                                   : QFileInfo(m_path).absolutePath();
            const QString path = QFileDialog::getOpenFileName(
                this, m_leftSide ? QStringLiteral("选择左侧文件")
                                 : QStringLiteral("选择右侧文件"),
                start);
            if (!path.isEmpty())
                setPath(path);
        });
        browseButton->setMenu(browseMenu);
        browseButton->setStyleSheet(QStringLiteral(
            "QToolButton { background: #ffffff; border: 1px solid #c3ccd6; border-radius: 3px;"
            " padding: 3px 12px; }"
            "QToolButton:hover { border-color: #7fa9d5; background: #f3f9ff; }"));
        layout->addWidget(browseButton, 0, Qt::AlignHCenter);
    }

    void setPath(const QString &path)
    {
        const QString clean = path.trimmed();
        if (clean == m_path)
            return;
        m_path = clean;
        {
            const QSignalBlocker blocker(m_pathEdit);
            if (m_path.isEmpty())
                m_pathEdit->setEditText(QString());
            else
                m_pathEdit->setEditText(QDir::toNativeSeparators(m_path));
        }
        m_pathEdit->setStyleSheet(m_path.isEmpty()
                                      ? QStringLiteral(
                                            "QComboBox { background: transparent; border: none;"
                                            " color: #8a9098; }"
                                            "QComboBox QAbstractItemView { background: #ffffff;"
                                            " border: 1px solid #c3ccd6;"
                                            " selection-background-color: #cfe3f7;"
                                            " selection-color: #10233a; }")
                                      : QStringLiteral(
                                            "QComboBox { background: transparent; border: none;"
                                            " color: #1565c0; }"
                                            "QComboBox QAbstractItemView { background: #ffffff;"
                                            " border: 1px solid #c3ccd6;"
                                            " selection-background-color: #cfe3f7;"
                                            " selection-color: #10233a; }"));
        m_pathEdit->setToolTip(m_path.isEmpty()
                                   ? QStringLiteral("可直接输入路径，或从最近路径中选择")
                                   : QDir::toNativeSeparators(m_path));
        setProperty("filled", !m_path.isEmpty());
        style()->unpolish(this);
        style()->polish(this);
        emit pathChanged(m_path);
    }

    void setRecentPaths(const QStringList &paths)
    {
        m_recentPaths = paths;
        const QSignalBlocker blocker(m_pathEdit);
        const QString current = m_pathEdit->currentText();
        m_pathEdit->clear();
        for (const QString &path : m_recentPaths) {
            if (path.trimmed().isEmpty())
                continue;
            m_pathEdit->addItem(QDir::toNativeSeparators(path));
        }
        m_pathEdit->setEditText(current);
    }

    QString path() const { return m_path; }

signals:
    void pathChanged(const QString &path);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (event->mimeData()->hasUrls()) {
            for (const QUrl &url : event->mimeData()->urls()) {
                if (url.isLocalFile()) {
                    event->acceptProposedAction();
                    setProperty("dragActive", true);
                    style()->unpolish(this);
                    style()->polish(this);
                    return;
                }
            }
        }
        event->ignore();
    }

    void dragLeaveEvent(QDragLeaveEvent *event) override
    {
        QFrame::dragLeaveEvent(event);
        setProperty("dragActive", false);
        style()->unpolish(this);
        style()->polish(this);
    }

    void dropEvent(QDropEvent *event) override
    {
        setProperty("dragActive", false);
        style()->unpolish(this);
        style()->polish(this);

        if (!event->mimeData()->hasUrls()) {
            event->ignore();
            return;
        }
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile()) {
                setPath(url.toLocalFile());
                event->acceptProposedAction();
                return;
            }
        }
        event->ignore();
    }

private:
    bool m_leftSide;
    QString m_path;
    QLabel *m_titleLabel = nullptr;
    QComboBox *m_pathEdit = nullptr;
    QStringList m_recentPaths;
};

HomePage::HomePage(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("homePage"));
    setAcceptDrops(true);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createSidebar());
    layout->addWidget(createMainArea(), 1);
}

QWidget *HomePage::createSidebar()
{
    auto *sidebar = new QWidget(this);
    m_sidebar = sidebar;
    sidebar->setObjectName(QStringLiteral("homeSidebar"));
    sidebar->setAttribute(Qt::WA_StyledBackground, true);
    sidebar->setFixedWidth(242);
    sidebar->setStyleSheet(QStringLiteral(
        "QWidget#homeSidebar { background: #f6f7f9; border-right: 1px solid #dfe3e8; }"
        "QLabel { background: transparent; }"
        "QTreeWidget { background: transparent; border: none; }"
        "QTreeWidget::item { padding: 3px 2px; }"
        "QTreeWidget::item:selected { background: #cfe3f7; color: #10233a; }"
        "QTreeWidget::item:hover:!selected { background: #e9f1fa; }"));

    auto *layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(9, 10, 9, 8);
    layout->setSpacing(6);

    auto *titleRow = new QHBoxLayout();
    titleRow->setSpacing(4);
    auto *title = new QLabel(QStringLiteral("会话"), sidebar);
    QFont titleFont = title->font();
    titleFont.setPointSizeF(11.5);
    titleFont.setBold(true);
    title->setFont(titleFont);
    titleRow->addWidget(title);
    titleRow->addStretch(1);

    m_sortButton = new QToolButton(sidebar);
    m_sortButton->setText(QStringLiteral("时间"));
    m_sortButton->setIcon(makeIcon(IconKind::ArrowDown));
    m_sortButton->setIconSize(QSize(11, 11));
    m_sortButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_sortButton->setPopupMode(QToolButton::InstantPopup);
    m_sortButton->setToolTip(QStringLiteral("切换会话排序方式"));
    m_sortButton->setStyleSheet(QStringLiteral(
        "QToolButton { background: #ffffff; border: 1px solid #c3ccd6; border-radius: 3px;"
        " padding: 2px 4px; }"
        "QToolButton:hover { border-color: #7fa9d5; background: #f3f9ff; }"));
    auto *sortMenu = new QMenu(m_sortButton);
    QAction *byTime = sortMenu->addAction(QStringLiteral("按时间排序"));
    QAction *byName = sortMenu->addAction(QStringLiteral("按名称排序"));
    connect(byTime, &QAction::triggered, this, [this]() { setSessionSortByName(false); });
    connect(byName, &QAction::triggered, this, [this]() { setSessionSortByName(true); });
    m_sortButton->setMenu(sortMenu);
    titleRow->addWidget(m_sortButton);

    auto *newButton = new QToolButton(sidebar);
    newButton->setText(QStringLiteral("新建会话"));
    newButton->setIcon(makeIcon(IconKind::Add));
    newButton->setIconSize(QSize(16, 16));
    newButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    newButton->setPopupMode(QToolButton::InstantPopup);
    auto *newMenu = new QMenu(newButton);
    newMenu->addAction(makeIcon(IconKind::CompareFolder), QStringLiteral("文件夹比较"),
                       this, [this]() { emit newFolderRequested(); });
    newMenu->addAction(makeIcon(IconKind::CompareText), QStringLiteral("文本比较"),
                       this, [this]() { emit newTextRequested(); });
    newButton->setMenu(newMenu);
    newButton->setStyleSheet(QStringLiteral(
        "QToolButton { background: #ffffff; border: 1px solid #c3ccd6; border-radius: 3px;"
        " padding: 3px 6px; }"
        "QToolButton:hover { border-color: #7fa9d5; background: #f3f9ff; }"));
    titleRow->addWidget(newButton);
    layout->addLayout(titleRow);

    auto *subtitle = new QLabel(QStringLiteral("自动保存最近打开的会话"), sidebar);
    QFont subtitleFont = subtitle->font();
    subtitleFont.setPointSizeF(8.0);
    subtitle->setFont(subtitleFont);
    subtitle->setStyleSheet(QStringLiteral("color: #7d858e;"));
    layout->addWidget(subtitle);

    m_searchEdit = new QLineEdit(sidebar);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索会话…"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setFixedHeight(22);
    m_searchEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: #ffffff; border: 1px solid #c3ccd6; border-radius: 3px;"
        " padding: 1px 5px; }"));
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() { rebuildSessionTree(); });
    layout->addWidget(m_searchEdit);

    m_sessionTree = new QTreeWidget(sidebar);
    m_sessionTree->setHeaderHidden(true);
    m_sessionTree->setRootIsDecorated(false);
    m_sessionTree->setIndentation(10);
    m_sessionTree->setAnimated(true);
    m_sessionTree->setUniformRowHeights(true);
    m_sessionTree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_sessionTree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_sessionTree->setIconSize(QSize(16, 16));
    QFont treeFont = m_sessionTree->font();
    treeFont.setPointSizeF(8.8);
    m_sessionTree->setFont(treeFont);
    layout->addWidget(m_sessionTree, 1);

    auto *footer = new QLabel(QStringLiteral("会话记录保存在用户目录"), sidebar);
    footer->setStyleSheet(QStringLiteral("color: #969ca4;"));
    QFont footerFont = footer->font();
    footerFont.setPointSizeF(7.5);
    footer->setFont(footerFont);
    layout->addWidget(footer);

    connect(m_sessionTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        if (!item)
            return;
        const QString id = item->data(0, Qt::UserRole).toString();
        if (!id.isEmpty())
            emit sessionChosen(id);
    });
    connect(m_sessionTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
        if (!item)
            return;
        const QString id = item->data(0, Qt::UserRole).toString();
        if (!id.isEmpty())
            emit sessionChosen(id);
    });
    connect(m_sessionTree, &QTreeWidget::customContextMenuRequested, this,
            &HomePage::showSessionContextMenu);

    return sidebar;
}

QWidget *HomePage::createMainArea()
{
    auto *mainArea = new QWidget(this);
    mainArea->setObjectName(QStringLiteral("homeMain"));
    mainArea->setAttribute(Qt::WA_StyledBackground, true);
    mainArea->setStyleSheet(QStringLiteral(
        "QWidget#homeMain { background: #ffffff; }"
        "QLabel { background: transparent; }"));

    auto *layout = new QVBoxLayout(mainArea);
    layout->setContentsMargins(28, 24, 28, 20);
    layout->setSpacing(14);

    auto *banner = new QLabel(QStringLiteral("XmCompare"), mainArea);
    QFont bannerFont = banner->font();
    bannerFont.setPointSizeF(21.0);
    bannerFont.setBold(true);
    banner->setFont(bannerFont);
    banner->setStyleSheet(QStringLiteral("color: #1565c0;"));
    layout->addWidget(banner);

    auto *subtitle = new QLabel(
        QStringLiteral("选择一个历史会话，或将两侧文件夹 / 文件拖入下方开始比较"), mainArea);
    subtitle->setStyleSheet(QStringLiteral("color: #5f6871;"));
    layout->addWidget(subtitle);

    layout->addSpacing(2);

    auto *dropRow = new QHBoxLayout();
    dropRow->setSpacing(12);
    auto *leftZone = new PathDropZone(true, mainArea);
    auto *rightZone = new PathDropZone(false, mainArea);
    m_leftZone = leftZone;
    m_rightZone = rightZone;
    dropRow->addWidget(leftZone, 1);

    auto *swapButton = new QToolButton(mainArea);
    swapButton->setIcon(makeIcon(IconKind::Swap));
    swapButton->setIconSize(QSize(26, 26));
    swapButton->setAutoRaise(true);
    swapButton->setToolTip(QStringLiteral("交换左右两侧"));
    swapButton->setFixedSize(34, 34);
    connect(swapButton, &QToolButton::clicked, this, [this]() {
        const QString left = m_leftZone->path();
        const QString right = m_rightZone->path();
        m_leftZone->setPath(right);
        m_rightZone->setPath(left);
    });
    dropRow->addWidget(swapButton, 0, Qt::AlignCenter);
    dropRow->addWidget(rightZone, 1);
    layout->addLayout(dropRow);

    auto *actionRow = new QHBoxLayout();
    actionRow->setSpacing(8);
    m_hintLabel = new QLabel(QStringLiteral("两侧类型一致（两个文件夹或两个文件）时自动进入比较"),
                             mainArea);
    m_hintLabel->setStyleSheet(QStringLiteral("color: #7d858e;"));
    QFont hintFont = m_hintLabel->font();
    hintFont.setPointSizeF(8.0);
    m_hintLabel->setFont(hintFont);
    actionRow->addWidget(m_hintLabel, 1);

    m_clearButton = new QPushButton(QStringLiteral("清除"), mainArea);
    actionRow->addWidget(m_clearButton);

    m_compareButton = new QPushButton(QStringLiteral("开始比较"), mainArea);
    m_compareButton->setDefault(true);
    m_compareButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2f7fd1; color: #ffffff; border: 1px solid #2a6fb7;"
        " border-radius: 3px; padding: 4px 22px; }"
        "QPushButton:hover { background: #3d8bd9; }"
        "QPushButton:disabled { background: #d7dbe0; color: #8a9098; border-color: #c9ced4; }"));
    actionRow->addWidget(m_compareButton);
    layout->addLayout(actionRow);

    connect(m_clearButton, &QPushButton::clicked, this, [this]() {
        m_leftZone->setPath(QString());
        m_rightZone->setPath(QString());
    });
    connect(m_compareButton, &QPushButton::clicked, this, [this]() { openFromDropZones(); });

    auto autoOpen = [this](const QString &) {
        updateCompareButton();
        if (m_leftZone->path().isEmpty() || m_rightZone->path().isEmpty()) {
            m_hintLabel->setText(
                QStringLiteral("两侧类型一致（两个文件夹或两个文件）时自动进入比较"));
            m_hintLabel->setStyleSheet(QStringLiteral("color: #7d858e;"));
            return;
        }

        const QFileInfo leftInfo(m_leftZone->path());
        const QFileInfo rightInfo(m_rightZone->path());
        const bool bothDirs = leftInfo.isDir() && rightInfo.isDir();
        const bool bothFiles = leftInfo.isFile() && rightInfo.isFile();
        if (!bothDirs && !bothFiles) {
            m_hintLabel->setText(QStringLiteral("两侧类型需一致：两个文件夹，或两个文件"));
            m_hintLabel->setStyleSheet(QStringLiteral("color: #b00020;"));
            return;
        }
        m_hintLabel->setText(QStringLiteral("两侧就绪，正在进入比较…"));
        m_hintLabel->setStyleSheet(QStringLiteral("color: #2e7d32;"));
        if (!m_autoOpening) {
            m_autoOpening = true;
            openFromDropZones();
            m_autoOpening = false;
        }
    };
    connect(leftZone, &PathDropZone::pathChanged, this, autoOpen);
    connect(rightZone, &PathDropZone::pathChanged, this, autoOpen);

    layout->addSpacing(4);

    auto *quickTitle = new QLabel(QStringLiteral("新建比较"), mainArea);
    QFont quickTitleFont = quickTitle->font();
    quickTitleFont.setPointSizeF(10.0);
    quickTitleFont.setBold(true);
    quickTitle->setFont(quickTitleFont);
    layout->addWidget(quickTitle);
    layout->addWidget(createQuickTiles());

    layout->addStretch(1);

    auto *footer = new QLabel(
        QStringLiteral("本期支持文件夹比较与文本比较 · C++ / Qt"), mainArea);
    footer->setStyleSheet(QStringLiteral("color: #969ca4;"));
    QFont footerFont = footer->font();
    footerFont.setPointSizeF(8.0);
    footer->setFont(footerFont);
    layout->addWidget(footer);

    updateCompareButton();
    return mainArea;
}

QWidget *HomePage::createQuickTiles()
{
    auto *container = new QWidget(this);
    auto *layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto makeTile = [this, container](IconKind icon, const QString &title,
                                      const QString &description) {
        auto *button = new QToolButton(container);
        button->setObjectName(QStringLiteral("quickTile"));
        button->setText(title + QLatin1Char('\n') + description);
        button->setIcon(makeIcon(icon));
        button->setIconSize(QSize(38, 38));
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setFixedSize(196, 92);
        QFont font = button->font();
        font.setPointSizeF(9.0);
        button->setFont(font);
        button->setStyleSheet(QStringLiteral(
            "QToolButton#quickTile { background: #ffffff; border: 1px solid #d3d9e0;"
            " border-radius: 5px; padding: 8px 14px; }"
            "QToolButton#quickTile:hover { border-color: #7fa9d5; background: #f3f9ff; }"
            "QToolButton#quickTile:pressed { background: #e3f0fc; }"));
        return button;
    };

    auto *folderTile = makeTile(IconKind::CompareFolder, QStringLiteral("文件夹比较"),
                                QStringLiteral("左右目录对照"));
    auto *textTile = makeTile(IconKind::CompareText, QStringLiteral("文本比较"),
                              QStringLiteral("双栏文本差异"));
    connect(folderTile, &QToolButton::clicked, this, [this]() { emit newFolderRequested(); });
    connect(textTile, &QToolButton::clicked, this, [this]() { emit newTextRequested(); });

    layout->addWidget(folderTile);
    layout->addWidget(textTile);
    layout->addStretch(1);
    return container;
}

void HomePage::setSessions(const QVector<SessionInfo> &sessions)
{
    m_sessions = sessions;
    rebuildSessionTree();
}

void HomePage::setRecentPaths(const QStringList &left, const QStringList &right)
{
    m_recentLeft = left;
    m_recentRight = right;
    if (m_leftZone)
        m_leftZone->setRecentPaths(m_recentLeft);
    if (m_rightZone)
        m_rightZone->setRecentPaths(m_recentRight);
}

void HomePage::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void HomePage::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }

    QStringList paths;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = QDir::cleanPath(url.toLocalFile());
        if (path.isEmpty() || paths.contains(path))
            continue;
        paths.append(path);
    }

    if (paths.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    handleDroppedPaths(paths);
}

void HomePage::handleDroppedPaths(const QStringList &paths)
{
    const auto showHint = [this](const QString &text, bool error) {
        if (!m_hintLabel)
            return;
        m_hintLabel->setText(text);
        m_hintLabel->setStyleSheet(error ? QStringLiteral("color: #b00020;")
                                         : QStringLiteral("color: #7d858e;"));
    };

    // 拖入时先一次性填好两侧再决定是否打开，避免旧路径的另一侧触发中途自动比较。
    const auto setZonePaths = [this](const QString &left, const QString &right) {
        const bool guard = m_autoOpening;
        m_autoOpening = true;
        m_leftZone->setPath(left);
        m_rightZone->setPath(right);
        m_autoOpening = guard;
        updateCompareButton();
    };

    if (paths.size() > 2) {
        QMessageBox::information(this, QStringLiteral("拖入路径过多"),
                                 QStringLiteral("一次最多拖入两个路径（左侧与右侧）。"));
        showHint(QStringLiteral("一次最多比较两个路径"), true);
        return;
    }

    try {
    if (paths.size() == 1) {
        const QString single = paths.first();
        const QFileInfo info(single);
        if (!info.exists()) {
            showHint(QStringLiteral("路径不存在：%1").arg(QDir::toNativeSeparators(single)), true);
            return;
        }
        if (info.isDir()) {
            QDir dir(single);
            const QFileInfoList children =
                dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
            if (children.size() == 2) {
                setZonePaths(children.at(0).absoluteFilePath(), children.at(1).absoluteFilePath());
                openFromDropZones();
                return;
            }
        }
        if (m_leftZone->path().isEmpty()) {
            setZonePaths(single, m_rightZone->path());
            showHint(QStringLiteral("已填入左侧，请再拖入或选择右侧"), false);
        } else {
            setZonePaths(m_leftZone->path(), single);
            showHint(QStringLiteral("已填入右侧"), false);
        }
        return;
    }

    setZonePaths(paths.at(0), paths.at(1));
    openFromDropZones();
    } catch (const std::exception &exception) {
        showHint(QStringLiteral("处理拖入路径失败：%1").arg(QString::fromUtf8(exception.what())),
                 true);
    } catch (...) {
        showHint(QStringLiteral("处理拖入路径失败"), true);
    }
}

void HomePage::clearDropZones()
{
    m_leftZone->setPath(QString());
    m_rightZone->setPath(QString());
}

void HomePage::rebuildSessionTree()
{
    if (!m_sessionTree)
        return;

    m_sessionTree->clear();

    const QString filter = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    QVector<SessionInfo> visible;
    for (const SessionInfo &session : m_sessions) {
        if (!filter.isEmpty()) {
            const QString haystack = SessionStore::displayTitle(session) + QLatin1Char('\n')
                + session.leftPath + QLatin1Char('\n') + session.rightPath;
            if (!haystack.contains(filter, Qt::CaseInsensitive))
                continue;
        }
        visible.append(session);
    }

    // 收藏（固定）的会话排在最前；其余按当前排序方式，同值时按 id 兜底保证顺序确定。
    std::stable_sort(visible.begin(), visible.end(),
                     [this](const SessionInfo &a, const SessionInfo &b) {
                         if (a.favorite != b.favorite)
                             return a.favorite;
                         if (m_sortByName) {
                             const int compare = QString::compare(
                                 SessionStore::displayTitle(a),
                                 SessionStore::displayTitle(b), Qt::CaseInsensitive);
                             if (compare != 0)
                                 return compare < 0;
                             return a.id < b.id;
                         }
                         if (a.lastOpened == b.lastOpened)
                             return a.id < b.id;
                         return a.lastOpened > b.lastOpened;
                     });

    if (visible.isEmpty()) {
        auto *empty = new QTreeWidgetItem(m_sessionTree);
        empty->setText(0, filter.isEmpty() ? QStringLiteral("暂无历史会话")
                                           : QStringLiteral("没有匹配的会话"));
        empty->setFlags(Qt::NoItemFlags);
        empty->setForeground(0, QColor(0x99, 0x9f, 0xa6));
        return;
    }

    const QStringList order = {QStringLiteral("今天"), QStringLiteral("昨天"),
                               QStringLiteral("2 天前"), QStringLiteral("3 天前"),
                               QStringLiteral("4-6 天前"), QStringLiteral("超过 6 天以前")};
    QHash<QString, QTreeWidgetItem *> groups;

    for (const SessionInfo &session : visible) {
        QTreeWidgetItem *parent = nullptr;
        if (!m_sortByName) {
            const QString label = SessionStore::groupLabel(session.lastOpened);
            QTreeWidgetItem *group = groups.value(label, nullptr);
            if (!group) {
                group = new QTreeWidgetItem(m_sessionTree);
                group->setText(0, label);
                group->setFlags(Qt::ItemIsEnabled);
                QFont groupFont = group->font(0);
                groupFont.setBold(true);
                groupFont.setPointSizeF(8.3);
                group->setFont(0, groupFont);
                group->setForeground(0, QColor(0x6f, 0x77, 0x80));
                groups.insert(label, group);
            }
            parent = group;
        }

        auto *item = parent ? new QTreeWidgetItem(parent)
                            : new QTreeWidgetItem(m_sessionTree);
        item->setText(0, (session.favorite ? QStringLiteral("★ ")
                                          : QString())
                              + SessionStore::displayTitle(session));
        item->setIcon(0, makeIcon(session.type == SessionType::Folder ? IconKind::CompareFolder
                                                                     : IconKind::CompareText));
        item->setData(0, Qt::UserRole, session.id);
        item->setData(0, Qt::UserRole + 1, static_cast<int>(session.type));
        item->setData(0, Qt::UserRole + 2, session.favorite);

        const bool leftExists = QFileInfo::exists(session.leftPath);
        const bool rightExists = QFileInfo::exists(session.rightPath);
        if (!leftExists || !rightExists)
            item->setForeground(0, QColor(0x8a, 0x90, 0x98));

        item->setToolTip(0, QStringLiteral("%1%2\n左侧：%3\n右侧：%4\n最后打开：%5")
                                .arg(session.favorite ? QStringLiteral("★ 已收藏\n") : QString(),
                                     sessionTypeName(session.type),
                                     QDir::toNativeSeparators(session.leftPath),
                                     QDir::toNativeSeparators(session.rightPath),
                                     session.lastOpened.toString(Qt::ISODate)));
    }

    for (const QString &label : order) {
        if (QTreeWidgetItem *group = groups.value(label, nullptr))
            group->setExpanded(true);
    }
}

void HomePage::setSidebarVisible(bool visible)
{
    if (m_sidebar)
        m_sidebar->setVisible(visible);
}

void HomePage::setSessionSortByName(bool byName)
{
    m_sortByName = byName;
    if (m_sortButton) {
        m_sortButton->setText(byName ? QStringLiteral("名称") : QStringLiteral("时间"));
        m_sortButton->setToolTip(byName ? QStringLiteral("当前按名称排序")
                                        : QStringLiteral("当前按时间排序"));
    }
    QSettings settings;
    settings.setValue(QStringLiteral("view/sessionSortByName"), byName);
    rebuildSessionTree();
}

void HomePage::updateCompareButton()
{
    const bool ready = !m_leftZone->path().isEmpty() && !m_rightZone->path().isEmpty();
    if (m_compareButton)
        m_compareButton->setEnabled(ready);
}

void HomePage::openFromDropZones()
{
    const QString left = m_leftZone->path();
    const QString right = m_rightZone->path();
    if (left.isEmpty() || right.isEmpty()) {
        m_hintLabel->setText(QStringLiteral("请先选择左右两侧的文件夹或文件"));
        m_hintLabel->setStyleSheet(QStringLiteral("color: #b00020;"));
        return;
    }

    const QFileInfo leftInfo(left);
    const QFileInfo rightInfo(right);
    if (!leftInfo.exists() || !rightInfo.exists()) {
        m_hintLabel->setText(QStringLiteral("路径不存在，请重新选择"));
        m_hintLabel->setStyleSheet(QStringLiteral("color: #b00020;"));
        return;
    }

    if (leftInfo.isDir() && rightInfo.isDir()) {
        emit openFolderCompare(left, right);
        return;
    }
    if (leftInfo.isFile() && rightInfo.isFile()) {
        emit openTextCompare(left, right);
        return;
    }

    m_hintLabel->setText(QStringLiteral("两侧类型需一致：两个文件夹，或两个文件"));
    m_hintLabel->setStyleSheet(QStringLiteral("color: #b00020;"));
}

void HomePage::showSessionContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_sessionTree->itemAt(position);
    if (!item)
        return;
    const QString id = item->data(0, Qt::UserRole).toString();
    if (id.isEmpty())
        return;

    m_sessionTree->setCurrentItem(item);
    QMenu menu(this);
    menu.addAction(QStringLiteral("打开"), this, [this, id]() { emit sessionChosen(id); });

    const bool favorite = item->data(0, Qt::UserRole + 2).toBool();
    menu.addAction(favorite ? QStringLiteral("取消收藏") : QStringLiteral("收藏（固定）"), this,
                   [this, id, favorite]() { emit favoriteSessionRequested(id, !favorite); });

    menu.addSeparator();
    menu.addAction(QStringLiteral("删除会话记录"), this, [this, id]() {
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this, QStringLiteral("删除会话"),
            QStringLiteral("删除这条会话记录？\n不会删除磁盘上的文件。"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes)
            emit deleteSessionRequested(id);
    });
    menu.exec(m_sessionTree->viewport()->mapToGlobal(position));
}

#include "homepage.moc"
