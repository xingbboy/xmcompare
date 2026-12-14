#include "foldercomparepage.h"

#include "icons.h"
#include "pathbar.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSizePolicy>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStorageInfo>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

constexpr int kNodeRole = Qt::UserRole + 1;
constexpr int kStatusColorRole = Qt::UserRole + 2;
constexpr int kExistsRole = Qt::UserRole + 3;
constexpr int kIsDirRole = Qt::UserRole + 4;
constexpr int kPathRole = Qt::UserRole + 5;

class FolderNameDelegate : public QStyledItemDelegate {
public:
    explicit FolderNameDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        QStyleOptionViewItem background(opt);
        background.text.clear();
        background.icon = QIcon();
        style->drawControl(QStyle::CE_ItemViewItem, &background, painter, opt.widget);

        const bool selected = opt.state & QStyle::State_Selected;
        const QString text = index.data(Qt::DisplayRole).toString();
        const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        const QColor chip = index.data(kStatusColorRole).value<QColor>();

        if (text.isEmpty() && icon.isNull() && !chip.isValid())
            return;

        painter->save();
        painter->setClipRect(opt.rect);

        const int centerY = opt.rect.center().y();
        const bool isDir = index.data(kIsDirRole).toBool();
        int x = opt.rect.left() + 3;
        if (chip.isValid() && !isDir) {
            QRect chipRect(x, centerY - 2, 5, 5);
            painter->fillRect(chipRect, chip);
            painter->setPen(QPen(chip.darker(135), 1));
            painter->drawRect(chipRect.adjusted(0, 0, -1, -1));
            x += 9;
        } else {
            x += 2;
        }

        if (!icon.isNull()) {
            icon.paint(painter, QRect(x, centerY - 8, 16, 16), Qt::AlignCenter,
                       selected ? QIcon::Selected : QIcon::Normal);
            x += 20;
        }

        QColor textColor;
        if (selected) {
            textColor = opt.palette.color(QPalette::HighlightedText);
        } else {
            textColor = index.data(Qt::ForegroundRole).value<QColor>();
            if (!textColor.isValid())
                textColor = opt.palette.color(QPalette::Text);
        }

        painter->setFont(opt.font);
        painter->setPen(textColor);
        const QRect textRect(x, opt.rect.top(), qMax(0, opt.rect.right() - x - 2), opt.rect.height());
        const QString elided = opt.fontMetrics.elidedText(text, Qt::ElideRight, textRect.width());
        painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, elided);
        painter->restore();
    }
};

QString wildcardPattern(const QString &text)
{
    QString pattern = text.trimmed();
    if (pattern.isEmpty() || pattern == QLatin1String("*") || pattern == QLatin1String("*.*"))
        return QString();
    if (!pattern.contains(QLatin1Char('*')) && !pattern.contains(QLatin1Char('?')))
        pattern = QLatin1Char('*') + pattern + QLatin1Char('*');
    return pattern;
}

bool copyRecursively(const QString &source, const QString &target, QString *error)
{
    const QFileInfo sourceInfo(source);
    if (!sourceInfo.exists()) {
        if (error)
            *error = QStringLiteral("源文件不存在：%1").arg(QDir::toNativeSeparators(source));
        return false;
    }

    if (sourceInfo.isDir() && !sourceInfo.isSymbolicLink()) {
        if (!QDir().mkpath(target)) {
            if (error)
                *error = QStringLiteral("无法创建文件夹：%1").arg(QDir::toNativeSeparators(target));
            return false;
        }
        QDir dir(source);
        const QFileInfoList entries = dir.entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::DirsFirst);
        for (const QFileInfo &entry : entries) {
            if (!copyRecursively(entry.absoluteFilePath(),
                                 QDir(target).filePath(entry.fileName()), error))
                return false;
        }
        return true;
    }

    const QString parent = QFileInfo(target).absolutePath();
    if (!QDir().mkpath(parent)) {
        if (error)
            *error = QStringLiteral("无法创建文件夹：%1").arg(QDir::toNativeSeparators(parent));
        return false;
    }
    if (QFileInfo::exists(target) && !QFile::remove(target)) {
        if (error)
            *error = QStringLiteral("无法覆盖文件：%1").arg(QDir::toNativeSeparators(target));
        return false;
    }
    if (!QFile::copy(source, target)) {
        if (error)
            *error = QStringLiteral("复制失败：%1").arg(QDir::toNativeSeparators(source));
        return false;
    }
    return true;
}

QString displayFolderTitle(const QString &leftPath, const QString &rightPath)
{
    QString left = QFileInfo(leftPath).fileName();
    QString right = QFileInfo(rightPath).fileName();
    if (left.isEmpty())
        left = leftPath;
    if (right.isEmpty())
        right = rightPath;
    if (left.isEmpty() && right.isEmpty())
        return QStringLiteral("文件夹比较");
    if (left.isEmpty())
        return right;
    if (right.isEmpty())
        return left;
    if (left.compare(right, Qt::CaseInsensitive) == 0)
        return left;
    return QStringLiteral("%1 <-> %2").arg(left, right);
}

} // namespace

FolderComparePage::FolderComparePage(const QString &leftPath, const QString &rightPath,
                                     QWidget *parent)
    : ComparePage(parent)
    , m_leftPath(leftPath)
    , m_rightPath(rightPath)
{
    buildUi();
    setPaths(leftPath, rightPath);
}

