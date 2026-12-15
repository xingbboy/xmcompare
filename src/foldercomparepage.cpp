#include "foldercomparepage.h"

#include "foldercomparepage_p.h"
#include "icons.h"
#include "pageui.h"
#include "pathbar.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QProgressBar>
#include <QScrollBar>
#include <QSettings>
#include <QSizePolicy>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

// 文件夹比较页：界面骨架、两侧面板与拖放入口。

namespace {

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

QStringList localPathsFromMime(const QMimeData *mime)
{
    QStringList paths;
    if (!mime || !mime->hasUrls())
        return paths;
    for (const QUrl &url : mime->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = QDir::cleanPath(url.toLocalFile());
        if (!path.isEmpty() && !paths.contains(path))
            paths.append(path);
    }
    return paths;
}

} // namespace

FolderComparePage::FolderComparePage(const QString &leftPath, const QString &rightPath,
                                     QWidget *parent)
    : ComparePage(parent)
    , m_leftPath(leftPath)
    , m_rightPath(rightPath)
{
    buildUi();

    QSettings defaultSettings;
    defaultSettings.beginGroup(QStringLiteral("defaults"));
    const QString defaultContentMode =
        defaultSettings.value(QStringLiteral("folderContentMode"), QStringLiteral("quick"))
            .toString();
    m_options.compareContents = defaultContentMode != QLatin1String("quick");
    if (m_options.compareContents)
        m_options.contentMode = contentCompareModeFromKey(defaultContentMode);
    m_options.timestampToleranceSeconds =
        defaultSettings.value(QStringLiteral("timestampToleranceSeconds"), 2).toInt();
    defaultSettings.endGroup();
    updateContentActions();

    setPaths(leftPath, rightPath);
}