void FolderComparePage::buildUi()
{
    setObjectName(QStringLiteral("folderComparePage"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    createToolbar();
    layout->addWidget(m_toolBar);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setHandleWidth(1);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->addWidget(createSidePanel(true));
    m_splitter->addWidget(createSidePanel(false));
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({600, 600});
    layout->addWidget(m_splitter, 1);

    m_leftPathBar->setPath(m_leftPath);
    m_rightPathBar->setPath(m_rightPath);
}

static QToolBar *createFolderToolBar(QWidget *parent)
{
    auto *toolbar = new QToolBar(parent);
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setIconSize(QSize(24, 24));
    toolbar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    toolbar->setFixedHeight(50);
    toolbar->setObjectName(QStringLiteral("folderToolBar"));
    QFont toolbarFont = toolbar->font();
    toolbarFont.setPointSizeF(8.0);
    toolbar->setFont(toolbarFont);
    toolbar->setStyleSheet(QStringLiteral(
        "QToolBar { spacing: 0px; padding: 2px 4px; }"
        "QToolButton { padding: 1px 4px; min-width: 24px; }"));
    return toolbar;
}

void FolderComparePage::createToolbar()
{
    m_toolBar = createFolderToolBar(this);

    auto makeAction = [this](IconKind icon, const QString &text, const QString &tip) {
        auto *action = new QAction(makeIcon(icon), text, this);
        action->setToolTip(tip.isEmpty() ? text : tip);
        m_toolBar->addAction(action);
        return action;
    };

    m_homeAction = makeAction(IconKind::Home, QStringLiteral("主页"),
                              QStringLiteral("返回会话主页"));
    connect(m_homeAction, &QAction::triggered, this, &ComparePage::homeRequested);
    m_toolBar->addSeparator();

    m_allAction = makeAction(IconKind::All, QStringLiteral("全部"), QStringLiteral("显示全部条目"));
    m_diffAction = makeAction(IconKind::Diff, QStringLiteral("差异"), QStringLiteral("仅显示有差异的条目"));
    m_sameAction = makeAction(IconKind::Same, QStringLiteral("相同"), QStringLiteral("仅显示相同的条目"));
    m_newerAction = makeAction(IconKind::Newer, QStringLiteral("较新"), QStringLiteral("左侧较新的文件"));
    m_olderAction = makeAction(IconKind::Older, QStringLiteral("较旧"), QStringLiteral("左侧较旧的文件"));
    m_filterAction = makeAction(IconKind::Filter, QStringLiteral("过滤"), QStringLiteral("应用名称过滤"));
    m_filterAction->setCheckable(true);
    m_displayAction = makeAction(IconKind::Select, QStringLiteral("显示"),
                                 QStringLiteral("按条目状态显示"));

    auto *statusGroup = new QActionGroup(this);
    statusGroup->setExclusive(true);
    for (QAction *action : {m_allAction, m_diffAction, m_sameAction, m_newerAction, m_olderAction}) {
        action->setCheckable(true);
        statusGroup->addAction(action);
    }
    m_allAction->setChecked(true);

    auto *displayMenu = new QMenu(this);
    auto *displayGroup = new QActionGroup(this);
    displayGroup->setExclusive(true);
    m_displayAllAction = displayMenu->addAction(QStringLiteral("全部"));
    m_displayDiffAction = displayMenu->addAction(QStringLiteral("仅差异"));
    m_displayLeftAction = displayMenu->addAction(QStringLiteral("仅左侧独有"));
    m_displayRightAction = displayMenu->addAction(QStringLiteral("仅右侧独有"));
    m_displaySameAction = displayMenu->addAction(QStringLiteral("相同"));
    for (QAction *action : {m_displayAllAction, m_displayDiffAction, m_displayLeftAction,
                            m_displayRightAction, m_displaySameAction}) {
        action->setCheckable(true);
        displayGroup->addAction(action);
    }
    m_displayAction->setMenu(displayMenu);
    connect(m_displayAllAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::All); });
    connect(m_displayDiffAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::Different); });
    connect(m_displayLeftAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::LeftOnly); });
    connect(m_displayRightAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::RightOnly); });
    connect(m_displaySameAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::Same); });

    connect(m_allAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::All); });
    connect(m_diffAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::Different); });
    connect(m_sameAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::Same); });
    connect(m_newerAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::Newer); });
    connect(m_olderAction, &QAction::triggered, this,
            [this]() { setStatusFilter(StatusFilter::Older); });
    connect(m_filterAction, &QAction::triggered, this, [this](bool checked) {
        m_filterPattern = m_filterEdit->currentText().trimmed();
        m_filterEnabled = checked;
        updateFilterState();
        rebuildModels();
    });

    m_toolBar->addSeparator();
    m_rulesAction = makeAction(IconKind::Rules, QStringLiteral("规则"), QStringLiteral("比较规则"));
    m_contentAction = makeAction(IconKind::Binary, QStringLiteral("内容"),
                                 QStringLiteral("内容比较方式"));
    m_copyAction = makeAction(IconKind::Copy, QStringLiteral("复制"), QStringLiteral("复制到另一侧"));
    m_deleteAction = makeAction(IconKind::Trash, QStringLiteral("删除"),
                                QStringLiteral("删除所选条目"));
    m_expandAction = makeAction(IconKind::Expand, QStringLiteral("展开"), QStringLiteral("展开全部"));
    m_collapseAction = makeAction(IconKind::Collapse, QStringLiteral("折叠"), QStringLiteral("折叠全部"));
    m_selectAction = makeAction(IconKind::Select, QStringLiteral("选择"), QStringLiteral("批量选择"));
    m_fileAction = makeAction(IconKind::File, QStringLiteral("文件"), QStringLiteral("文件操作"));
    m_refreshAction = makeAction(IconKind::Refresh, QStringLiteral("刷新"), QStringLiteral("重新比较"));
    m_refreshAction->setShortcut(QKeySequence::Refresh);
    m_deleteAction->setShortcut(QKeySequence::Delete);
    m_deleteAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_deleteAction);

    auto *contentMenu = new QMenu(this);
    auto *contentGroup = new QActionGroup(this);
    contentGroup->setExclusive(true);
    m_fastContentAction = contentMenu->addAction(QStringLiteral("快速比较（大小 + 时间戳）"));
    m_byteContentAction = contentMenu->addAction(QStringLiteral("逐字节比较内容"));
    for (QAction *action : {m_fastContentAction, m_byteContentAction}) {
        action->setCheckable(true);
        contentGroup->addAction(action);
    }
    connect(m_fastContentAction, &QAction::triggered, this, [this]() { setContentMode(false); });
    connect(m_byteContentAction, &QAction::triggered, this, [this]() { setContentMode(true); });
    m_contentAction->setMenu(contentMenu);

    connect(m_rulesAction, &QAction::triggered, this, &FolderComparePage::showRulesDialog);
    connect(m_copyAction, &QAction::triggered, this, &FolderComparePage::copySelectionToOtherSide);
    connect(m_deleteAction, &QAction::triggered, this, &FolderComparePage::deleteSelection);
    connect(m_expandAction, &QAction::triggered, this, &FolderComparePage::expandAllTrees);
    connect(m_collapseAction, &QAction::triggered, this, &FolderComparePage::collapseAllTrees);
    connect(m_refreshAction, &QAction::triggered, this, &FolderComparePage::refreshCompare);

    auto *selectMenu = new QMenu(this);
    selectMenu->addAction(QStringLiteral("全选"), this, [this]() {
        m_syncingSelection = true;
        m_leftTree->selectAll();
        m_rightTree->selectAll();
        m_syncingSelection = false;
    });
    selectMenu->addAction(QStringLiteral("全不选"), this, [this]() {
        m_syncingSelection = true;
        m_leftTree->clearSelection();
        m_rightTree->clearSelection();
        m_syncingSelection = false;
    });
    selectMenu->addSeparator();
    selectMenu->addAction(QStringLiteral("选择过滤结果"), this,
                          [this]() { selectFilteredResults(); });
    selectMenu->addSeparator();
    selectMenu->addAction(QStringLiteral("选择差异"), this,
                          [this]() { selectByStatus(EntryStatus::Different, true); });
    selectMenu->addAction(QStringLiteral("选择相同"), this,
                          [this]() { selectByStatus(EntryStatus::Same, false); });
    selectMenu->addAction(QStringLiteral("选择仅左侧"), this,
                          [this]() { selectByStatus(EntryStatus::LeftOnly, false); });
    selectMenu->addAction(QStringLiteral("选择仅右侧"), this,
                          [this]() { selectByStatus(EntryStatus::RightOnly, false); });
    m_selectAction->setMenu(selectMenu);

    auto *fileMenu = new QMenu(this);
    fileMenu->addAction(QStringLiteral("打开文件"), this,
                        [this]() { openSelectedEntry(false, false); });
    fileMenu->addAction(QStringLiteral("打开所在文件夹"), this,
                        [this]() { openSelectedEntry(true, false); });
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("删除所选…"), this, [this]() { deleteSelection(); });
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("属性"), this,
                        [this]() { openSelectedEntry(false, true); });
    m_fileAction->setMenu(fileMenu);

    auto *spacer = new QWidget(this);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_toolBar->addWidget(spacer);

    auto *filterLabel = new QLabel(QStringLiteral("过滤:"), this);
    filterLabel->setContentsMargins(4, 0, 2, 0);
    m_toolBar->addWidget(filterLabel);

    m_filterEdit = new QComboBox(this);
    m_filterEdit->setEditable(true);
    m_filterEdit->setInsertPolicy(QComboBox::NoInsert);
    m_filterEdit->setFixedWidth(160);
    m_filterEdit->addItems({QStringLiteral("*.*"), QStringLiteral("*.txt"), QStringLiteral("*.lua"),
                            QStringLiteral("*.cpp"), QStringLiteral("*.h")});
    m_filterEdit->setCurrentText(QStringLiteral("*.*"));
    m_filterEdit->lineEdit()->setToolTip(QStringLiteral("输入通配符过滤文件名，按回车应用"));
    m_toolBar->addWidget(m_filterEdit);

    auto *filterDropButton = new QToolButton(this);
    filterDropButton->setAutoRaise(true);
    filterDropButton->setIcon(makeIcon(IconKind::ArrowDown));
    filterDropButton->setIconSize(QSize(12, 12));
    filterDropButton->setFixedSize(15, 20);
    filterDropButton->setToolTip(QStringLiteral("最近使用的过滤条件"));
    connect(filterDropButton, &QToolButton::clicked, m_filterEdit, &QComboBox::showPopup);
    m_toolBar->addWidget(filterDropButton);

    m_applyFilterAction = new QAction(makeIcon(IconKind::Filter), QStringLiteral("过滤"), this);
    m_applyFilterAction->setCheckable(true);
    m_applyFilterAction->setToolTip(QStringLiteral("按名称过滤"));
    m_toolBar->addAction(m_applyFilterAction);

    m_clearFilterAction = new QAction(makeIcon(IconKind::FilterOff), QStringLiteral("不过滤"), this);
    m_clearFilterAction->setCheckable(true);
    m_clearFilterAction->setToolTip(QStringLiteral("显示全部名称"));
    m_toolBar->addAction(m_clearFilterAction);

    auto applyFilter = [this]() {
        m_filterPattern = m_filterEdit->currentText().trimmed();
        m_filterEnabled = true;
        updateFilterState();
        rebuildModels();
    };
    connect(m_filterEdit->lineEdit(), &QLineEdit::returnPressed, this, applyFilter);
    connect(m_filterEdit, QOverload<int>::of(&QComboBox::activated), this,
            [applyFilter](int) { applyFilter(); });

    connect(m_applyFilterAction, &QAction::triggered, this, applyFilter);
    connect(m_clearFilterAction, &QAction::triggered, this, [this]() {
        m_filterEnabled = false;
        updateFilterState();
        rebuildModels();
    });

    auto enableInstantPopup = [this](QAction *action) {
        if (auto *button = qobject_cast<QToolButton *>(m_toolBar->widgetForAction(action)))
            button->setPopupMode(QToolButton::InstantPopup);
    };
    enableInstantPopup(m_selectAction);
    enableInstantPopup(m_fileAction);
    enableInstantPopup(m_contentAction);
    enableInstantPopup(m_displayAction);

    updateFilterState();
    updateContentActions();
}

QWidget *FolderComparePage::createSidePanel(bool leftSide)
{
    auto *panel = new QWidget(this);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *pathRow = new QWidget(panel);
    pathRow->setObjectName(QStringLiteral("pathRow"));
    pathRow->setAttribute(Qt::WA_StyledBackground, true);
    pathRow->setStyleSheet(QStringLiteral(
        "QWidget#pathRow { background: #f0f0f0; border-bottom: 1px solid #808080; }"));
    pathRow->setFixedHeight(26);
    auto *pathLayout = new QHBoxLayout(pathRow);
    pathLayout->setContentsMargins(2, 1, 2, 2);
    pathLayout->setSpacing(1);

    auto *pathBar = new PathBar(PathBar::Mode::Folder, pathRow);
    pathLayout->addWidget(pathBar, 1);

    if (leftSide)
        m_leftPathBar = pathBar;
    else
        m_rightPathBar = pathBar;

    connect(pathBar, &PathBar::pathActivated, this, [this, leftSide](const QString &path) {
        navigateSide(leftSide, path);
    });
    connect(pathBar, &PathBar::browseRequested, this, [this, leftSide]() {
        if (leftSide)
            browseLeft();
        else
            browseRight();
    });
    connect(pathBar, &PathBar::upRequested, this, [this, leftSide]() {
        const QString path = leftSide ? m_leftPath : m_rightPath;
        if (path.isEmpty()) {
            if (leftSide)
                browseLeft();
            else
                browseRight();
            return;
        }
        QDir dir(path);
        if (dir.cdUp())
            navigateSide(leftSide, dir.absolutePath());
    });
    connect(pathBar, &PathBar::refreshRequested, this, &FolderComparePage::refreshCompare);

    layout->addWidget(pathRow);

    QTreeView *tree = createTreeView(leftSide);
    layout->addWidget(tree, 1);

    auto *statusRow = new QWidget(panel);
    statusRow->setObjectName(QStringLiteral("folderStatusRow"));
    statusRow->setAttribute(Qt::WA_StyledBackground, true);
    statusRow->setStyleSheet(QStringLiteral(
        "QWidget#folderStatusRow { background: #f0f0f0; border-top: 1px solid #d7d7d7; }"
        "QLabel { color: #333; }"));
    statusRow->setFixedHeight(22);
    auto *statusLayout = new QHBoxLayout(statusRow);
    statusLayout->setContentsMargins(6, 0, 6, 0);
    statusLayout->setSpacing(4);

    auto *countLabel = new QLabel(statusRow);
    auto *diskLabel = new QLabel(statusRow);
    QFont statusFont = countLabel->font();
    statusFont.setPointSizeF(9.0);
    countLabel->setFont(statusFont);
    diskLabel->setFont(statusFont);
    diskLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    statusLayout->addWidget(countLabel, 0);
    statusLayout->addStretch(1);
    statusLayout->addWidget(diskLabel, 0);

    if (leftSide) {
        m_leftCountLabel = countLabel;
        m_leftDiskLabel = diskLabel;
    } else {
        m_rightCountLabel = countLabel;
        m_rightDiskLabel = diskLabel;
    }

    layout->addWidget(statusRow);
    return panel;
}

QTreeView *FolderComparePage::createTreeView(bool leftSide)
{
    auto *tree = new QTreeView(this);
    tree->setObjectName(leftSide ? QStringLiteral("leftFolderTree")
                                 : QStringLiteral("rightFolderTree"));
    tree->setUniformRowHeights(true);
    tree->setAlternatingRowColors(true);
    tree->setRootIsDecorated(true);
    tree->setIndentation(14);
    tree->setAllColumnsShowFocus(true);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->setExpandsOnDoubleClick(true);
    tree->setIconSize(QSize(16, 16));
    tree->setFrameShape(QFrame::NoFrame);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);

    QFont treeFont = tree->font();
    treeFont.setPointSizeF(8.8);
    tree->setFont(treeFont);

    if (leftSide) {
        m_leftModel = new QStandardItemModel(this);
        m_leftModel->setColumnCount(3);
        tree->setModel(m_leftModel);
        m_leftTree = tree;
        tree->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    } else {
        m_rightModel = new QStandardItemModel(this);
        m_rightModel->setColumnCount(3);
        tree->setModel(m_rightModel);
        m_rightTree = tree;
        tree->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    }

    QHeaderView *header = tree->header();
    header->setStretchLastSection(false);
    header->setSectionsClickable(true);
    header->setSortIndicatorShown(true);
    header->setSortIndicator(m_sortColumn, m_sortOrder);
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    header->setSectionResizeMode(1, QHeaderView::Fixed);
    header->resizeSection(1, 78);
    header->setSectionResizeMode(2, QHeaderView::Fixed);
    header->resizeSection(2, 132);
    header->setFixedHeight(26);

    tree->setItemDelegateForColumn(0, new FolderNameDelegate(tree));

    connect(tree, &QTreeView::expanded, this, [this](const QModelIndex &index) {
        syncExpansion(index, true);
    });
    connect(tree, &QTreeView::collapsed, this, [this](const QModelIndex &index) {
        syncExpansion(index, false);
    });
    connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this, leftSide](const QModelIndex &current, const QModelIndex &) {
                // 同步到另一侧时不要反过来改写活动侧，否则操作会作用到错误的一侧。
                if (m_syncingSelection)
                    return;
                setActiveSide(leftSide);
                syncCurrentRow(current, leftSide);
            });
    connect(tree, &QTreeView::clicked, this, [this, leftSide](const QModelIndex &) {
        setActiveSide(leftSide);
    });
    connect(tree->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this, leftSide](int value) { syncScroll(value, leftSide); });
    connect(header, &QHeaderView::sectionClicked, this,
            [this](int column) { sortByColumn(column); });
    connect(tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        const FolderNode *node = nodeForIndex(index);
        if (!node)
            return;
        const bool leftFile = node->left.exists && !node->left.isDir;
        const bool rightFile = node->right.exists && !node->right.isDir;
        if (!leftFile && !rightFile)
            return;
        if (!leftFile || !rightFile) {
            QMessageBox::information(
                this, QStringLiteral("文本比较"),
                QStringLiteral("%1没有对应的文件，仅打开存在的一侧。")
                    .arg(leftFile ? QStringLiteral("右侧") : QStringLiteral("左侧")));
        }
        emit textCompareRequested(leftFile ? node->left.path : QString(),
                                  rightFile ? node->right.path : QString());
    });

    connect(tree, &QTreeView::customContextMenuRequested, this, [this, tree, leftSide](const QPoint &pos) {
        const QModelIndex index = tree->indexAt(pos);
        if (index.isValid()) {
            tree->setCurrentIndex(index);
            setActiveSide(leftSide);
        }

        QStringList paths = selectedPaths(m_leftTree);
        for (const QString &path : selectedPaths(m_rightTree)) {
            if (!paths.contains(path))
                paths.append(path);
        }
        bool hasLeft = false;
        bool hasRight = false;
        bool hasFile = false;
        for (const QString &path : paths) {
            const FolderNode *node = m_nodeByPath.value(path);
            if (!node)
                continue;
            if (node->left.exists) {
                hasLeft = true;
                hasFile = hasFile || !node->left.isDir;
            }
            if (node->right.exists) {
                hasRight = true;
                hasFile = hasFile || !node->right.isDir;
            }
        }

        QMenu menu(this);
        QAction *compareAction = menu.addAction(QStringLiteral("比较"));
        compareAction->setEnabled(hasFile);
        connect(compareAction, &QAction::triggered, this,
                &FolderComparePage::openTextCompareForSelection);

        QAction *copyLeftAction = menu.addAction(QStringLiteral("复制到左侧"));
        copyLeftAction->setEnabled(hasRight && !m_leftPath.isEmpty());
        connect(copyLeftAction, &QAction::triggered, this,
                [this]() { copySelectionToSide(true); });

        QAction *copyRightAction = menu.addAction(QStringLiteral("复制到右侧"));
        copyRightAction->setEnabled(hasLeft && !m_rightPath.isEmpty());
        connect(copyRightAction, &QAction::triggered, this,
                [this]() { copySelectionToSide(false); });

        menu.addSeparator();
        QAction *deleteAction = menu.addAction(QStringLiteral("删除…"));
        deleteAction->setEnabled(m_leftActive ? hasLeft : hasRight);
        connect(deleteAction, &QAction::triggered, this, [this]() { deleteSelection(); });

        QAction *revealAction = menu.addAction(QStringLiteral("在资源管理器中打开"));
        revealAction->setEnabled(m_leftActive ? hasLeft : hasRight);
        connect(revealAction, &QAction::triggered, this,
                [this]() { openSelectedEntry(true, false); });

        menu.addSeparator();
        menu.addAction(QStringLiteral("刷新"), this, [this]() { refreshCompare(); });
        menu.exec(tree->viewport()->mapToGlobal(pos));
    });

    return tree;
}