void FolderComparePage::buildUi()
{
    setObjectName(QStringLiteral("folderComparePage"));
    setAcceptDrops(true);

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

void FolderComparePage::createToolbar()
{
    m_toolBar = createCompareToolBar(this, QStringLiteral("folderToolBar"));

    auto makeAction = [this](IconKind icon, const QString &text, const QString &tip) {
        return addCompareToolBarAction(m_toolBar, this, icon, text, tip);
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
    displayMenu->addSeparator();
    displayMenu->addAction(QStringLiteral("已忽略项…"), this,
                           [this]() { showIgnoredPathsDialog(); });
    displayMenu->addSeparator();
    m_prevDiffAction = new QAction(QStringLiteral("上一处差异"), this);
    m_prevDiffAction->setShortcut(QKeySequence(QStringLiteral("Shift+F8")));
    m_prevDiffAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_prevDiffAction);
    connect(m_prevDiffAction, &QAction::triggered, this,
            [this]() { goToNextDifference(false); });
    displayMenu->addAction(m_prevDiffAction);
    m_nextDiffAction = new QAction(QStringLiteral("下一处差异"), this);
    m_nextDiffAction->setShortcut(QKeySequence(QStringLiteral("F8")));
    m_nextDiffAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_nextDiffAction);
    connect(m_nextDiffAction, &QAction::triggered, this,
            [this]() { goToNextDifference(true); });
    displayMenu->addAction(m_nextDiffAction);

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

    m_syncScrollAction = makeAction(IconKind::UpDown, QStringLiteral("同步滚动"),
                                    QStringLiteral("两侧同步滚动"));
    m_syncScrollAction->setCheckable(true);
    m_syncScrollAction->setChecked(m_syncScrollEnabled);
    m_syncSelectionAction = makeAction(IconKind::Sync, QStringLiteral("同步选中"),
                                       QStringLiteral("两侧同步选中行"));
    m_syncSelectionAction->setCheckable(true);
    m_syncSelectionAction->setChecked(m_syncSelectionEnabled);
    connect(m_syncScrollAction, &QAction::toggled, this,
            [this](bool checked) { setSyncScrollEnabled(checked); });
    connect(m_syncSelectionAction, &QAction::toggled, this,
            [this](bool checked) { setSyncSelectionEnabled(checked); });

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
    m_crcContentAction = contentMenu->addAction(QStringLiteral("CRC 比较"));
    m_binaryContentAction = contentMenu->addAction(QStringLiteral("二进制比较"));
    m_rulesContentAction = contentMenu->addAction(QStringLiteral("基于规则的比较"));
    for (QAction *action : {m_fastContentAction, m_crcContentAction, m_binaryContentAction,
                            m_rulesContentAction}) {
        action->setCheckable(true);
        contentGroup->addAction(action);
    }
    connect(m_fastContentAction, &QAction::triggered, this,
            [this]() { setContentMode(false, ContentCompareMode::Crc); });
    connect(m_crcContentAction, &QAction::triggered, this,
            [this]() { setContentMode(true, ContentCompareMode::Crc); });
    connect(m_binaryContentAction, &QAction::triggered, this,
            [this]() { setContentMode(true, ContentCompareMode::Binary); });
    connect(m_rulesContentAction, &QAction::triggered, this,
            [this]() { setContentMode(true, ContentCompareMode::Rules); });
    contentMenu->addSeparator();
    // 该入口始终弹出对话框，避免「不再显示」把用户锁在外面。
    m_compareContentsAction = contentMenu->addAction(makeIcon(IconKind::CompareContent),
                                                     QStringLiteral("比较内容(C)..."));
    connect(m_compareContentsAction, &QAction::triggered, this,
            &FolderComparePage::showCompareContentsDialog);
    contentMenu->addSeparator();
    QAction *resultsAction = contentMenu->addAction(makeIcon(IconKind::Info),
                                                    QStringLiteral("比较结果(E)..."));
    resultsAction->setToolTip(QStringLiteral("查看比较结果汇总并导出差异清单"));
    connect(resultsAction, &QAction::triggered, this, &FolderComparePage::showCompareResults);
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

    m_scanLabel = new QLabel(this);
    m_scanLabel->setStyleSheet(QStringLiteral("color: #555;"));
    m_scanLabel->hide();
    m_toolBar->addWidget(m_scanLabel);

    m_scanBar = new QProgressBar(this);
    m_scanBar->setRange(0, 0);
    m_scanBar->setTextVisible(false);
    m_scanBar->setFixedSize(90, 12);
    m_scanBar->hide();
    m_toolBar->addWidget(m_scanBar);

    m_cancelScanAction = new QAction(makeIcon(IconKind::Stop), QStringLiteral("取消"), this);
    m_cancelScanAction->setToolTip(QStringLiteral("取消比较，保留已完成部分"));
    m_cancelScanAction->setVisible(false);
    connect(m_cancelScanAction, &QAction::triggered, this, [this]() {
        if (m_scanRunning)
            completeScan(true);
    });
    m_toolBar->addAction(m_cancelScanAction);

    m_issuesAction = new QAction(makeIcon(IconKind::Info), QStringLiteral("问题"), this);
    m_issuesAction->setToolTip(QStringLiteral("查看读取失败的条目"));
    m_issuesAction->setVisible(false);
    connect(m_issuesAction, &QAction::triggered, this, &FolderComparePage::showIssuesDialog);
    m_toolBar->addAction(m_issuesAction);

    // 右键菜单里的快捷键做成常驻动作：菜单关闭后 F7 / F6 / Ctrl+R / Ins / Shift+F5 仍然有效。
    auto makeContextShortcut = [this](const QString &text, const QString &sequence,
                                      const QString &tip) {
        auto *action = new QAction(text, this);
        action->setShortcut(QKeySequence(sequence));
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        action->setToolTip(tip);
        addAction(action);
        return action;
    };
    m_comparePairAction = makeContextShortcut(
        QStringLiteral("比较..."), QStringLiteral("F7"),
        QStringLiteral("在文本比较中打开所选的一对文件"));
    connect(m_comparePairAction, &QAction::triggered, this,
            &FolderComparePage::openTextCompareForSelection);
    m_alignPairAction = makeContextShortcut(
        QStringLiteral("对齐方式(L)..."), QStringLiteral("F6"),
        QStringLiteral("按当前条目对齐另一侧"));
    connect(m_alignPairAction, &QAction::triggered, this, &FolderComparePage::alignOtherSide);
    m_copyToOtherSideAction = makeContextShortcut(
        QStringLiteral("复制到另一侧(Y)..."), QStringLiteral("Ctrl+R"),
        QStringLiteral("把所选条目复制到另一侧"));
    connect(m_copyToOtherSideAction, &QAction::triggered, this,
            &FolderComparePage::copySelectionToOtherSide);
    m_newFolderShortcutAction = makeContextShortcut(
        QStringLiteral("新建文件夹(N)..."), QStringLiteral("Ins"),
        QStringLiteral("在活动侧新建文件夹"));
    connect(m_newFolderShortcutAction, &QAction::triggered, this,
            &FolderComparePage::createFolderOnActiveSide);
    m_refreshSelectionAction = makeContextShortcut(
        QStringLiteral("刷新选择内容(S)"), QStringLiteral("Shift+F5"),
        QStringLiteral("重新比较所选内容"));
    connect(m_refreshSelectionAction, &QAction::triggered, this,
            &FolderComparePage::refreshCompare);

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
    updateDisplayActions();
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
    if (leftSide)
        m_leftStatusRow = statusRow;
    else
        m_rightStatusRow = statusRow;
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
    // 拖入路径可替换当前侧：树上与整页都接受拖放。
    tree->setAcceptDrops(true);
    tree->viewport()->setAcceptDrops(true);
    tree->installEventFilter(this);
    tree->viewport()->installEventFilter(this);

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

    connect(tree, &QTreeView::customContextMenuRequested, this,
            [this, tree, leftSide](const QPoint &pos) {
                showContextMenu(tree, leftSide, pos);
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
    m_pendingViewState = QJsonObject();
    runCompare(true);
}

QString FolderComparePage::sessionTitle() const
{
    return comparePageTitle(m_leftPath, m_rightPath, QStringLiteral("文件夹比较"));
}

void FolderComparePage::setToolBarVisible(bool visible)
{
    if (m_toolBar)
        m_toolBar->setVisible(visible);
}

void FolderComparePage::setStatusBarVisible(bool visible)
{
    if (m_leftStatusRow)
        m_leftStatusRow->setVisible(visible);
    if (m_rightStatusRow)
        m_rightStatusRow->setVisible(visible);
}

void FolderComparePage::setToolBarIconSize(int size)
{
    if (m_toolBar && size > 0)
        m_toolBar->setIconSize(QSize(size, size));
}

void FolderComparePage::setEditorFontSize(int pointSize)
{
    if (pointSize <= 0)
        return;
    for (QTreeView *tree : {m_leftTree, m_rightTree}) {
        if (!tree)
            continue;
        QFont font = tree->font();
        font.setPointSizeF(pointSize);
        tree->setFont(font);
    }
}

void FolderComparePage::dragEnterEvent(QDragEnterEvent *event)
{
    if (localPathsFromMime(event->mimeData()).isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
}

void FolderComparePage::dragLeaveEvent(QDragLeaveEvent *event)
{
    ComparePage::dragLeaveEvent(event);
}

void FolderComparePage::dropEvent(QDropEvent *event)
{
    const QStringList paths = localPathsFromMime(event->mimeData());
    if (paths.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();

    if (paths.size() >= 2) {
        // 一次拖入两个路径：左右两侧同时替换。
        applyDroppedPaths(paths.mid(0, 2), true);
        return;
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const int dropX = int(event->position().x());
#else
    const int dropX = event->pos().x();
#endif
    applyDroppedPaths(paths, dropX < width() / 2);
}

bool FolderComparePage::eventFilter(QObject *watched, QEvent *event)
{
    QTreeView *tree = nullptr;
    if (m_leftTree && (watched == m_leftTree || watched == m_leftTree->viewport()))
        tree = m_leftTree;
    else if (m_rightTree && (watched == m_rightTree || watched == m_rightTree->viewport()))
        tree = m_rightTree;

    if (!tree)
        return ComparePage::eventFilter(watched, event);

    if (event->type() == QEvent::DragEnter) {
        auto *dragEvent = static_cast<QDragEnterEvent *>(event);
        if (!localPathsFromMime(dragEvent->mimeData()).isEmpty()) {
            dragEvent->acceptProposedAction();
            return true;
        }
    } else if (event->type() == QEvent::Drop) {
        auto *dropEvent = static_cast<QDropEvent *>(event);
        const QStringList paths = localPathsFromMime(dropEvent->mimeData());
        if (!paths.isEmpty()) {
            dropEvent->acceptProposedAction();
            applyDroppedPaths(paths, tree == m_leftTree);
            return true;
        }
    }
    return ComparePage::eventFilter(watched, event);
}

void FolderComparePage::applyDroppedPaths(const QStringList &paths, bool leftSide)
{
    if (paths.isEmpty())
        return;

    if (paths.size() >= 2) {
        const QString first = QDir::cleanPath(paths.at(0));
        const QString second = QDir::cleanPath(paths.at(1));
        const QFileInfo firstInfo(first);
        const QFileInfo secondInfo(second);
        if (firstInfo.isFile() && secondInfo.isFile()) {
            emit textCompareRequested(first, second);
            return;
        }
        if (!firstInfo.isDir() || !secondInfo.isDir()) {
            QMessageBox::information(this, QStringLiteral("拖入路径"),
                                     QStringLiteral("两个路径需要同为文件夹或同为文件。"));
            return;
        }
        setBothPaths(first, second);
        return;
    }

    const QString path = QDir::cleanPath(paths.first());
    const QFileInfo info(path);
    if (!info.exists()) {
        QMessageBox::information(this, QStringLiteral("拖入路径"),
                                 QStringLiteral("路径不存在：%1")
                                     .arg(QDir::toNativeSeparators(path)));
        return;
    }
    if (info.isDir()) {
        navigateSide(leftSide, path);
        return;
    }

    const QString otherPath = leftSide ? m_rightPath : m_leftPath;
    if (QFileInfo(otherPath).isFile()) {
        if (leftSide)
            emit textCompareRequested(path, otherPath);
        else
            emit textCompareRequested(otherPath, path);
        return;
    }

    QMessageBox::information(
        this, QStringLiteral("拖入路径"),
        QStringLiteral("文件夹比较只接受文件夹；拖入的文件可在文本比较中使用。"));
}

void FolderComparePage::setBothPaths(const QString &left, const QString &right)
{
    m_leftPath = QDir::fromNativeSeparators(left.trimmed());
    m_rightPath = QDir::fromNativeSeparators(right.trimmed());
    if (m_leftPathBar)
        m_leftPathBar->setPath(m_leftPath);
    if (m_rightPathBar)
        m_rightPathBar->setPath(m_rightPath);

    m_expandedPaths.clear();
    m_initialExpansionDone = false;
    m_pendingViewState = QJsonObject();
    runCompare(true);
}