void FolderComparePage::setPaths(const QString &left, const QString &right)
{
    m_leftPath = QDir::fromNativeSeparators(left.trimmed());
    m_rightPath = QDir::fromNativeSeparators(right.trimmed());
    if (m_leftPathBar)
        m_leftPathBar->setPath(m_leftPath);
    if (m_rightPathBar)
        m_rightPathBar->setPath(m_rightPath);

    m_expandedPaths.clear();
    m_initialExpansionDone = false;
    runCompare(true);
}

QString FolderComparePage::sessionTitle() const
{
    return displayFolderTitle(m_leftPath, m_rightPath);
}

void FolderComparePage::runCompare(bool initialLoad)
{
    QString error;
    m_engine.setOptions(m_options);
    m_lastCompareOk = m_engine.compare(m_leftPath, m_rightPath, &error);

    if (!m_lastCompareOk && !initialLoad && !error.isEmpty())
        QMessageBox::warning(this, QStringLiteral("文件夹比较"), error);

    rebuildModels();
    updateStatusBars();

    if (m_leftCountLabel && !error.isEmpty()) {
        m_leftCountLabel->setToolTip(error);
        m_rightCountLabel->setToolTip(error);
    }

    emit pathsChanged(m_leftPath, m_rightPath);
}

void FolderComparePage::rebuildModels()
{
    if (!m_leftModel || !m_rightModel)
        return;

    // 过滤条件变化或刷新后，尽量保留原有选中项。
    const QStringList previousLeftSelection = selectedPaths(m_leftTree);
    const QStringList previousRightSelection = selectedPaths(m_rightTree);

    m_rebuilding = true;
    m_syncingSelection = true;

    m_leftModel->clear();
    m_rightModel->clear();
    m_leftModel->setColumnCount(3);
    m_rightModel->setColumnCount(3);
    const QStringList headers = {QStringLiteral("名称(N)"), QStringLiteral("大小(Z)"),
                                 QStringLiteral("已修改(M)")};
    m_leftModel->setHorizontalHeaderLabels(headers);
    m_rightModel->setHorizontalHeaderLabels(headers);

    if (m_leftTree && m_rightTree) {
        m_leftTree->header()->setSortIndicator(m_sortColumn, m_sortOrder);
        m_rightTree->header()->setSortIndicator(m_sortColumn, m_sortOrder);
    }

    const int rightAlign = int(Qt::AlignRight | Qt::AlignVCenter);
    m_leftModel->setHeaderData(1, Qt::Horizontal, rightAlign, Qt::TextAlignmentRole);
    m_leftModel->setHeaderData(2, Qt::Horizontal, rightAlign, Qt::TextAlignmentRole);
    m_rightModel->setHeaderData(1, Qt::Horizontal, rightAlign, Qt::TextAlignmentRole);
    m_rightModel->setHeaderData(2, Qt::Horizontal, rightAlign, Qt::TextAlignmentRole);

    m_leftIndexByPath.clear();
    m_rightIndexByPath.clear();
    m_nodeByPath.clear();

    QHash<const FolderNode *, bool> visibilityCache;
    std::function<bool(const FolderNode *)> visible = [&](const FolderNode *node) {
        auto cached = visibilityCache.constFind(node);
        if (cached != visibilityCache.constEnd())
            return cached.value();

        bool selfVisible = true;
        const QString pattern = m_filterEnabled ? m_filterPattern : QString();
        if (!pattern.trimmed().isEmpty() && pattern != QLatin1String("*")
            && pattern != QLatin1String("*.*")) {
            selfVisible = nameMatchesFilter(node->name);
        }
        if (selfVisible && m_statusFilter != StatusFilter::All)
            selfVisible = nodeMatchesStatus(node);

        bool result = selfVisible;
        if (!result) {
            for (const auto &child : node->children) {
                if (visible(child.get())) {
                    result = true;
                    break;
                }
            }
        }
        visibilityCache.insert(node, result);
        return result;
    };

    const FolderNode *root = m_engine.root();
    if (root) {
        QStandardItem *leftRoot = m_leftModel->invisibleRootItem();
        QStandardItem *rightRoot = m_rightModel->invisibleRootItem();
        QVector<const FolderNode *> topChildren;
        for (const auto &child : root->children) {
            if (visible(child.get()))
                topChildren.append(child.get());
        }
        std::stable_sort(topChildren.begin(), topChildren.end(),
                         [this](const FolderNode *a, const FolderNode *b) {
                             return nodeLess(a, b);
                         });
        for (const FolderNode *child : topChildren)
            populateSide(leftRoot, rightRoot, child, visible);
    }

    QHeaderView *leftHeader = m_leftTree->header();
    QHeaderView *rightHeader = m_rightTree->header();
    for (QHeaderView *header : {leftHeader, rightHeader}) {
        header->setStretchLastSection(false);
        header->setSectionResizeMode(0, QHeaderView::Stretch);
        header->setSectionResizeMode(1, QHeaderView::Fixed);
        header->resizeSection(1, 78);
        header->setSectionResizeMode(2, QHeaderView::Fixed);
        header->resizeSection(2, 132);
    }

    if (!m_initialExpansionDone) {
        if (root) {
            for (const auto &child : root->children) {
                const bool isDir = (child->left.exists && child->left.isDir)
                    || (!child->left.exists && child->right.exists && child->right.isDir);
                if (isDir && !child->children.empty()) {
                    const QString path = relativePathForNode(child.get());
                    if (!path.isEmpty())
                        m_expandedPaths.insert(path);
                }
            }
        }
        m_initialExpansionDone = true;
    }

    if (filterNarrows()) {
        for (auto it = m_nodeByPath.constBegin(); it != m_nodeByPath.constEnd(); ++it) {
            if (!it.value()->children.empty())
                m_expandedPaths.insert(it.key());
        }
    }

    applyExpansion();

    m_syncingSelection = false;
    restoreSelection(previousLeftSelection, previousRightSelection);
    m_rebuilding = false;
    emit stateChanged();
}

QList<QStandardItem *> FolderComparePage::makeRow(const FolderNode *node, bool leftSide) const
{
    const FolderEntry &entry = leftSide ? node->left : node->right;
    const bool exists = entry.exists;
    const QColor statusColor = exists ? entryStatusColor(node->status) : QColor();
    const QColor textColor = exists ? entryStatusTextColor(node->status) : QColor();

    QList<QStandardItem *> row;
    row.reserve(3);

    auto *nameItem = new QStandardItem();
    auto *sizeItem = new QStandardItem();
    auto *dateItem = new QStandardItem();

    for (QStandardItem *item : {nameItem, sizeItem, dateItem}) {
        item->setEditable(false);
        item->setData(QVariant::fromValue<quintptr>(reinterpret_cast<quintptr>(node)), kNodeRole);
        item->setData(exists, kExistsRole);
        item->setData(entry.isDir, kIsDirRole);
    }

    nameItem->setData(node->status == EntryStatus::Same ? QColor() : statusColor, kStatusColorRole);

    if (exists) {
        nameItem->setText(node->name);
        const bool orphan = node->status == EntryStatus::LeftOnly
                            || node->status == EntryStatus::RightOnly;
        nameItem->setIcon(makeIcon(entry.isDir ? (orphan ? IconKind::FolderOrphan
                                                         : IconKind::Folder)
                                               : IconKind::File));
        nameItem->setForeground(textColor);
        nameItem->setToolTip(QDir::toNativeSeparators(entry.path));

        if (!entry.isDir) {
            sizeItem->setText(formatBytesExact(entry.size));
            sizeItem->setForeground(textColor);
        }
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

        dateItem->setText(formatDateTime(entry.modified));
        dateItem->setForeground(textColor);
        dateItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        dateItem->setToolTip(entry.modified.isValid()
                                 ? entry.modified.toString(Qt::ISODate)
                                 : QString());
    } else {
        nameItem->setData(QVariant(), Qt::ForegroundRole);
        nameItem->setToolTip(QStringLiteral("（此侧没有该条目）"));
    }

    row << nameItem << sizeItem << dateItem;
    return row;
}

void FolderComparePage::populateSide(QStandardItem *parentLeft, QStandardItem *parentRight,
                                     const FolderNode *node,
                                     const std::function<bool(const FolderNode *)> &visible)
{
    if (!visible(node))
        return;

    const QList<QStandardItem *> leftRow = makeRow(node, true);
    const QList<QStandardItem *> rightRow = makeRow(node, false);
    parentLeft->appendRow(leftRow);
    parentRight->appendRow(rightRow);

    const QString path = relativePathForNode(node);
    if (!path.isEmpty()) {
        m_leftIndexByPath.insert(path, leftRow.at(0)->index());
        m_rightIndexByPath.insert(path, rightRow.at(0)->index());
        m_nodeByPath.insert(path, node);
        for (QStandardItem *item : leftRow)
            item->setData(path, kPathRole);
        for (QStandardItem *item : rightRow)
            item->setData(path, kPathRole);
    }

    QVector<const FolderNode *> visibleChildren;
    for (const auto &child : node->children) {
        if (visible(child.get()))
            visibleChildren.append(child.get());
    }
    std::stable_sort(visibleChildren.begin(), visibleChildren.end(),
                     [this](const FolderNode *a, const FolderNode *b) { return nodeLess(a, b); });
    for (const FolderNode *child : visibleChildren)
        populateSide(leftRow.at(0), rightRow.at(0), child, visible);
}

bool FolderComparePage::nodeLess(const FolderNode *a, const FolderNode *b) const
{
    const auto entryFor = [](const FolderNode *node) -> const FolderEntry & {
        if (node->left.exists)
            return node->left;
        return node->right;
    };

    const FolderEntry &aEntry = entryFor(a);
    const FolderEntry &bEntry = entryFor(b);
    if (aEntry.isDir != bEntry.isDir)
        return aEntry.isDir;

    int compare = 0;
    if (aEntry.isDir) {
        compare = QString::compare(a->name, b->name, Qt::CaseInsensitive);
    } else if (m_sortColumn == 1) {
        if (aEntry.size != bEntry.size)
            compare = aEntry.size < bEntry.size ? -1 : 1;
    } else if (m_sortColumn == 2) {
        if (aEntry.modified != bEntry.modified)
            compare = aEntry.modified < bEntry.modified ? -1 : 1;
    } else {
        compare = QString::compare(a->name, b->name, Qt::CaseInsensitive);
        if (compare == 0)
            compare = QString::compare(a->name, b->name, Qt::CaseSensitive);
    }

    if (m_sortOrder == Qt::DescendingOrder)
        compare = -compare;

    // 同名列/同大小同时间时按相对路径兜底，保证排序结果确定。
    if (compare == 0) {
        compare = QString::compare(relativePathForNode(a), relativePathForNode(b),
                                   Qt::CaseSensitive);
    }
    return compare < 0;
}

void FolderComparePage::sortByColumn(int column)
{
    if (column < 0 || column > 2)
        return;

    if (m_sortColumn == column) {
        m_sortOrder = m_sortOrder == Qt::AscendingOrder ? Qt::DescendingOrder
                                                        : Qt::AscendingOrder;
    } else {
        m_sortColumn = column;
        m_sortOrder = Qt::AscendingOrder;
    }
    rebuildModels();
    emit stateChanged();
}

void FolderComparePage::syncExpansion(const QModelIndex &sourceIndex, bool expanded)
{
    if (m_rebuilding || m_syncingExpansion || !sourceIndex.isValid())
        return;

    const FolderNode *node = nodeForIndex(sourceIndex);
    if (!node)
        return;
    const QString path = relativePathForNode(node);
    if (path.isEmpty())
        return;

    if (expanded)
        m_expandedPaths.insert(path);
    else
        m_expandedPaths.remove(path);
    emit stateChanged();

    const bool fromLeft = sourceIndex.model() == m_leftModel;
    const QModelIndex otherIndex = indexByPath(path, !fromLeft);
    if (!otherIndex.isValid())
        return;

    QTreeView *otherTree = fromLeft ? m_rightTree : m_leftTree;
    m_syncingExpansion = true;
    otherTree->setExpanded(otherIndex, expanded);
    m_syncingExpansion = false;
}

void FolderComparePage::syncCurrentRow(const QModelIndex &sourceIndex, bool leftSide)
{
    if (!sourceIndex.isValid())
        return;
    const FolderNode *node = nodeForIndex(sourceIndex);
    if (!node)
        return;
    const QString path = relativePathForNode(node);
    const QModelIndex otherIndex = indexByPath(path, !leftSide);
    if (!otherIndex.isValid())
        return;

    QTreeView *otherTree = leftSide ? m_rightTree : m_leftTree;
    m_syncingSelection = true;
    otherTree->setCurrentIndex(otherIndex);
    otherTree->scrollTo(otherIndex, QAbstractItemView::EnsureVisible);
    m_syncingSelection = false;
}

void FolderComparePage::syncScroll(int value, bool fromLeft)
{
    if (m_syncingScroll)
        return;
    m_syncingScroll = true;
    QTreeView *other = fromLeft ? m_rightTree : m_leftTree;
    if (other)
        other->verticalScrollBar()->setValue(value);
    m_syncingScroll = false;
    emit stateChanged();
}

void FolderComparePage::applyExpansion()
{
    if (!m_leftTree || !m_rightTree)
        return;

    m_syncingExpansion = true;
    for (const QString &path : m_expandedPaths) {
        const QModelIndex leftIndex = m_leftIndexByPath.value(path);
        if (leftIndex.isValid())
            m_leftTree->setExpanded(leftIndex, true);
        const QModelIndex rightIndex = m_rightIndexByPath.value(path);
        if (rightIndex.isValid())
            m_rightTree->setExpanded(rightIndex, true);
    }
    m_syncingExpansion = false;
}

void FolderComparePage::expandAllTrees()
{
    m_syncingExpansion = true;
    m_leftTree->expandAll();
    m_rightTree->expandAll();
    m_syncingExpansion = false;

    m_expandedPaths.clear();
    for (auto it = m_nodeByPath.constBegin(); it != m_nodeByPath.constEnd(); ++it) {
        if (!it.value()->children.empty())
            m_expandedPaths.insert(it.key());
    }
    emit stateChanged();
}

void FolderComparePage::collapseAllTrees()
{
    m_syncingExpansion = true;
    m_leftTree->collapseAll();
    m_rightTree->collapseAll();
    m_syncingExpansion = false;
    m_expandedPaths.clear();
    emit stateChanged();
}

void FolderComparePage::navigateSide(bool leftSide, const QString &path)
{
    const QString clean = QDir::fromNativeSeparators(path.trimmed());
    if (clean.isEmpty())
        return;
    if (leftSide)
        m_leftPath = clean;
    else
        m_rightPath = clean;

    if (leftSide)
        m_leftPathBar->setPath(clean);
    else
        m_rightPathBar->setPath(clean);

    m_expandedPaths.clear();
    m_initialExpansionDone = false;
    runCompare(false);
}

void FolderComparePage::updateStatusBars()
{
    auto updateSide = [](const QString &path, int count, qint64 size, const QString &error,
                         QLabel *countLabel, QLabel *diskLabel) {
        if (!countLabel || !diskLabel)
            return;

        if (!error.isEmpty()) {
            countLabel->setText(error);
            countLabel->setStyleSheet(QStringLiteral("color: #b00020;"));
        } else if (path.isEmpty()) {
            countLabel->setText(QStringLiteral("未选择文件夹"));
            countLabel->setStyleSheet(QStringLiteral("color: #555;"));
        } else {
            countLabel->setText(QStringLiteral("%1 个文件, %2").arg(count).arg(formatBytesShort(size)));
            countLabel->setStyleSheet(QStringLiteral("color: #333;"));
        }

        if (path.isEmpty()) {
            diskLabel->setText(QStringLiteral("—"));
            return;
        }

        const QStorageInfo storage(path);
        if (!storage.isValid() || !storage.isReady() || storage.bytesAvailable() < 0) {
            diskLabel->setText(QStringLiteral("—"));
            return;
        }
        diskLabel->setText(QStringLiteral("%1 可用, 在 %2上")
                               .arg(formatBytesShort(storage.bytesAvailable()),
                                    QDir::toNativeSeparators(storage.rootPath())));
    };

    updateSide(m_leftPath, m_engine.leftFileCount(), m_engine.leftTotalSize(),
               m_engine.leftError(), m_leftCountLabel, m_leftDiskLabel);
    updateSide(m_rightPath, m_engine.rightFileCount(), m_engine.rightTotalSize(),
               m_engine.rightError(), m_rightCountLabel, m_rightDiskLabel);

    if (m_engine.truncated() && m_leftCountLabel && m_rightCountLabel) {
        const QString tip = QStringLiteral("目录项超过 %1 个，仅加载了前面的部分。")
                                .arg(m_options.maxNodes);
        m_leftCountLabel->setToolTip(tip);
        m_rightCountLabel->setToolTip(tip);
    }

    emit stateChanged();
}

void FolderComparePage::updateFilterState()
{
    if (m_filterAction)
        m_filterAction->setChecked(m_filterEnabled);
    if (m_applyFilterAction)
        m_applyFilterAction->setChecked(m_filterEnabled);
    if (m_clearFilterAction)
        m_clearFilterAction->setChecked(!m_filterEnabled);
}

void FolderComparePage::updateStatusActions()
{
    if (!m_allAction)
        return;
    const QSignalBlocker blockerAll(m_allAction);
    const QSignalBlocker blockerDiff(m_diffAction);
    const QSignalBlocker blockerSame(m_sameAction);
    const QSignalBlocker blockerNewer(m_newerAction);
    const QSignalBlocker blockerOlder(m_olderAction);

    m_allAction->setChecked(m_statusFilter == StatusFilter::All);
    m_diffAction->setChecked(m_statusFilter == StatusFilter::Different);
    m_sameAction->setChecked(m_statusFilter == StatusFilter::Same);
    m_newerAction->setChecked(m_statusFilter == StatusFilter::Newer);
    m_olderAction->setChecked(m_statusFilter == StatusFilter::Older);

    updateDisplayActions();
}

void FolderComparePage::updateDisplayActions()
{
    if (!m_displayAllAction)
        return;
    const QSignalBlocker blockerAll(m_displayAllAction);
    const QSignalBlocker blockerDiff(m_displayDiffAction);
    const QSignalBlocker blockerLeft(m_displayLeftAction);
    const QSignalBlocker blockerRight(m_displayRightAction);
    const QSignalBlocker blockerSame(m_displaySameAction);

    m_displayAllAction->setChecked(m_statusFilter == StatusFilter::All);
    m_displayDiffAction->setChecked(m_statusFilter == StatusFilter::Different);
    m_displayLeftAction->setChecked(m_statusFilter == StatusFilter::LeftOnly);
    m_displayRightAction->setChecked(m_statusFilter == StatusFilter::RightOnly);
    m_displaySameAction->setChecked(m_statusFilter == StatusFilter::Same);
}

void FolderComparePage::setStatusFilter(StatusFilter filter)
{
    if (m_statusFilter == filter)
        return;
    m_statusFilter = filter;
    updateStatusActions();
    rebuildModels();
    emit stateChanged();
}

void FolderComparePage::updateContentActions()
{
    if (m_fastContentAction)
        m_fastContentAction->setChecked(!m_options.compareContents);
    if (m_byteContentAction)
        m_byteContentAction->setChecked(m_options.compareContents);
    if (m_contentAction) {
        m_contentAction->setToolTip(m_options.compareContents
                                        ? QStringLiteral("当前：逐字节比较内容")
                                        : QStringLiteral("当前：按大小与时间戳快速比较"));
    }
}

void FolderComparePage::setContentMode(bool compareContents)
{
    if (m_options.compareContents == compareContents) {
        updateContentActions();
        return;
    }
    m_options.compareContents = compareContents;
    updateContentActions();
    runCompare(false);
}

QStringList FolderComparePage::selectedPaths(QTreeView *tree) const
{
    QStringList paths;
    if (!tree || !tree->selectionModel())
        return paths;

    const QModelIndexList rows = tree->selectionModel()->selectedRows(0);
    for (const QModelIndex &index : rows) {
        QString path = index.data(kPathRole).toString();
        if (path.isEmpty()) {
            const FolderNode *node = nodeForIndex(index);
            path = relativePathForNode(node);
        }
        if (!path.isEmpty() && !paths.contains(path))
            paths.append(path);
    }
    return paths;
}

void FolderComparePage::restoreSelection(const QStringList &leftPaths,
                                         const QStringList &rightPaths)
{
    auto applySide = [this](QTreeView *tree, const QHash<QString, QModelIndex> &indexByPath,
                            const QStringList &paths) {
        if (!tree || paths.isEmpty())
            return;
        QItemSelection selection;
        QModelIndex first;
        for (const QString &path : paths) {
            const QModelIndex index = indexByPath.value(path);
            if (!index.isValid())
                continue;
            selection.select(index, index.sibling(index.row(), 2));
            if (!first.isValid())
                first = index;
        }
        if (selection.isEmpty())
            return;

        m_syncingSelection = true;
        tree->selectionModel()->select(selection,
                                       QItemSelectionModel::ClearAndSelect
                                           | QItemSelectionModel::Rows);
        if (first.isValid())
            tree->selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
        m_syncingSelection = false;
    };

    applySide(m_leftTree, m_leftIndexByPath, leftPaths);
    applySide(m_rightTree, m_rightIndexByPath, rightPaths);
}

void FolderComparePage::selectFilteredResults()
{
    if (!m_leftTree || !m_rightTree)
        return;

    QItemSelection leftSelection;
    QItemSelection rightSelection;
    QModelIndex firstLeft;

    for (auto it = m_leftIndexByPath.constBegin(); it != m_leftIndexByPath.constEnd(); ++it) {
        const QModelIndex leftIndex = it.value();
        if (!leftIndex.isValid())
            continue;
        leftSelection.select(leftIndex, leftIndex.sibling(leftIndex.row(), 2));
        if (!firstLeft.isValid())
            firstLeft = leftIndex;

        const QModelIndex rightIndex = m_rightIndexByPath.value(it.key());
        if (rightIndex.isValid())
            rightSelection.select(rightIndex, rightIndex.sibling(rightIndex.row(), 2));
    }

    m_syncingSelection = true;
    m_leftTree->selectionModel()->select(
        leftSelection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_rightTree->selectionModel()->select(
        rightSelection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    if (firstLeft.isValid())
        m_leftTree->selectionModel()->setCurrentIndex(firstLeft,
                                                      QItemSelectionModel::NoUpdate);
    m_syncingSelection = false;
}

bool FolderComparePage::filterNarrows() const
{
    if (m_statusFilter != StatusFilter::All)
        return true;
    return m_filterEnabled && !wildcardPattern(m_filterPattern).isEmpty();
}

bool FolderComparePage::nameMatchesFilter(const QString &name) const
{
    const QString pattern = wildcardPattern(m_filterPattern);
    if (pattern.isEmpty())
        return true;
    QRegularExpression expression(QRegularExpression::wildcardToRegularExpression(pattern),
                                  QRegularExpression::CaseInsensitiveOption);
    return expression.match(name).hasMatch();
}

bool FolderComparePage::nodeMatchesStatus(const FolderNode *node) const
{
    switch (m_statusFilter) {
    case StatusFilter::All:
        return true;
    case StatusFilter::Different:
        return node->status != EntryStatus::Same;
    case StatusFilter::LeftOnly:
        return node->status == EntryStatus::LeftOnly;
    case StatusFilter::RightOnly:
        return node->status == EntryStatus::RightOnly;
    case StatusFilter::Same:
        return node->status == EntryStatus::Same;
    case StatusFilter::Newer:
    case StatusFilter::Older: {
        if (!node->left.exists || !node->right.exists || node->left.isDir || node->right.isDir)
            return false;
        const qint64 delta = node->left.modified.secsTo(node->right.modified);
        const qint64 tolerance = m_options.timestampToleranceSeconds;
        if (m_statusFilter == StatusFilter::Newer)
            return delta < -tolerance;
        return delta > tolerance;
    }
    }
    return true;
}

const FolderNode *FolderComparePage::nodeForIndex(const QModelIndex &index) const
{
    if (!index.isValid())
        return nullptr;
    const quintptr pointer = index.data(kNodeRole).value<quintptr>();
    return reinterpret_cast<const FolderNode *>(pointer);
}

QString FolderComparePage::relativePathForNode(const FolderNode *node) const
{
    QStringList parts;
    const FolderNode *current = node;
    while (current && current->parent) {
        parts.prepend(current->name);
        current = current->parent;
    }
    return parts.join(QLatin1Char('/'));
}

QModelIndex FolderComparePage::indexByPath(const QString &path, bool leftSide) const
{
    return leftSide ? m_leftIndexByPath.value(path) : m_rightIndexByPath.value(path);
}

void FolderComparePage::setActiveSide(bool leftSide)
{
    m_leftActive = leftSide;
}

void FolderComparePage::browseLeft()
{
    const QString start = m_leftPath;
    const QString path = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择左侧文件夹"), start);
    if (!path.isEmpty())
        navigateSide(true, path);
}

void FolderComparePage::browseRight()
{
    const QString start = m_rightPath;
    const QString path = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择右侧文件夹"), start);
    if (!path.isEmpty())
        navigateSide(false, path);
}

void FolderComparePage::swapSides()
{
    const QString left = m_leftPath;
    const QString right = m_rightPath;
    m_leftPath = right;
    m_rightPath = left;
    m_leftPathBar->setPath(m_leftPath);
    m_rightPathBar->setPath(m_rightPath);
    m_expandedPaths.clear();
    m_initialExpansionDone = false;
    runCompare(true);
}

void FolderComparePage::refreshCompare()
{
    runCompare(false);
}

void FolderComparePage::copySelection()
{
    copySelectionToOtherSide();
}

QJsonObject FolderComparePage::sessionOptions() const
{
    QJsonObject options;
    options.insert(QStringLiteral("compareTimestamps"), m_options.compareTimestamps);
    options.insert(QStringLiteral("timestampToleranceSeconds"), m_options.timestampToleranceSeconds);
    options.insert(QStringLiteral("includeHidden"), m_options.includeHidden);
    options.insert(QStringLiteral("compareContents"), m_options.compareContents);

    QString statusKey = QStringLiteral("all");
    switch (m_statusFilter) {
    case StatusFilter::Different:
        statusKey = QStringLiteral("different");
        break;
    case StatusFilter::LeftOnly:
        statusKey = QStringLiteral("left");
        break;
    case StatusFilter::RightOnly:
        statusKey = QStringLiteral("right");
        break;
    case StatusFilter::Same:
        statusKey = QStringLiteral("same");
        break;
    case StatusFilter::Newer:
        statusKey = QStringLiteral("newer");
        break;
    case StatusFilter::Older:
        statusKey = QStringLiteral("older");
        break;
    case StatusFilter::All:
        break;
    }
    options.insert(QStringLiteral("statusFilter"), statusKey);
    options.insert(QStringLiteral("sortColumn"), m_sortColumn);
    options.insert(QStringLiteral("sortOrder"), static_cast<int>(m_sortOrder));
    options.insert(QStringLiteral("filterEnabled"), m_filterEnabled);
    options.insert(QStringLiteral("filterPattern"), m_filterPattern);
    return options;
}

void FolderComparePage::applySessionOptions(const QJsonObject &options)
{
    if (options.isEmpty())
        return;

    m_options.compareTimestamps =
        options.value(QStringLiteral("compareTimestamps")).toBool(m_options.compareTimestamps);
    m_options.timestampToleranceSeconds =
        options.value(QStringLiteral("timestampToleranceSeconds"))
            .toInt(m_options.timestampToleranceSeconds);
    m_options.includeHidden =
        options.value(QStringLiteral("includeHidden")).toBool(m_options.includeHidden);
    m_options.compareContents =
        options.value(QStringLiteral("compareContents")).toBool(m_options.compareContents);

    const QJsonValue statusValue = options.value(QStringLiteral("statusFilter"));
    if (statusValue.isString()) {
        const QString key = statusValue.toString();
        m_statusFilter = StatusFilter::All;
        if (key == QLatin1String("different"))
            m_statusFilter = StatusFilter::Different;
        else if (key == QLatin1String("left"))
            m_statusFilter = StatusFilter::LeftOnly;
        else if (key == QLatin1String("right"))
            m_statusFilter = StatusFilter::RightOnly;
        else if (key == QLatin1String("same"))
            m_statusFilter = StatusFilter::Same;
        else if (key == QLatin1String("newer"))
            m_statusFilter = StatusFilter::Newer;
        else if (key == QLatin1String("older"))
            m_statusFilter = StatusFilter::Older;
    } else if (statusValue.isDouble()) {
        // 兼容旧版本以整数保存的顺序：All/Different/Same/Newer/Older。
        switch (statusValue.toInt()) {
        case 1:
            m_statusFilter = StatusFilter::Different;
            break;
        case 2:
            m_statusFilter = StatusFilter::Same;
            break;
        case 3:
            m_statusFilter = StatusFilter::Newer;
            break;
        case 4:
            m_statusFilter = StatusFilter::Older;
            break;
        default:
            m_statusFilter = StatusFilter::All;
            break;
        }
    }

    const int sortColumn = options.value(QStringLiteral("sortColumn")).toInt(0);
    if (sortColumn >= 0 && sortColumn <= 2)
        m_sortColumn = sortColumn;
    const int sortOrder = options.value(QStringLiteral("sortOrder")).toInt(0);
    m_sortOrder = sortOrder == static_cast<int>(Qt::DescendingOrder) ? Qt::DescendingOrder
                                                                     : Qt::AscendingOrder;

    m_filterEnabled = options.value(QStringLiteral("filterEnabled")).toBool(false);
    m_filterPattern = options.value(QStringLiteral("filterPattern")).toString();
    if (m_filterEdit && !m_filterPattern.isEmpty())
        m_filterEdit->setCurrentText(m_filterPattern);

    updateStatusActions();
    updateFilterState();
    updateContentActions();
    runCompare(true);
}

QJsonObject FolderComparePage::viewState() const
{
    QJsonObject state;
    QStringList expandedPaths;
    expandedPaths.reserve(m_expandedPaths.size());
    for (const QString &path : m_expandedPaths)
        expandedPaths.append(path);
    std::sort(expandedPaths.begin(), expandedPaths.end());
    state.insert(QStringLiteral("expanded"), QJsonArray::fromStringList(expandedPaths));
    state.insert(QStringLiteral("leftScroll"),
                 m_leftTree ? m_leftTree->verticalScrollBar()->value() : 0);
    state.insert(QStringLiteral("rightScroll"),
                 m_rightTree ? m_rightTree->verticalScrollBar()->value() : 0);

    QString current;
    if (m_leftTree) {
        const FolderNode *node = nodeForIndex(m_leftTree->currentIndex());
        current = relativePathForNode(node);
    }
    state.insert(QStringLiteral("current"), current);
    return state;
}

void FolderComparePage::applyViewState(const QJsonObject &state)
{
    if (state.isEmpty() || !m_leftTree || !m_rightTree)
        return;

    m_expandedPaths.clear();
    const QJsonArray expanded = state.value(QStringLiteral("expanded")).toArray();
    for (const QJsonValue &value : expanded) {
        const QString path = value.toString();
        if (!path.isEmpty())
            m_expandedPaths.insert(path);
    }
    m_initialExpansionDone = true;

    m_syncingExpansion = true;
    m_leftTree->collapseAll();
    m_rightTree->collapseAll();
    m_syncingExpansion = false;
    applyExpansion();

    m_syncingScroll = true;
    m_leftTree->verticalScrollBar()->setValue(
        state.value(QStringLiteral("leftScroll")).toInt(0));
    m_rightTree->verticalScrollBar()->setValue(
        state.value(QStringLiteral("rightScroll")).toInt(0));
    m_syncingScroll = false;

    const QString current = state.value(QStringLiteral("current")).toString();
    if (current.isEmpty())
        return;

    const QModelIndex leftIndex = indexByPath(current, true);
    if (!leftIndex.isValid())
        return;

    m_syncingSelection = true;
    m_leftTree->setCurrentIndex(leftIndex);
    m_leftTree->scrollTo(leftIndex, QAbstractItemView::EnsureVisible);
    const QModelIndex rightIndex = indexByPath(current, false);
    if (rightIndex.isValid()) {
        m_rightTree->setCurrentIndex(rightIndex);
        m_rightTree->scrollTo(rightIndex, QAbstractItemView::EnsureVisible);
    }
    m_syncingSelection = false;
}

void FolderComparePage::showRulesDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("文件夹比较规则"));
    dialog.setMinimumWidth(360);

    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout();
    form->setLabelAlignment(Qt::AlignLeft);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);

    auto *timestamps = new QCheckBox(QStringLiteral("比较时间戳"), &dialog);
    timestamps->setChecked(m_options.compareTimestamps);
    form->addRow(QStringLiteral("时间"), timestamps);

    auto *tolerance = new QSpinBox(&dialog);
    tolerance->setRange(0, 3600);
    tolerance->setSuffix(QStringLiteral(" 秒"));
    tolerance->setValue(m_options.timestampToleranceSeconds);
    form->addRow(QStringLiteral("时间容差"), tolerance);

    auto *hidden = new QCheckBox(QStringLiteral("包含隐藏文件与文件夹"), &dialog);
    hidden->setChecked(m_options.includeHidden);
    form->addRow(QStringLiteral("隐藏项"), hidden);

    auto *contents = new QCheckBox(QStringLiteral("逐字节比较文件内容"), &dialog);
    contents->setChecked(m_options.compareContents);
    contents->setToolTip(QStringLiteral("关闭时按大小与时间戳判断，与 Beyond Compare 默认方式一致。"));
    form->addRow(QStringLiteral("内容"), contents);

    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    m_options.compareTimestamps = timestamps->isChecked();
    m_options.timestampToleranceSeconds = tolerance->value();
    m_options.includeHidden = hidden->isChecked();
    m_options.compareContents = contents->isChecked();
    updateContentActions();
    refreshCompare();
}

void FolderComparePage::selectByStatus(EntryStatus status, bool includeOrphans)
{
    if (!m_leftTree || !m_rightTree)
        return;

    QItemSelection leftSelection;
    QItemSelection rightSelection;
    QModelIndex firstLeft;

    for (auto it = m_leftIndexByPath.constBegin(); it != m_leftIndexByPath.constEnd(); ++it) {
        const FolderNode *node = m_nodeByPath.value(it.key());
        if (!node)
            continue;

        bool match = node->status == status;
        if (includeOrphans && status == EntryStatus::Different)
            match = node->status != EntryStatus::Same;
        if (!match)
            continue;

        const QModelIndex leftIndex = it.value();
        const QModelIndex rightIndex = m_rightIndexByPath.value(it.key());
        if (leftIndex.isValid()) {
            leftSelection.select(leftIndex, leftIndex.sibling(leftIndex.row(), 2));
            if (!firstLeft.isValid())
                firstLeft = leftIndex;
        }
        if (rightIndex.isValid())
            rightSelection.select(rightIndex, rightIndex.sibling(rightIndex.row(), 2));
    }

    m_syncingSelection = true;
    m_leftTree->selectionModel()->select(
        leftSelection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_rightTree->selectionModel()->select(
        rightSelection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    if (firstLeft.isValid()) {
        m_leftTree->selectionModel()->setCurrentIndex(firstLeft, QItemSelectionModel::NoUpdate);
        m_leftTree->scrollTo(firstLeft, QAbstractItemView::EnsureVisible);
        const FolderNode *firstNode = nodeForIndex(firstLeft);
        const QModelIndex rightIndex = indexByPath(relativePathForNode(firstNode), false);
        if (rightIndex.isValid())
            m_rightTree->scrollTo(rightIndex, QAbstractItemView::EnsureVisible);
    }
    m_syncingSelection = false;
}

void FolderComparePage::openSelectedEntry(bool revealInFolder, bool showProperties)
{
    QTreeView *tree = m_leftActive ? m_leftTree : m_rightTree;
    const QModelIndex index = tree ? tree->currentIndex() : QModelIndex();
    const FolderNode *node = nodeForIndex(index);
    if (!node) {
        QMessageBox::information(this, QStringLiteral("文件夹比较"),
                                 QStringLiteral("请先在左侧或右侧选择一个条目。"));
        return;
    }

    const FolderEntry &entry = m_leftActive ? node->left : node->right;
    if (!entry.exists) {
        QMessageBox::information(this, QStringLiteral("文件夹比较"),
                                 QStringLiteral("当前侧没有该条目。"));
        return;
    }

    if (showProperties) {
        const QString detail = QStringLiteral(
                                   "名称：%1\n路径：%2\n类型：%3\n大小：%4\n修改时间：%5\n比较结果：%6")
                                   .arg(entry.name, QDir::toNativeSeparators(entry.path),
                                        entry.isDir ? QStringLiteral("文件夹") : QStringLiteral("文件"),
                                        entry.isDir ? QStringLiteral("—")
                                                    : QStringLiteral("%1 字节").arg(entry.size),
                                        formatDateTime(entry.modified),
                                        entryStatusName(node->status));
        QMessageBox::information(this, QStringLiteral("属性"), detail);
        return;
    }

    if (revealInFolder) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(entry.path).absolutePath()));
        return;
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(entry.path));
}

void FolderComparePage::copySelectionToOtherSide()
{
    copySelectionToSide(!m_leftActive);
}

void FolderComparePage::copySelectionToSide(bool leftTarget)
{
    QStringList paths = selectedPaths(m_leftTree);
    for (const QString &path : selectedPaths(m_rightTree)) {
        if (!paths.contains(path))
            paths.append(path);
    }
    if (paths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("复制"),
                                 QStringLiteral("请先选择要复制的文件或文件夹（可多选）。"));
        return;
    }
    copyPathsToSide(paths, leftTarget);
}

void FolderComparePage::copyPathsToSide(const QStringList &paths, bool leftTarget)
{
    const QString targetRoot = leftTarget ? m_leftPath : m_rightPath;
    if (targetRoot.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("复制"),
                                 QStringLiteral("请先为%1选择文件夹。")
                                     .arg(leftTarget ? QStringLiteral("左侧")
                                                     : QStringLiteral("右侧")));
        return;
    }

    struct CopyJob {
        QString source;
        QString relative;
        bool isDir = false;
    };
    QVector<CopyJob> jobs;
    QStringList skipped;
    for (const QString &relative : paths) {
        const FolderNode *node = m_nodeByPath.value(relative);
        if (!node)
            continue;
        const FolderEntry &entry = leftTarget ? node->right : node->left;
        if (!entry.exists) {
            skipped.append(relative);
            continue;
        }
        CopyJob job;
        job.source = entry.path;
        job.relative = relative;
        job.isDir = entry.isDir;
        jobs.append(job);
    }

    if (jobs.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("复制"),
                                 QStringLiteral("所选条目在%1不存在，无法复制。")
                                     .arg(leftTarget ? QStringLiteral("右侧")
                                                     : QStringLiteral("左侧")));
        return;
    }

    const QString sourceName = leftTarget ? QStringLiteral("右侧") : QStringLiteral("左侧");
    const QString targetName = leftTarget ? QStringLiteral("左侧") : QStringLiteral("右侧");
    QString question = QStringLiteral("将%1选中的 %2 项复制到%3？")
                           .arg(sourceName)
                           .arg(jobs.size())
                           .arg(targetName);
    if (!skipped.isEmpty())
        question += QStringLiteral("\n其中 %1 项在%2不存在，将跳过。").arg(skipped.size()).arg(sourceName);
    question += QStringLiteral("\n目标位置已存在的文件会被覆盖。");

    if (QMessageBox::question(this, QStringLiteral("复制"), question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    int copied = 0;
    QStringList failures;
    for (const CopyJob &job : jobs) {
        const QString targetPath = QDir(targetRoot).filePath(job.relative);
        const QString sourceAbsolute = QFileInfo(job.source).absoluteFilePath();
        const QString targetAbsolute = QFileInfo(targetPath).absoluteFilePath();
        if (sourceAbsolute == targetAbsolute
            || (job.isDir && targetAbsolute.startsWith(sourceAbsolute + QLatin1Char('/')))) {
            failures.append(QStringLiteral("%1：目标位于源文件夹内部").arg(job.relative));
            continue;
        }

        QString error;
        if (copyRecursively(job.source, targetPath, &error))
            ++copied;
        else
            failures.append(error.isEmpty() ? job.relative : error);
    }

    refreshCompare();

    if (!failures.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("复制完成"),
                             QStringLiteral("已复制 %1 项，失败 %2 项：\n\n%3")
                                 .arg(copied)
                                 .arg(failures.size())
                                 .arg(failures.mid(0, 12).join(QLatin1Char('\n'))));
    }
}

void FolderComparePage::openTextCompareForSelection()
{
    QTreeView *tree = m_leftActive ? m_leftTree : m_rightTree;
    const FolderNode *node = nodeForIndex(tree ? tree->currentIndex() : QModelIndex());
    if (!node)
        return;

    const bool leftFile = node->left.exists && !node->left.isDir;
    const bool rightFile = node->right.exists && !node->right.isDir;
    if (!leftFile && !rightFile) {
        QMessageBox::information(this, QStringLiteral("比较"),
                                 QStringLiteral("请选择文件条目进行文本比较。"));
        return;
    }
    if (!leftFile || !rightFile) {
        QMessageBox::information(
            this, QStringLiteral("文本比较"),
            QStringLiteral("%1没有对应的文件，仅打开存在的一侧。")
                .arg(leftFile ? QStringLiteral("右侧") : QStringLiteral("左侧")));
    }
    emit textCompareRequested(leftFile ? node->left.path : QString(),
                              rightFile ? node->right.path : QString());
}

void FolderComparePage::deleteSelection()
{
    QTreeView *tree = m_leftActive ? m_leftTree : m_rightTree;
    const QStringList paths = selectedPaths(tree);
    if (paths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("删除"),
                                 QStringLiteral("请先选择要删除的文件或文件夹（可多选）。"));
        return;
    }

    const QString sideName = m_leftActive ? QStringLiteral("左侧") : QStringLiteral("右侧");
    const QString root = m_leftActive ? m_leftPath : m_rightPath;
    const QString cleanRoot = QDir(root).absolutePath();

    QStringList targets;
    for (const QString &relative : paths) {
        const FolderNode *node = m_nodeByPath.value(relative);
        if (!node)
            continue;
        const FolderEntry &entry = m_leftActive ? node->left : node->right;
        if (!entry.exists)
            continue;
        const QString absolute = QFileInfo(entry.path).absoluteFilePath();
        if (!cleanRoot.isEmpty()
            && absolute != cleanRoot
            && !absolute.startsWith(cleanRoot + QLatin1Char('/'))) {
            continue;
        }
        targets.append(absolute);
    }

    if (targets.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("删除"),
                                 QStringLiteral("所选条目在%1不存在。").arg(sideName));
        return;
    }

    const QString detail = targets.size() <= 12
        ? targets.mid(0, 12)
              .join(QLatin1Char('\n'))
        : QStringLiteral("%1\n…（共 %2 项）").arg(targets.mid(0, 12).join(QLatin1Char('\n')))
              .arg(targets.size());

    if (QMessageBox::warning(this, QStringLiteral("删除"),
                             QStringLiteral("确定删除%1的 %2 项内容？\n\n%3\n\n删除后无法恢复。")
                                 .arg(sideName)
                                 .arg(targets.size())
                                 .arg(detail),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    int removed = 0;
    QStringList failures;
    for (const QString &path : targets) {
        const QFileInfo info(path);
        bool ok = false;
        if (info.isDir() && !info.isSymbolicLink())
            ok = QDir(path).removeRecursively();
        else
            ok = QFile::remove(path);

        if (ok)
            ++removed;
        else
            failures.append(QDir::toNativeSeparators(path));
    }

    refreshCompare();

    if (!failures.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("删除完成"),
                             QStringLiteral("已删除 %1 项，失败 %2 项：\n\n%3")
                                 .arg(removed)
                                 .arg(failures.size())
                                 .arg(failures.mid(0, 12).join(QLatin1Char('\n'))));
    }
}
