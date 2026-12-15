#include "foldercomparepage.h"

#include "icons.h"
#include "pathbar.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDevice>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QSizePolicy>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStorageInfo>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>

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

// 「比较内容」对话框里「选择内容」两侧的统计。
struct ContentStats {
    int files = 0;
    int dirs = 0;
    qint64 bytes = 0;
};

void accumulateContentStats(const FolderNode *node, bool leftSide, ContentStats *stats)
{
    if (!node)
        return;
    const FolderEntry &entry = leftSide ? node->left : node->right;
    if (!entry.exists)
        return;
    if (entry.isDir) {
        ++stats->dirs;
        for (const auto &child : node->children)
            accumulateContentStats(child.get(), leftSide, stats);
        return;
    }
    ++stats->files;
    stats->bytes += entry.size;
}

// 统计块里的数字与单位分开：数字右对齐、单位左对齐，与参考图一致。
struct SizeText {
    QString number;
    QString unit;
};

SizeText sizeTextFor(qint64 bytes)
{
    if (bytes < 1024)
        return {QString::number(bytes), QStringLiteral("字节")};
    double value = bytes / 1024.0;
    QString unit = QStringLiteral("KB");
    if (value >= 1024.0) {
        value /= 1024.0;
        unit = QStringLiteral("MB");
    }
    if (value >= 1024.0) {
        value /= 1024.0;
        unit = QStringLiteral("GB");
    }
    const QString number = qAbs(value - qRound64(value)) < 0.05
        ? QString::number(qRound64(value))
        : QString::number(value, 'f', 1);
    return {number, unit};
}

QString contentModeDisplayName(bool compareContents, ContentCompareMode mode)
{
    if (!compareContents)
        return QStringLiteral("快速比较（大小 + 时间戳）");
    switch (mode) {
    case ContentCompareMode::Binary:
        return QStringLiteral("二进制比较");
    case ContentCompareMode::Rules:
        return QStringLiteral("基于规则的比较");
    case ContentCompareMode::Crc:
    default:
        return QStringLiteral("CRC 比较");
    }
}

// 参考图中间的示意图：外框 + 顶部标题条 + 中央竖线与「=?」。
class ContentsGraphic : public QWidget {
public:
    explicit ContentsGraphic(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("contentsGraphic"));
        setFixedSize(149, 137);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));

        const QRect frame = rect().adjusted(0, 0, -1, -1);
        // 上半部分是两张文件面板（白底），底部留一条与参考图一致的窄边。
        constexpr int kBodyBottom = 123;
        painter.fillRect(QRect(frame.left() + 1, frame.top() + 1, frame.width() - 2,
                               kBodyBottom - 1),
                         QColor(Qt::white));
        painter.setPen(QColor(0x20, 0x20, 0x20));
        painter.drawRect(frame);

        painter.fillRect(QRect(frame.left() + 1, frame.top() + 1, frame.width() - 2, 7),
                         QColor(0x99, 0xb4, 0xd1));
        painter.drawLine(frame.left() + 1, frame.top() + 8, frame.right() - 1, frame.top() + 8);
        painter.drawLine(frame.left() + 1, frame.top() + kBodyBottom, frame.right() - 1,
                         frame.top() + kBodyBottom);

        const int centerX = frame.center().x();
        painter.drawLine(centerX, frame.top() + 24, centerX, frame.top() + kBodyBottom);

        QFont font = painter.font();
        font.setPointSizeF(9.0);
        painter.setFont(font);
        const QRect textRect(centerX - 13, frame.center().y() - 8, 26, 16);
        painter.fillRect(textRect, QColor(Qt::white));
        painter.setPen(QColor(0x20, 0x20, 0x20));
        painter.drawText(textRect, Qt::AlignCenter, QStringLiteral("=?"));
    }
};

QWidget *createStatsBlock(QWidget *parent, const ContentStats &stats, const QString &prefix)
{
    auto *block = new QWidget(parent);
    block->setObjectName(prefix + QStringLiteral("StatsBlock"));
    block->setFixedWidth(190);

    auto *grid = new QGridLayout(block);
    grid->setContentsMargins(12, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(10);

    const auto addRow = [&](int row, const QString &number, const QString &unit) {
        auto *numberLabel = new QLabel(number, block);
        numberLabel->setObjectName(prefix + QStringLiteral("Number%1").arg(row));
        numberLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto *unitLabel = new QLabel(unit, block);
        unitLabel->setObjectName(prefix + QStringLiteral("Unit%1").arg(row));
        unitLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        grid->addWidget(numberLabel, row, 0);
        grid->addWidget(unitLabel, row, 1);
    };
    addRow(0, QString::number(stats.files), QStringLiteral("个文件"));
    addRow(1, QString::number(stats.dirs), QStringLiteral("个文件夹"));
    const SizeText size = sizeTextFor(stats.bytes);
    addRow(2, size.number, size.unit);
    grid->setColumnStretch(2, 1);
    return block;
}

QWidget *createSeparator(QWidget *parent, bool inset)
{
    auto *line = new QWidget(parent);
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background: #9a9a9a;"));
    if (!inset)
        return line;
    auto *wrapper = new QWidget(parent);
    auto *layout = new QVBoxLayout(wrapper);
    layout->setContentsMargins(13, 0, 13, 0);
    layout->setSpacing(0);
    layout->addWidget(line);
    return wrapper;
}

QString describeFileAttributes(const QString &path)
{
    const QFileInfo info(path);
    QStringList attributes;
    if (!info.isWritable())
        attributes.append(QStringLiteral("只读"));
    if (info.isHidden())
        attributes.append(QStringLiteral("隐藏"));
    if (!attributes.isEmpty())
        attributes.append(QStringLiteral("存档"));
    return attributes.isEmpty() ? QStringLiteral("常规") : attributes.join(QStringLiteral("、"));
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

QString sizeModeKey(SizeCompareMode mode)
{
    switch (mode) {
    case SizeCompareMode::Ignore:
        return QStringLiteral("ignore");
    case SizeCompareMode::Tolerance:
        return QStringLiteral("tolerance");
    case SizeCompareMode::Compare:
    default:
        return QStringLiteral("compare");
    }
}

SizeCompareMode sizeModeFromKey(const QString &key, SizeCompareMode fallback)
{
    if (key == QLatin1String("ignore"))
        return SizeCompareMode::Ignore;
    if (key == QLatin1String("tolerance"))
        return SizeCompareMode::Tolerance;
    if (key == QLatin1String("compare"))
        return SizeCompareMode::Compare;
    return fallback;
}

QString sizeModeDisplayName(const FolderCompareOptions &options)
{
    switch (options.sizeMode) {
    case SizeCompareMode::Ignore:
        return QStringLiteral("忽略大小");
    case SizeCompareMode::Tolerance:
        return QStringLiteral("允许差值 %1 字节").arg(options.sizeToleranceBytes);
    case SizeCompareMode::Compare:
    default:
        return QStringLiteral("精确比较");
    }
}

// CSV 字段：含逗号、引号或换行时加引号并把内部引号翻倍。
QString csvField(const QString &value)
{
    if (value.contains(QLatin1Char(',')) || value.contains(QLatin1Char('"'))
        || value.contains(QLatin1Char('\n')) || value.contains(QLatin1Char('\r'))) {
        QString escaped = value;
        escaped.replace(QLatin1Char('"'), QLatin1String("\"\""));
        return QLatin1Char('"') + escaped + QLatin1Char('"');
    }
    return value;
}

QString sizeCellText(bool exists, bool isDir, qint64 size)
{
    if (!exists || isDir)
        return QStringLiteral("—");
    return formatBytesExact(size);
}

QString reasonCellText(EntryStatus status, DifferenceReason reason)
{
    return status == EntryStatus::Different ? differenceReasonName(reason) : QStringLiteral("—");
}

QString editTextFromList(const QStringList &list)
{
    return list.join(QStringLiteral("; "));
}

QStringList listFromEditText(const QString &text)
{
    QStringList result;
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("[;|]")),
                                         Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString clean = part.trimmed();
        if (!clean.isEmpty())
            result.append(clean);
    }
    return result;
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
    return displayFolderTitle(m_leftPath, m_rightPath);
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
    m_treeFontSize = pointSize;
    for (QTreeView *tree : {m_leftTree, m_rightTree}) {
        if (!tree)
            continue;
        QFont font = tree->font();
        font.setPointSizeF(pointSize);
        tree->setFont(font);
    }
}

void FolderComparePage::runCompare(bool initialLoad)
{
    m_pendingInitialLoad = initialLoad;
    m_lastCancelled = false;

    // 引擎会重建整棵树、释放旧节点；模型条目里存着节点指针，
    // 必须先清空，避免扫描过程中右键/选中访问已释放的节点。
    // 连续两次重扫时保留第一次暂存的选中项与滚动位置。
    if (!m_pendingSelectionValid) {
        m_pendingSelectionLeft = selectedPaths(m_leftTree);
        m_pendingSelectionRight = selectedPaths(m_rightTree);
        m_pendingSelectionValid = true;
        m_pendingLeftScroll = m_leftTree ? m_leftTree->verticalScrollBar()->value() : -1;
        m_pendingRightScroll = m_rightTree ? m_rightTree->verticalScrollBar()->value() : -1;
    }
    if (m_leftModel)
        m_leftModel->clear();
    if (m_rightModel)
        m_rightModel->clear();
    m_leftIndexByPath.clear();
    m_rightIndexByPath.clear();
    m_nodeByPath.clear();

    m_engine.setOptions(m_options);

    QString error;
    try {
        m_lastCompareOk = m_engine.beginCompare(m_leftPath, m_rightPath, &error);
    } catch (const std::exception &exception) {
        m_lastCompareOk = false;
        error = QString::fromUtf8(exception.what());
    } catch (...) {
        m_lastCompareOk = false;
        error = QStringLiteral("未知错误");
    }

    if (!m_lastCompareOk) {
        if (!initialLoad && !error.isEmpty())
            showErrorDialog(this, QStringLiteral("文件夹比较"), error);
        m_scanRunning = false;
        showScanProgress(false);
        rebuildModels();
        updateStatusBars();
        if (m_leftCountLabel && !error.isEmpty()) {
            m_leftCountLabel->setToolTip(error);
            m_rightCountLabel->setToolTip(error);
        }
        emit pathsChanged(m_leftPath, m_rightPath);
        return;
    }

    m_scanRunning = true;
    m_scanLabel->setText(QStringLiteral("正在比较：0 个文件夹"));
    showScanProgress(true);

    // 小目录一次扫描完成；大目录分片交给定时器，保证界面不阻塞。
    QElapsedTimer timer;
    timer.start();
    try {
        while (m_engine.stepScan(48)) {
            if (timer.elapsed() > 40)
                break;
        }
    } catch (const std::exception &exception) {
        m_engine.cancelScan();
        showErrorDialog(this, QStringLiteral("文件夹比较"),
                        QString::fromUtf8(exception.what()));
    } catch (...) {
        m_engine.cancelScan();
        showErrorDialog(this, QStringLiteral("文件夹比较"), QStringLiteral("扫描时发生未知错误"));
    }

    if (m_engine.scanning()) {
        if (!m_scanTimer) {
            m_scanTimer = new QTimer(this);
            m_scanTimer->setInterval(0);
            connect(m_scanTimer, &QTimer::timeout, this, &FolderComparePage::scanStep);
        }
        updateScanProgress();
        m_scanTimer->start();
        return;
    }

    completeScan(false);
}

void FolderComparePage::scanStep()
{
    if (!m_scanRunning)
        return;

    QElapsedTimer timer;
    timer.start();
    try {
        while (m_engine.stepScan(24)) {
            if (timer.elapsed() > 24)
                break;
        }
    } catch (const std::exception &exception) {
        m_engine.cancelScan();
        showErrorDialog(this, QStringLiteral("文件夹比较"),
                        QString::fromUtf8(exception.what()));
    } catch (...) {
        m_engine.cancelScan();
        showErrorDialog(this, QStringLiteral("文件夹比较"), QStringLiteral("扫描时发生未知错误"));
    }

    if (m_engine.scanning()) {
        updateScanProgress();
        return;
    }
    completeScan(false);
}

void FolderComparePage::completeScan(bool cancelled)
{
    if (m_scanTimer)
        m_scanTimer->stop();
    if (cancelled) {
        m_engine.cancelScan();
        m_lastCancelled = true;
    } else {
        m_engine.finishCompare();
    }

    m_scanRunning = false;
    showScanProgress(false);
    try {
        rebuildModels();
        updateStatusBars();
    } catch (const std::exception &exception) {
        showErrorDialog(this, QStringLiteral("文件夹比较"),
                        QString::fromUtf8(exception.what()));
    } catch (...) {
        showErrorDialog(this, QStringLiteral("文件夹比较"),
                        QStringLiteral("生成比较结果时发生未知错误"));
    }
    updateIssueActions();
    emit pathsChanged(m_leftPath, m_rightPath);

    if (!m_pendingViewState.isEmpty()) {
        const QJsonObject pending = m_pendingViewState;
        m_pendingViewState = QJsonObject();
        applyViewStateNow(pending);
    }

    if (m_pendingResultDialog) {
        m_pendingResultDialog = false;
        QTimer::singleShot(0, this, &FolderComparePage::showContentCompareResults);
    }
}

void FolderComparePage::updateScanProgress()
{
    if (m_scanLabel) {
        m_scanLabel->setText(QStringLiteral("比较中：%1 个文件夹 · %2 个条目")
                                 .arg(m_engine.scannedDirectories())
                                 .arg(m_engine.nodeCount()));
    }
}

void FolderComparePage::showScanProgress(bool visible)
{
    if (m_scanLabel)
        m_scanLabel->setVisible(visible);
    if (m_scanBar)
        m_scanBar->setVisible(visible);
    if (m_cancelScanAction)
        m_cancelScanAction->setVisible(visible);
}

void FolderComparePage::rebuildModels()
{
    if (!m_leftModel || !m_rightModel)
        return;

    // 过滤条件变化或刷新后，尽量保留原有选中项与滚动位置。
    // 重新扫描时模型已在 runCompare 里清空，选中项从暂存恢复。
    const QStringList previousLeftSelection = m_pendingSelectionValid
        ? m_pendingSelectionLeft
        : selectedPaths(m_leftTree);
    const QStringList previousRightSelection = m_pendingSelectionValid
        ? m_pendingSelectionRight
        : selectedPaths(m_rightTree);
    m_pendingSelectionValid = false;
    m_pendingSelectionLeft.clear();
    m_pendingSelectionRight.clear();
    const int previousLeftScroll = m_leftTree ? m_leftTree->verticalScrollBar()->value() : 0;
    const int previousRightScroll = m_rightTree ? m_rightTree->verticalScrollBar()->value() : 0;
    const int restoreLeftScroll = m_pendingLeftScroll >= 0 ? m_pendingLeftScroll
                                                            : previousLeftScroll;
    const int restoreRightScroll = m_pendingRightScroll >= 0 ? m_pendingRightScroll
                                                              : previousRightScroll;
    m_pendingLeftScroll = -1;
    m_pendingRightScroll = -1;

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

        // 已忽略的条目连同其子项一起隐藏，但保留在比较结果中。
        if (!m_ignoredPaths.isEmpty() && m_ignoredPaths.contains(relativePathForNode(node))) {
            visibilityCache.insert(node, false);
            return false;
        }

        bool selfVisible = true;
        if (!nodeMatchesNameFilter(node))
            selfVisible = false;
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

    m_syncingScroll = true;
    if (m_leftTree)
        m_leftTree->verticalScrollBar()->setValue(restoreLeftScroll);
    if (m_rightTree)
        m_rightTree->verticalScrollBar()->setValue(restoreRightScroll);
    m_syncingScroll = false;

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
        nameItem->setText(entry.error.isEmpty() ? node->name
                                                : node->name + QStringLiteral("  ⚠"));
        const bool orphan = node->status == EntryStatus::LeftOnly
                            || node->status == EntryStatus::RightOnly;
        nameItem->setIcon(makeIcon(entry.isDir ? (orphan ? IconKind::FolderOrphan
                                                         : IconKind::Folder)
                                               : IconKind::File));
        nameItem->setForeground(textColor);
        QString tooltip = entry.error.isEmpty()
            ? QDir::toNativeSeparators(entry.path)
            : QStringLiteral("%1\n⚠ %2").arg(QDir::toNativeSeparators(entry.path), entry.error);
        // 差异原因与汇总、导出口径一致：说明这一步为什么判为不同。
        const QString reason = describeDifference(node);
        if (!reason.isEmpty())
            tooltip += QStringLiteral("\n差异原因：%1").arg(reason);
        nameItem->setToolTip(tooltip);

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
    if (!m_syncSelectionEnabled || !sourceIndex.isValid())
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
    // 只移动另一侧的当前行，不清空它已有的多选，跨两侧多选才能保留。
    otherTree->selectionModel()->setCurrentIndex(otherIndex, QItemSelectionModel::NoUpdate);
    otherTree->scrollTo(otherIndex, QAbstractItemView::EnsureVisible);
    m_syncingSelection = false;
}

void FolderComparePage::syncScroll(int value, bool fromLeft)
{
    if (!m_syncScrollEnabled || m_syncingScroll)
        return;
    m_syncingScroll = true;
    QTreeView *other = fromLeft ? m_rightTree : m_leftTree;
    if (other)
        other->verticalScrollBar()->setValue(value);
    m_syncingScroll = false;
    emit stateChanged();
}

void FolderComparePage::setSyncScrollEnabled(bool enabled)
{
    m_syncScrollEnabled = enabled;
    if (m_syncScrollAction && m_syncScrollAction->isChecked() != enabled) {
        const QSignalBlocker blocker(m_syncScrollAction);
        m_syncScrollAction->setChecked(enabled);
    }
    if (enabled && m_leftTree && m_rightTree && !m_syncingScroll) {
        m_syncingScroll = true;
        m_rightTree->verticalScrollBar()->setValue(
            m_leftTree->verticalScrollBar()->value());
        m_syncingScroll = false;
    }
    emit stateChanged();
}

void FolderComparePage::setSyncSelectionEnabled(bool enabled)
{
    m_syncSelectionEnabled = enabled;
    if (m_syncSelectionAction && m_syncSelectionAction->isChecked() != enabled) {
        const QSignalBlocker blocker(m_syncSelectionAction);
        m_syncSelectionAction->setChecked(enabled);
    }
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
    m_pendingViewState = QJsonObject();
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

    QString summary;
    if (m_lastCancelled)
        summary += QStringLiteral("（已取消，仅显示已完成部分）");
    const QVector<FolderScanIssue> issues = m_engine.issues();
    if (!issues.isEmpty())
        summary += QStringLiteral("，%1 项错误").arg(issues.size());
    if (!summary.isEmpty()) {
        QStringList lines;
        for (int i = 0; i < issues.size() && i < 20; ++i) {
            lines.append(QStringLiteral("[%1] %2：%3")
                             .arg(issues.at(i).side, issues.at(i).relativePath,
                                  issues.at(i).message));
        }
        if (issues.size() > 20)
            lines.append(QStringLiteral("…共 %1 项").arg(issues.size()));
        for (QLabel *label : {m_leftCountLabel, m_rightCountLabel}) {
            if (!label)
                continue;
            label->setText(label->text() + summary);
            label->setToolTip(lines.join(QLatin1Char('\n')));
        }
    }

    if (m_engine.truncated() && m_leftCountLabel && m_rightCountLabel) {
        const QString tip = QStringLiteral("目录项超过 %1 个，仅加载了前面的部分。")
                                .arg(m_options.maxNodes);
        m_leftCountLabel->setToolTip(tip);
        m_rightCountLabel->setToolTip(tip);
    }

    emit stateChanged();
}

void FolderComparePage::updateIssueActions()
{
    const int count = m_engine.issues().size();
    if (!m_issuesAction)
        return;
    m_issuesAction->setVisible(count > 0);
    m_issuesAction->setToolTip(
        count > 0 ? QStringLiteral("查看 %1 条读取问题").arg(count)
                  : QStringLiteral("没有读取问题"));
}

void FolderComparePage::showIssuesDialog()
{
    const QVector<FolderScanIssue> issues = m_engine.issues();
    if (issues.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("问题"),
                                 QStringLiteral("没有读取失败的条目。"));
        return;
    }

    QStringList lines;
    lines.reserve(issues.size());
    for (const FolderScanIssue &issue : issues) {
        lines.append(QStringLiteral("[%1] %2：%3")
                         .arg(issue.side, issue.relativePath, issue.message));
    }

    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("读取问题"));
    box.setIcon(QMessageBox::Warning);
    box.setText(QStringLiteral("共 %1 条问题，其余条目仍可正常比较。").arg(issues.size()));
    box.setDetailedText(lines.join(QLatin1Char('\n')));
    box.exec();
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
    const bool content = m_options.compareContents;
    if (m_fastContentAction)
        m_fastContentAction->setChecked(!content);
    if (m_crcContentAction)
        m_crcContentAction->setChecked(content && m_options.contentMode == ContentCompareMode::Crc);
    if (m_binaryContentAction) {
        m_binaryContentAction->setChecked(content
                                         && m_options.contentMode == ContentCompareMode::Binary);
    }
    if (m_rulesContentAction) {
        m_rulesContentAction->setChecked(content
                                        && m_options.contentMode == ContentCompareMode::Rules);
    }
    if (m_contentAction) {
        m_contentAction->setToolTip(QStringLiteral("当前：%1")
                                        .arg(contentModeDisplayName(content, m_options.contentMode)));
    }
}

void FolderComparePage::setContentMode(bool compareContents, ContentCompareMode mode)
{
    if (m_options.compareContents == compareContents
        && (!compareContents || m_options.contentMode == mode)) {
        updateContentActions();
        return;
    }
    m_options.compareContents = compareContents;
    if (compareContents)
        m_options.contentMode = mode;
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

    // 当前行即使没有显式选中也要保留，刷新后不丢失定位。
    if (tree->currentIndex().isValid()) {
        QString path = tree->currentIndex().data(kPathRole).toString();
        if (path.isEmpty()) {
            const FolderNode *node = nodeForIndex(tree->currentIndex());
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
    if (!m_options.includePatterns.isEmpty() || !m_options.excludePatterns.isEmpty()
        || !m_options.fileTypes.isEmpty())
        return true;
    return m_filterEnabled && !FolderCompareEngine::normalizedPattern(m_filterPattern).isEmpty();
}

bool FolderComparePage::nodeMatchesNameFilter(const FolderNode *node) const
{
    const bool isDir = (node->left.exists && node->left.isDir)
        || (!node->left.exists && node->right.exists && node->right.isDir);

    // 规则中的名称/类型过滤只作用于文件；文件夹保持可见以便继续浏览。
    // 例外：排除规则对文件夹同样生效，否则排除文件夹后它仍会显示。
    if (isDir) {
        if (!m_options.excludePatterns.isEmpty()
            && FolderCompareEngine::nameMatchesAnyPattern(node->name, m_options.excludePatterns)) {
            return false;
        }
        if (m_filterEnabled
            && !FolderCompareEngine::nameMatchesAnyPattern(
                node->name, QStringList{m_filterPattern})) {
            return false;
        }
        return true;
    }

    if (m_filterEnabled
        && !FolderCompareEngine::nameMatchesAnyPattern(node->name,
                                                       QStringList{m_filterPattern})) {
        return false;
    }
    if (!m_options.includePatterns.isEmpty()
        && !FolderCompareEngine::nameMatchesAnyPattern(node->name, m_options.includePatterns)) {
        return false;
    }
    if (!m_options.excludePatterns.isEmpty()
        && FolderCompareEngine::nameMatchesAnyPattern(node->name, m_options.excludePatterns)) {
        return false;
    }
    if (!m_options.fileTypes.isEmpty()
        && !FolderCompareEngine::typeMatchesFilter(node->name, m_options.fileTypes)) {
        return false;
    }
    return true;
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
    m_pendingViewState = QJsonObject();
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
    options.insert(QStringLiteral("includeSystem"), m_options.includeSystem);
    options.insert(QStringLiteral("compareContents"), m_options.compareContents);
    options.insert(QStringLiteral("contentMode"), contentCompareModeKey(m_options.contentMode));
    options.insert(QStringLiteral("sizeMode"), sizeModeKey(m_options.sizeMode));
    options.insert(QStringLiteral("sizeToleranceBytes"), m_options.sizeToleranceBytes);
    options.insert(QStringLiteral("recursive"), m_options.recursive);
    options.insert(QStringLiteral("maxDepth"), m_options.maxDepth);
    options.insert(QStringLiteral("includePatterns"),
                   QJsonArray::fromStringList(m_options.includePatterns));
    options.insert(QStringLiteral("excludePatterns"),
                   QJsonArray::fromStringList(m_options.excludePatterns));
    options.insert(QStringLiteral("fileTypes"),
                   QJsonArray::fromStringList(m_options.fileTypes));
    QStringList ignoredPaths;
    ignoredPaths.reserve(m_ignoredPaths.size());
    for (const QString &path : m_ignoredPaths)
        ignoredPaths.append(path);
    std::sort(ignoredPaths.begin(), ignoredPaths.end());
    options.insert(QStringLiteral("ignoredPaths"), QJsonArray::fromStringList(ignoredPaths));
    options.insert(QStringLiteral("syncScroll"), m_syncScrollEnabled);
    options.insert(QStringLiteral("syncSelection"), m_syncSelectionEnabled);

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

    const QJsonObject before = sessionOptions();
    m_options.compareTimestamps =
        options.value(QStringLiteral("compareTimestamps")).toBool(m_options.compareTimestamps);
    m_options.timestampToleranceSeconds =
        options.value(QStringLiteral("timestampToleranceSeconds"))
            .toInt(m_options.timestampToleranceSeconds);
    m_options.includeHidden =
        options.value(QStringLiteral("includeHidden")).toBool(m_options.includeHidden);
    m_options.includeSystem =
        options.value(QStringLiteral("includeSystem")).toBool(m_options.includeSystem);
    m_options.compareContents =
        options.value(QStringLiteral("compareContents")).toBool(m_options.compareContents);
    m_options.contentMode = contentCompareModeFromKey(
        options.value(QStringLiteral("contentMode")).toString(), m_options.contentMode);
    m_options.sizeMode = sizeModeFromKey(options.value(QStringLiteral("sizeMode")).toString(),
                                         m_options.sizeMode);
    m_options.sizeToleranceBytes =
        options.value(QStringLiteral("sizeToleranceBytes")).toInt(m_options.sizeToleranceBytes);
    m_options.recursive = options.value(QStringLiteral("recursive")).toBool(m_options.recursive);
    m_options.maxDepth = options.value(QStringLiteral("maxDepth")).toInt(m_options.maxDepth);

    const auto readStringList = [&options](const QString &key) {
        QStringList list;
        const QJsonArray array = options.value(key).toArray();
        for (const QJsonValue &value : array) {
            const QString item = value.toString();
            if (!item.isEmpty())
                list.append(item);
        }
        return list;
    };
    if (options.contains(QStringLiteral("includePatterns")))
        m_options.includePatterns = readStringList(QStringLiteral("includePatterns"));
    if (options.contains(QStringLiteral("excludePatterns")))
        m_options.excludePatterns = readStringList(QStringLiteral("excludePatterns"));
    if (options.contains(QStringLiteral("fileTypes")))
        m_options.fileTypes = readStringList(QStringLiteral("fileTypes"));
    if (options.contains(QStringLiteral("ignoredPaths"))) {
        m_ignoredPaths.clear();
        const QStringList ignored = readStringList(QStringLiteral("ignoredPaths"));
        for (const QString &path : ignored)
            m_ignoredPaths.insert(path);
    }

    m_syncScrollEnabled =
        options.value(QStringLiteral("syncScroll")).toBool(m_syncScrollEnabled);
    m_syncSelectionEnabled =
        options.value(QStringLiteral("syncSelection")).toBool(m_syncSelectionEnabled);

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
    updateSyncActions();

    // 恢复会话时页面已按默认值比较过一次，这里避免选项没变也重扫一遍。
    const QJsonObject after = sessionOptions();
    if (after == before)
        return;

    // 只影响呈现的字段（过滤/排序/同步/忽略项）不必重新扫描目录。
    QJsonObject beforeScan = before;
    QJsonObject afterScan = after;
    const QStringList visualKeys = {
        QStringLiteral("statusFilter"),  QStringLiteral("sortColumn"),
        QStringLiteral("sortOrder"),     QStringLiteral("filterEnabled"),
        QStringLiteral("filterPattern"), QStringLiteral("syncScroll"),
        QStringLiteral("syncSelection"), QStringLiteral("ignoredPaths")};
    for (const QString &key : visualKeys) {
        beforeScan.remove(key);
        afterScan.remove(key);
    }
    if (beforeScan == afterScan) {
        if (!m_scanRunning)
            rebuildModels();
        return;
    }
    runCompare(true);
}

void FolderComparePage::setCompareOptions(const FolderCompareOptions &options)
{
    m_options = options;
    m_engine.clearCache();
    updateContentActions();
    updateFilterState();
    updateSyncActions();
    runCompare(true);
}

void FolderComparePage::updateSyncActions()
{
    if (m_syncScrollAction) {
        const QSignalBlocker blocker(m_syncScrollAction);
        m_syncScrollAction->setChecked(m_syncScrollEnabled);
    }
    if (m_syncSelectionAction) {
        const QSignalBlocker blocker(m_syncSelectionAction);
        m_syncSelectionAction->setChecked(m_syncSelectionEnabled);
    }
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
    // 扫描可能还没结束（大目录），此时模型为空，直接应用会把滚动位置夹到 0、
    // 也找不到当前条目；先记住状态，等 completeScan 建好模型后再应用。
    if (m_scanRunning) {
        m_pendingViewState = state;
        return;
    }
    applyViewStateNow(state);
}

void FolderComparePage::applyViewStateNow(const QJsonObject &state)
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

    const QString current = state.value(QStringLiteral("current")).toString();
    if (!current.isEmpty()) {
        const QModelIndex leftIndex = indexByPath(current, true);
        if (leftIndex.isValid()) {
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
    }

    // 滚动位置最后写入：scrollTo 当前条目会改变滚动条，放在前面会被它覆盖。
    m_syncingScroll = true;
    m_leftTree->verticalScrollBar()->setValue(
        state.value(QStringLiteral("leftScroll")).toInt(0));
    m_rightTree->verticalScrollBar()->setValue(
        state.value(QStringLiteral("rightScroll")).toInt(0));
    m_syncingScroll = false;
}

void FolderComparePage::showRulesDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("文件夹比较规则"));
    dialog.setMinimumWidth(460);
    dialog.resize(480, dialog.sizeHint().height());

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto makeForm = [](QGroupBox *group) {
        auto *form = new QFormLayout(group);
        form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
        form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
        form->setHorizontalSpacing(8);
        form->setVerticalSpacing(6);
        return form;
    };

    auto *nameGroup = new QGroupBox(QStringLiteral("名称与类型"), &dialog);
    QFormLayout *nameForm = makeForm(nameGroup);
    auto *includeEdit = new QLineEdit(editTextFromList(m_options.includePatterns), nameGroup);
    includeEdit->setPlaceholderText(QStringLiteral("例如 *.cpp;*.h;readme*，留空表示全部"));
    includeEdit->setToolTip(QStringLiteral("支持通配符 * 与 ?，多项用分号分隔"));
    nameForm->addRow(QStringLiteral("包含"), includeEdit);

    auto *excludeEdit = new QLineEdit(editTextFromList(m_options.excludePatterns), nameGroup);
    excludeEdit->setPlaceholderText(QStringLiteral("例如 *.tmp;*.bak;.git"));
    nameForm->addRow(QStringLiteral("排除"), excludeEdit);

    auto *typeEdit = new QLineEdit(editTextFromList(m_options.fileTypes), nameGroup);
    typeEdit->setPlaceholderText(QStringLiteral("例如 cpp;h;lua，留空表示全部"));
    typeEdit->setToolTip(QStringLiteral("按扩展名过滤文件；文件夹始终显示"));
    nameForm->addRow(QStringLiteral("文件类型"), typeEdit);
    layout->addWidget(nameGroup);

    auto *timeGroup = new QGroupBox(QStringLiteral("时间"), &dialog);
    QFormLayout *timeForm = makeForm(timeGroup);
    auto *timestamps = new QCheckBox(QStringLiteral("比较时间戳"), timeGroup);
    timestamps->setChecked(m_options.compareTimestamps);
    timeForm->addRow(QString(), timestamps);

    auto *tolerance = new QSpinBox(timeGroup);
    tolerance->setRange(0, 86400);
    tolerance->setSuffix(QStringLiteral(" 秒"));
    tolerance->setValue(m_options.timestampToleranceSeconds);
    timeForm->addRow(QStringLiteral("时间容差"), tolerance);
    layout->addWidget(timeGroup);

    auto *sizeGroup = new QGroupBox(QStringLiteral("大小"), &dialog);
    QFormLayout *sizeForm = makeForm(sizeGroup);
    auto *sizeModeCombo = new QComboBox(sizeGroup);
    sizeModeCombo->addItem(QStringLiteral("精确比较大小"), int(SizeCompareMode::Compare));
    sizeModeCombo->addItem(QStringLiteral("忽略大小"), int(SizeCompareMode::Ignore));
    sizeModeCombo->addItem(QStringLiteral("允许差值"), int(SizeCompareMode::Tolerance));
    sizeModeCombo->setCurrentIndex(sizeModeCombo->findData(int(m_options.sizeMode)));
    sizeForm->addRow(QStringLiteral("比较方式"), sizeModeCombo);

    auto *sizeTolerance = new QSpinBox(sizeGroup);
    sizeTolerance->setRange(0, 1024 * 1024 * 1024);
    sizeTolerance->setSingleStep(1024);
    sizeTolerance->setSuffix(QStringLiteral(" 字节"));
    sizeTolerance->setValue(m_options.sizeToleranceBytes);
    sizeForm->addRow(QStringLiteral("大小容差"), sizeTolerance);
    sizeTolerance->setEnabled(m_options.sizeMode == SizeCompareMode::Tolerance);
    connect(sizeModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), sizeTolerance,
            [sizeModeCombo, sizeTolerance](int) {
                sizeTolerance->setEnabled(sizeModeCombo->currentData().toInt()
                                          == int(SizeCompareMode::Tolerance));
            });
    layout->addWidget(sizeGroup);

    auto *scopeGroup = new QGroupBox(QStringLiteral("范围"), &dialog);
    QFormLayout *scopeForm = makeForm(scopeGroup);

    auto *system = new QCheckBox(QStringLiteral("包含系统文件"), scopeGroup);
    system->setChecked(m_options.includeSystem);
    scopeForm->addRow(QString(), system);

    auto *recursive = new QCheckBox(QStringLiteral("包含子文件夹"), scopeGroup);
    recursive->setChecked(m_options.recursive);
    scopeForm->addRow(QString(), recursive);

    auto *depth = new QSpinBox(scopeGroup);
    depth->setRange(0, 64);
    depth->setSpecialValueText(QStringLiteral("不限"));
    depth->setValue(m_options.maxDepth);
    scopeForm->addRow(QStringLiteral("最大深度"), depth);
    depth->setEnabled(m_options.recursive);
    connect(recursive, &QCheckBox::toggled, depth, &QWidget::setEnabled);
    layout->addWidget(scopeGroup);

    layout->addStretch(1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    m_options.compareTimestamps = timestamps->isChecked();
    m_options.timestampToleranceSeconds = tolerance->value();
    m_options.includeSystem = system->isChecked();
    m_options.sizeMode = SizeCompareMode(sizeModeCombo->currentData().toInt());
    m_options.sizeToleranceBytes = sizeTolerance->value();
    m_options.recursive = recursive->isChecked();
    m_options.maxDepth = depth->value();
    m_options.includePatterns = listFromEditText(includeEdit->text());
    m_options.excludePatterns = listFromEditText(excludeEdit->text());
    m_options.fileTypes = listFromEditText(typeEdit->text());

    m_engine.clearCache();
    updateContentActions();
    refreshCompare();
}

void FolderComparePage::showCompareContentsDialog()
{
    QSettings defaultSettings;
    defaultSettings.beginGroup(QStringLiteral("defaults"));
    const bool showResultDefault =
        defaultSettings.value(QStringLiteral("compareContentsShowResult"), false).toBool();
    defaultSettings.endGroup();

    ContentStats leftStats;
    ContentStats rightStats;
    const QStringList selected = captureSelection().paths;
    if (selected.isEmpty() && m_engine.root()) {
        // 没有选中具体条目时按整个比较范围统计，与参考图画出的两侧总数一致。
        accumulateContentStats(m_engine.root(), true, &leftStats);
        accumulateContentStats(m_engine.root(), false, &rightStats);
    }
    for (const QString &path : selected) {
        const FolderNode *node = m_nodeByPath.value(path);
        accumulateContentStats(node, true, &leftStats);
        accumulateContentStats(node, false, &rightStats);
    }

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("compareContentsDialog"));
    dialog.setWindowTitle(QStringLiteral("比较内容"));
    dialog.setModal(true);
    dialog.setFixedWidth(604);

    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // —— 选择内容 ——
    auto *chooseSection = new QWidget(&dialog);
    auto *chooseLayout = new QVBoxLayout(chooseSection);
    chooseLayout->setContentsMargins(14, 14, 14, 0);
    chooseLayout->setSpacing(0);

    auto *chooseLabel = new QLabel(QStringLiteral("选择内容："), chooseSection);
    chooseLabel->setObjectName(QStringLiteral("chooseLabel"));
    chooseLayout->addWidget(chooseLabel);

    auto *statsRow = new QHBoxLayout;
    statsRow->setContentsMargins(0, 10, 0, 0);
    statsRow->setSpacing(0);
    statsRow->addWidget(createStatsBlock(chooseSection, leftStats, QStringLiteral("left")), 0,
                        Qt::AlignVCenter);
    statsRow->addStretch(1);
    statsRow->addWidget(new ContentsGraphic(chooseSection), 0, Qt::AlignTop);
    statsRow->addStretch(1);
    statsRow->addWidget(createStatsBlock(chooseSection, rightStats, QStringLiteral("right")), 0,
                        Qt::AlignVCenter);
    chooseLayout->addLayout(statsRow);
    chooseLayout->addSpacing(47);
    root->addWidget(chooseSection);
    root->addWidget(createSeparator(&dialog, true));

    // —— 操作 ——
    auto *operationSection = new QWidget(&dialog);
    auto *opLayout = new QVBoxLayout(operationSection);
    opLayout->setContentsMargins(14, 18, 14, 16);
    opLayout->setSpacing(0);

    auto *opTitle = new QLabel(QStringLiteral("操作："), operationSection);
    opTitle->setObjectName(QStringLiteral("operationLabel"));
    opLayout->addWidget(opTitle);
    opLayout->addSpacing(9);

    auto *opHint = new QLabel(QStringLiteral("比较选择文件、文件夹的内容。"), operationSection);
    opHint->setObjectName(QStringLiteral("operationHint"));
    opLayout->addWidget(opHint);
    opLayout->addSpacing(12);

    auto *radioCrc = new QRadioButton(QStringLiteral("CRC 比较"), operationSection);
    radioCrc->setObjectName(QStringLiteral("radioCrc"));
    auto *radioBinary = new QRadioButton(QStringLiteral("二进制比较(&N)"), operationSection);
    radioBinary->setObjectName(QStringLiteral("radioBinary"));
    auto *radioRules = new QRadioButton(QStringLiteral("基于规则的比较(&U)"), operationSection);
    radioRules->setObjectName(QStringLiteral("radioRules"));
    // 默认第一项；若当前会话已在按内容比较，则回显当前方式。
    if (m_options.compareContents) {
        radioCrc->setChecked(m_options.contentMode == ContentCompareMode::Crc);
        radioBinary->setChecked(m_options.contentMode == ContentCompareMode::Binary);
        radioRules->setChecked(m_options.contentMode == ContentCompareMode::Rules);
    }
    if (!radioCrc->isChecked() && !radioBinary->isChecked() && !radioRules->isChecked())
        radioCrc->setChecked(true);
    opLayout->addWidget(radioCrc);
    opLayout->addSpacing(8);
    opLayout->addWidget(radioBinary);
    opLayout->addSpacing(8);
    opLayout->addWidget(radioRules);
    opLayout->addSpacing(15);

    auto *showResult = new QCheckBox(QStringLiteral("显示结果对话框(&T)"), operationSection);
    showResult->setObjectName(QStringLiteral("checkShowResult"));
    showResult->setChecked(showResultDefault);
    opLayout->addWidget(showResult);
    root->addWidget(operationSection);
    root->addWidget(createSeparator(&dialog, true));

    // —— 过滤 ——
    auto *filterSection = new QWidget(&dialog);
    auto *filterLayout = new QVBoxLayout(filterSection);
    filterLayout->setContentsMargins(14, 12, 14, 0);
    filterLayout->setSpacing(0);

    auto *filterTitle = new QLabel(QStringLiteral("过滤："), filterSection);
    filterTitle->setObjectName(QStringLiteral("filterLabel"));
    filterLayout->addWidget(filterTitle);
    filterLayout->addSpacing(12);

    auto *hintRow = new QHBoxLayout;
    hintRow->setSpacing(0);
    auto *funnelLabel = new QLabel(filterSection);
    funnelLabel->setObjectName(QStringLiteral("filterFunnel"));
    funnelLabel->setPixmap(makeIcon(IconKind::Funnel).pixmap(16, 16));
    funnelLabel->setFixedSize(16, 16);
    auto *filterHint =
        new QLabel(QStringLiteral("选择的文件夹包含被显示或文件过滤隐藏的项目。"), filterSection);
    filterHint->setObjectName(QStringLiteral("filterHint"));
    hintRow->addSpacing(6);
    hintRow->addWidget(funnelLabel, 0, Qt::AlignVCenter);
    hintRow->addSpacing(15);
    hintRow->addWidget(filterHint, 1, Qt::AlignVCenter);
    filterLayout->addLayout(hintRow);
    filterLayout->addSpacing(22);

    auto *hiddenRow = new QHBoxLayout;
    hiddenRow->setSpacing(0);
    hiddenRow->addSpacing(36);
    auto *includeHidden =
        new QCheckBox(QStringLiteral("在操作中包含隐藏的项目(&I)"), filterSection);
    includeHidden->setObjectName(QStringLiteral("checkIncludeHidden"));
    includeHidden->setChecked(m_options.includeHidden);
    hiddenRow->addWidget(includeHidden, 0, Qt::AlignVCenter);
    hiddenRow->addStretch(1);
    auto *rulesButton = new QToolButton(filterSection);
    rulesButton->setObjectName(QStringLiteral("filterRulesButton"));
    rulesButton->setIcon(makeIcon(IconKind::FilterList));
    rulesButton->setIconSize(QSize(26, 26));
    rulesButton->setFixedSize(33, 31);
    rulesButton->setToolTip(QStringLiteral("过滤规则…"));
    connect(rulesButton, &QToolButton::clicked, this, [this]() {
        // 过滤按钮打开现有的规则对话框，规则关闭后立即重算。
        showRulesDialog();
    });
    hiddenRow->addWidget(rulesButton, 0, Qt::AlignVCenter);
    filterLayout->addLayout(hiddenRow);
    root->addWidget(filterSection);
    root->addStretch(1);

    // —— 按钮 ——
    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(13, 0, 13, 14);
    buttonRow->setSpacing(13);
    buttonRow->addStretch(1);
    auto *startButton = new QPushButton(QStringLiteral("开始(&S)"), &dialog);
    startButton->setObjectName(QStringLiteral("startButton"));
    startButton->setDefault(true);
    startButton->setMinimumSize(110, 34);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), &dialog);
    cancelButton->setObjectName(QStringLiteral("cancelButton"));
    cancelButton->setMinimumSize(110, 34);
    buttonRow->addWidget(startButton);
    buttonRow->addWidget(cancelButton);
    root->addLayout(buttonRow);
    root->addWidget(createSeparator(&dialog, false));

    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(13, 6, 14, 8);
    bottomRow->setSpacing(0);
    auto *dontShowAgain = new QCheckBox(QStringLiteral("不再显示(&D)"), &dialog);
    dontShowAgain->setObjectName(QStringLiteral("checkDontShowAgain"));
    bottomRow->addWidget(dontShowAgain);
    bottomRow->addStretch(1);
    root->addLayout(bottomRow);

    dialog.adjustSize();
    dialog.resize(604, qMax(666, dialog.sizeHint().height()));

    connect(startButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);

    // 取消：不写任何选项，未提交的修改全部丢弃。
    if (dialog.exec() != QDialog::Accepted)
        return;

    ContentCompareMode mode = ContentCompareMode::Crc;
    if (radioBinary->isChecked())
        mode = ContentCompareMode::Binary;
    else if (radioRules->isChecked())
        mode = ContentCompareMode::Rules;

    QSettings settings;
    settings.beginGroup(QStringLiteral("defaults"));
    settings.setValue(QStringLiteral("compareContentsShowResult"), showResult->isChecked());
    settings.setValue(QStringLiteral("compareContentsSkip"), dontShowAgain->isChecked());
    settings.setValue(QStringLiteral("compareContentsMode"), contentCompareModeKey(mode));
    settings.setValue(QStringLiteral("compareContentsIncludeHidden"), includeHidden->isChecked());
    settings.endGroup();
    settings.sync();

    applyContentCompareOptions(mode, includeHidden->isChecked(), showResult->isChecked());
}

void FolderComparePage::applyContentCompareOptions(ContentCompareMode mode, bool includeHidden,
                                                    bool showResult)
{
    const bool hiddenChanged = m_options.includeHidden != includeHidden;
    m_options.compareContents = true;
    m_options.contentMode = mode;
    m_options.includeHidden = includeHidden;
    if (hiddenChanged)
        m_engine.clearCache();
    updateContentActions();
    m_pendingResultDialog = showResult;
    refreshCompare();
    emit stateChanged();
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
    transferPathsToSide(paths, leftTarget, false);
}

void FolderComparePage::transferPathsToSide(const QStringList &paths, bool leftTarget,
                                            bool moveSource)
{
    const QString actionName = moveSource ? QStringLiteral("移动") : QStringLiteral("复制");
    const QString targetRoot = leftTarget ? m_leftPath : m_rightPath;
    if (targetRoot.isEmpty()) {
        QMessageBox::information(this, actionName,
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
        QMessageBox::information(this, actionName,
                                 QStringLiteral("所选条目在%1不存在，无法%2。")
                                     .arg(leftTarget ? QStringLiteral("右侧")
                                                     : QStringLiteral("左侧"))
                                     .arg(actionName));
        return;
    }

    const QString sourceName = leftTarget ? QStringLiteral("右侧") : QStringLiteral("左侧");
    const QString targetName = leftTarget ? QStringLiteral("左侧") : QStringLiteral("右侧");
    QString question = QStringLiteral("将%1选中的 %2 项%3到%4？")
                           .arg(sourceName)
                           .arg(jobs.size())
                           .arg(actionName, targetName);
    if (!skipped.isEmpty())
        question += QStringLiteral("\n其中 %1 项在%2不存在，将跳过。").arg(skipped.size()).arg(sourceName);
    if (moveSource)
        question += QStringLiteral("\n移动成功后源条目会被删除。");
    question += QStringLiteral("\n目标位置已存在的文件会被覆盖。");

    if (QMessageBox::question(this, actionName, question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    int done = 0;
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
        if (!copyRecursively(job.source, targetPath, &error)) {
            failures.append(error.isEmpty() ? job.relative : error);
            continue;
        }
        if (moveSource) {
            const QFileInfo info(job.source);
            const bool removed = (info.isDir() && !info.isSymbolicLink())
                ? QDir(job.source).removeRecursively()
                : QFile::remove(job.source);
            if (!removed) {
                failures.append(QStringLiteral("%1：已复制但无法删除源条目").arg(job.relative));
                continue;
            }
        }
        ++done;
    }

    refreshCompare();

    if (!failures.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("%1完成").arg(actionName),
                             QStringLiteral("已%1 %2 项，失败 %3 项：\n\n%4")
                                 .arg(actionName)
                                 .arg(done)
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

FolderComparePage::SelectionSnapshot FolderComparePage::captureSelection() const
{
    SelectionSnapshot snapshot;
    if (!m_leftTree || !m_rightTree)
        return snapshot;

    const auto collect = [this](QTreeView *tree, QStringList *paths) {
        if (!tree || !tree->selectionModel())
            return 0;
        const QModelIndexList rows = tree->selectionModel()->selectedRows(0);
        for (const QModelIndex &index : rows) {
            QString path = index.data(kPathRole).toString();
            if (path.isEmpty())
                path = relativePathForNode(nodeForIndex(index));
            if (!path.isEmpty() && !paths->contains(path))
                paths->append(path);
        }
        // 当前行未显式选中时同样计入，与工具栏既有操作的语义保持一致。
        const QModelIndex currentIndex = tree->currentIndex();
        if (currentIndex.isValid()) {
            QString path = currentIndex.data(kPathRole).toString();
            if (path.isEmpty())
                path = relativePathForNode(nodeForIndex(currentIndex));
            if (!path.isEmpty() && !paths->contains(path))
                paths->append(path);
        }
        return int(rows.size());
    };

    const int leftRows = collect(m_leftTree, &snapshot.leftPaths);
    const int rightRows = collect(m_rightTree, &snapshot.rightPaths);
    // 多选只由显式选中的行数决定；一侧 1 行 + 另一侧 1 行属于跨两侧多选。
    // 仅“当前行”被自动计入时仍视为单选，避免同步关闭时误判。
    snapshot.multi = (leftRows + rightRows) > 1;

    for (const QString &path : snapshot.leftPaths)
        snapshot.paths.append(path);
    for (const QString &path : snapshot.rightPaths) {
        if (!snapshot.paths.contains(path))
            snapshot.paths.append(path);
    }

    for (const QString &path : snapshot.paths) {
        const FolderNode *node = m_nodeByPath.value(path);
        if (!node)
            continue;
        ++snapshot.total;
        const FolderEntry &active = m_leftActive ? node->left : node->right;
        const FolderEntry &other = m_leftActive ? node->right : node->left;
        if (node->left.exists) {
            snapshot.hasLeft = true;
            snapshot.hasFile = snapshot.hasFile || !node->left.isDir;
        }
        if (node->right.exists) {
            snapshot.hasRight = true;
            snapshot.hasFile = snapshot.hasFile || !node->right.isDir;
        }
        if ((node->left.exists && node->left.isDir) || (node->right.exists && node->right.isDir))
            snapshot.hasDir = true;
        if ((node->left.exists && !node->left.isDir) || (node->right.exists && !node->right.isDir))
            ++snapshot.filesAnySide;
        if (active.exists) {
            ++snapshot.existingOnActive;
            if (active.isDir)
                ++snapshot.dirsOnActive;
            else
                ++snapshot.filesOnActive;
        }
        if (other.exists)
            ++snapshot.existingOnOther;
    }
    return snapshot;
}

const FolderNode *FolderComparePage::currentActiveNode() const
{
    QTreeView *tree = m_leftActive ? m_leftTree : m_rightTree;
    return nodeForIndex(tree ? tree->currentIndex() : QModelIndex());
}

const FolderEntry *FolderComparePage::activeEntryFor(const FolderNode *node) const
{
    if (!node)
        return nullptr;
    const FolderEntry &entry = m_leftActive ? node->left : node->right;
    return entry.exists ? &entry : nullptr;
}

void FolderComparePage::showContextMenu(QTreeView *tree, bool leftSide, const QPoint &pos)
{
    if (!tree || !m_leftTree || !m_rightTree)
        return;

    const QModelIndex index = tree->indexAt(pos);
    if (index.isValid()) {
        setActiveSide(leftSide);
        QItemSelectionModel *selectionModel = tree->selectionModel();
        // 右键落在已选中的行上时保留多选；落在未选中的行上才改为单选该行。
        if (!selectionModel->isSelected(index)) {
            tree->clearSelection();
            QItemSelection selection;
            selection.select(index, index.sibling(index.row(), 2));
            selectionModel->select(selection,
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        }
        selectionModel->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    }

    const SelectionSnapshot snapshot = captureSelection();
    const bool single = !snapshot.multi;
    const bool leftActive = m_leftActive;
    const FolderNode *current = currentActiveNode();
    const FolderEntry *activeEntry = activeEntryFor(current);
    const FolderEntry *otherEntry = current ? (leftActive ? &current->right : &current->left)
                                            : nullptr;
    const bool otherEntryExists = otherEntry && otherEntry->exists;
    const QString targetWord = leftActive ? QStringLiteral("右边") : QStringLiteral("左边");
    const bool targetRootReady = !(leftActive ? m_rightPath : m_leftPath).isEmpty();
    const bool activeRootReady = !(leftActive ? m_leftPath : m_rightPath).isEmpty();
    const QStringList selectedPathsForAction = snapshot.paths;

    bool allIgnored = !selectedPathsForAction.isEmpty();
    for (const QString &path : selectedPathsForAction) {
        if (!m_ignoredPaths.contains(path)) {
            allIgnored = false;
            break;
        }
    }

    QMenu menu(this);

    // —— 打开与视图（单选特有项在前） ——
    if (single) {
        QAction *openFolderAction = menu.addAction(QStringLiteral("打开文件夹"));
        QFont boldFont = openFolderAction->font();
        boldFont.setBold(true);
        openFolderAction->setFont(boldFont);
        openFolderAction->setEnabled(activeEntry != nullptr);
        connect(openFolderAction, &QAction::triggered, this,
                &FolderComparePage::openFolderForSelection);
        menu.setDefaultAction(openFolderAction);
    }

    QAction *expandAction = menu.addAction(QStringLiteral("打开子文件夹"));
    expandAction->setEnabled(snapshot.hasDir);
    connect(expandAction, &QAction::triggered, this,
            [this]() { expandSelectedFolders(true); });

    QAction *collapseAction = menu.addAction(QStringLiteral("关闭子文件夹"));
    collapseAction->setEnabled(snapshot.hasDir);
    connect(collapseAction, &QAction::triggered, this,
            [this]() { expandSelectedFolders(false); });

    if (single) {
        QAction *baseAction = menu.addAction(QStringLiteral("设为基点文件夹(B)"));
        baseAction->setEnabled(activeEntry && activeEntry->isDir);
        connect(baseAction, &QAction::triggered, this,
                [this]() { setSelectionAsBaseFolder(false); });

        QAction *otherBaseAction = menu.addAction(QStringLiteral("在另一边设为基点(H)"));
        otherBaseAction->setEnabled(activeEntry && activeEntry->isDir && otherEntryExists
                                    && otherEntry->isDir);
        connect(otherBaseAction, &QAction::triggered, this,
                [this]() { setSelectionAsBaseFolder(true); });
    }

    QAction *newViewAction = menu.addAction(QStringLiteral("在新视图中打开(O)"));
    newViewAction->setEnabled(activeEntry != nullptr);
    connect(newViewAction, &QAction::triggered, this,
            &FolderComparePage::openSelectionInNewView);

    QMenu *openWithMenu = menu.addMenu(QStringLiteral("打开方式(W)"));
    openWithMenu->setEnabled(activeEntry != nullptr);
    QAction *openDefaultAction = openWithMenu->addAction(QStringLiteral("用默认程序打开"));
    connect(openDefaultAction, &QAction::triggered, this,
            [this]() { openSelectionWithProgram(QStringLiteral("default")); });
#ifdef Q_OS_WIN
    QAction *openNotepadAction = openWithMenu->addAction(QStringLiteral("用记事本打开"));
    connect(openNotepadAction, &QAction::triggered, this,
            [this]() { openSelectionWithProgram(QStringLiteral("notepad")); });
    QAction *openChooseAction = openWithMenu->addAction(QStringLiteral("选择其他程序…"));
    connect(openChooseAction, &QAction::triggered, this,
            [this]() { openSelectionWithProgram(QStringLiteral("choose")); });
#else
    openWithMenu->addAction(QStringLiteral("用记事本打开"))->setEnabled(false);
    openWithMenu->addAction(QStringLiteral("选择其他程序…"))->setEnabled(false);
#endif

    if (single) {
        m_comparePairAction->setEnabled(snapshot.hasFile);
        menu.addAction(m_comparePairAction);

        m_alignPairAction->setEnabled(otherEntryExists);
        menu.addAction(m_alignPairAction);
    }

    menu.addSeparator();

    // —— 比较内容与复制/移动 ——
    QAction *contentAction = menu.addAction(makeIcon(IconKind::CompareContent),
                                            QStringLiteral("比较内容(C)..."));
    contentAction->setEnabled(snapshot.filesAnySide > 0);
    connect(contentAction, &QAction::triggered, this,
            &FolderComparePage::compareContentsForSelection);

    m_copyToOtherSideAction->setText(QStringLiteral("复制到%1(Y)...").arg(targetWord));
    m_copyToOtherSideAction->setEnabled(snapshot.existingOnActive > 0 && targetRootReady);
    menu.addAction(m_copyToOtherSideAction);

    QAction *moveAction = menu.addAction(makeIcon(IconKind::MoveSide),
                                         QStringLiteral("移到%1(M)...").arg(targetWord));
    moveAction->setEnabled(snapshot.existingOnActive > 0 && targetRootReady);
    connect(moveAction, &QAction::triggered, this,
            [this, leftActive, selectedPathsForAction]() {
                transferPathsToSide(selectedPathsForAction, !leftActive, true);
            });

    QAction *copyToFolderAction = menu.addAction(makeIcon(IconKind::CopyFolder),
                                                 QStringLiteral("复制到文件夹(F)..."));
    copyToFolderAction->setEnabled(snapshot.existingOnActive > 0);
    connect(copyToFolderAction, &QAction::triggered, this,
            [this]() { transferSelectionToFolder(false); });

    QAction *moveToFolderAction = menu.addAction(makeIcon(IconKind::MoveFolder),
                                                 QStringLiteral("移到文件夹(V)..."));
    moveToFolderAction->setEnabled(snapshot.existingOnActive > 0);
    connect(moveToFolderAction, &QAction::triggered, this,
            [this]() { transferSelectionToFolder(true); });

    menu.addSeparator();

    // —— 删除、属性、接触 ——
    QAction *deleteAction = menu.addAction(makeIcon(IconKind::Remove),
                                           QStringLiteral("删除(D)..."));
    deleteAction->setEnabled(snapshot.existingOnActive > 0);
    connect(deleteAction, &QAction::triggered, this, &FolderComparePage::deleteSelection);

    QAction *propertiesAction = menu.addAction(QStringLiteral("属性(A)..."));
    propertiesAction->setEnabled(!selectedPathsForAction.isEmpty());
    connect(propertiesAction, &QAction::triggered, this,
            &FolderComparePage::showPropertiesForSelection);

    QAction *touchAction = menu.addAction(makeIcon(IconKind::Clock),
                                          QStringLiteral("接触(T)..."));
    touchAction->setEnabled(snapshot.filesOnActive > 0);
    connect(touchAction, &QAction::triggered, this, &FolderComparePage::touchSelection);

    menu.addSeparator();

    // —— 排除、新建、复制名称、已忽略 ——
    QAction *excludeAction = menu.addAction(QStringLiteral("排除(E)"));
    excludeAction->setEnabled(!selectedPathsForAction.isEmpty());
    connect(excludeAction, &QAction::triggered, this, &FolderComparePage::excludeSelection);

    // 与截图一致：多选时新建文件夹禁用（一次只能建一个）。
    m_newFolderShortcutAction->setEnabled(single && activeRootReady);
    menu.addAction(m_newFolderShortcutAction);

    QAction *copyNamesAction = menu.addAction(QStringLiteral("复制文件名(I)"));
    copyNamesAction->setEnabled(!selectedPathsForAction.isEmpty());
    connect(copyNamesAction, &QAction::triggered, this,
            &FolderComparePage::copySelectionNamesToClipboard);

    QAction *ignoredAction = menu.addAction(QStringLiteral("已忽略(G)"));
    ignoredAction->setCheckable(true);
    ignoredAction->setChecked(allIgnored);
    ignoredAction->setEnabled(!selectedPathsForAction.isEmpty());
    connect(ignoredAction, &QAction::toggled, this,
            [this](bool checked) { setSelectionIgnored(checked); });

    menu.addSeparator();

    menu.addAction(m_refreshSelectionAction);

    menu.addSeparator();

    // —— 同步与资源管理器子菜单 ——
    QMenu *syncMenu = menu.addMenu(QStringLiteral("同步(Z)"));
    QAction *syncScrollAction = syncMenu->addAction(QStringLiteral("同步滚动"));
    syncScrollAction->setCheckable(true);
    syncScrollAction->setChecked(m_syncScrollEnabled);
    connect(syncScrollAction, &QAction::toggled, this,
            [this](bool checked) { setSyncScrollEnabled(checked); });
    QAction *syncSelectionAction = syncMenu->addAction(QStringLiteral("同步选中"));
    syncSelectionAction->setCheckable(true);
    syncSelectionAction->setChecked(m_syncSelectionEnabled);
    connect(syncSelectionAction, &QAction::toggled, this,
            [this](bool checked) { setSyncSelectionEnabled(checked); });
    syncMenu->addSeparator();
    syncMenu->addAction(QStringLiteral("立即对齐两侧位置"), this,
                        [this]() { alignScrollAndSelection(); });

    menu.addSeparator();

    QMenu *explorerMenu = menu.addMenu(QStringLiteral("资源管理器(X)"));
    QAction *revealAction = explorerMenu->addAction(QStringLiteral("打开所在文件夹"));
    revealAction->setEnabled(activeEntry != nullptr);
    connect(revealAction, &QAction::triggered, this,
            [this]() { openSelectedEntry(true, false); });
    QAction *copyFullPathAction = explorerMenu->addAction(QStringLiteral("复制完整路径"));
    copyFullPathAction->setEnabled(snapshot.existingOnActive > 0);
    connect(copyFullPathAction, &QAction::triggered, this,
            [this]() { copySelectionPathsToClipboard(true); });
    QAction *copyRelativePathAction = explorerMenu->addAction(QStringLiteral("复制相对路径"));
    copyRelativePathAction->setEnabled(!selectedPathsForAction.isEmpty());
    connect(copyRelativePathAction, &QAction::triggered, this,
            [this]() { copySelectionPathsToClipboard(false); });

    menu.exec(tree->viewport()->mapToGlobal(pos));
}

void FolderComparePage::openFolderForSelection()
{
    const FolderEntry *entry = activeEntryFor(currentActiveNode());
    if (!entry) {
        QMessageBox::information(this, QStringLiteral("打开文件夹"),
                                 QStringLiteral("当前侧没有可打开的条目。"));
        return;
    }

    if (entry->isDir) {
        // 目录：以该目录作为活动侧根目录继续比较。
        navigateSide(m_leftActive, entry->path);
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(entry->path).absolutePath()));
}

void FolderComparePage::expandSelectedFolders(bool expand)
{
    const QStringList paths = captureSelection().paths;
    if (paths.isEmpty())
        return;

    bool changed = false;
    m_syncingExpansion = true;
    for (const QString &path : paths) {
        const FolderNode *node = m_nodeByPath.value(path);
        if (!node)
            continue;
        const bool isDir = (node->left.exists && node->left.isDir)
            || (node->right.exists && node->right.isDir);
        if (!isDir)
            continue;

        const QModelIndex leftIndex = indexByPath(path, true);
        if (leftIndex.isValid())
            m_leftTree->setExpanded(leftIndex, expand);
        const QModelIndex rightIndex = indexByPath(path, false);
        if (rightIndex.isValid())
            m_rightTree->setExpanded(rightIndex, expand);

        if (expand)
            m_expandedPaths.insert(path);
        else
            m_expandedPaths.remove(path);
        changed = true;
    }
    m_syncingExpansion = false;

    if (changed)
        emit stateChanged();
}

void FolderComparePage::setSelectionAsBaseFolder(bool otherSide)
{
    const FolderNode *node = currentActiveNode();
    const FolderEntry *entry = activeEntryFor(node);
    if (!entry || !entry->isDir) {
        QMessageBox::information(this, QStringLiteral("设为基点文件夹"),
                                 QStringLiteral("请选择一个文件夹条目。"));
        return;
    }

    if (!otherSide) {
        navigateSide(m_leftActive, entry->path);
        return;
    }

    const QString otherRootPath = m_leftActive ? m_rightPath : m_leftPath;
    if (otherRootPath.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("在另一边设为基点"),
                                 QStringLiteral("请先为另一侧选择文件夹。"));
        return;
    }
    const QString relative = relativePathForNode(node);
    const QString candidate = relative.isEmpty() ? otherRootPath
                                                 : QDir(otherRootPath).filePath(relative);
    if (!QFileInfo(candidate).isDir()) {
        QMessageBox::information(
            this, QStringLiteral("在另一边设为基点"),
            QStringLiteral("另一侧没有对应文件夹：%1").arg(QDir::toNativeSeparators(candidate)));
        return;
    }
    navigateSide(!m_leftActive, candidate);
}

void FolderComparePage::openSelectionInNewView()
{
    const FolderNode *node = currentActiveNode();
    const FolderEntry *entry = activeEntryFor(node);
    if (!entry) {
        QMessageBox::information(this, QStringLiteral("在新视图中打开"),
                                 QStringLiteral("当前侧没有可打开的条目。"));
        return;
    }

    QString activeRoot;
    QString relative = relativePathForNode(node);
    if (entry->isDir) {
        activeRoot = entry->path;
    } else {
        activeRoot = QFileInfo(entry->path).absolutePath();
        const int slash = relative.lastIndexOf(QLatin1Char('/'));
        relative = slash < 0 ? QString() : relative.left(slash);
    }

    const QString otherRootPath = m_leftActive ? m_rightPath : m_leftPath;
    QString otherRoot;
    if (!otherRootPath.isEmpty()) {
        const QString candidate = relative.isEmpty() ? otherRootPath
                                                     : QDir(otherRootPath).filePath(relative);
        if (QFileInfo(candidate).isDir())
            otherRoot = candidate;
    }

    if (m_leftActive)
        emit newFolderViewRequested(activeRoot, otherRoot);
    else
        emit newFolderViewRequested(otherRoot, activeRoot);
}

void FolderComparePage::openSelectionWithProgram(const QString &mode)
{
    const FolderEntry *entry = activeEntryFor(currentActiveNode());
    if (!entry) {
        QMessageBox::information(this, QStringLiteral("打开方式"),
                                 QStringLiteral("当前侧没有可打开的条目。"));
        return;
    }

    if (mode == QLatin1String("default")) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(entry->path));
        return;
    }
#ifdef Q_OS_WIN
    if (mode == QLatin1String("notepad")) {
        QProcess::startDetached(QStringLiteral("notepad.exe"),
                                QStringList{QDir::toNativeSeparators(entry->path)});
        return;
    }
    QProcess::startDetached(QStringLiteral("rundll32.exe"),
                            QStringList{QStringLiteral("shell32.dll,OpenAs_RunDLL"),
                                        QDir::toNativeSeparators(entry->path)});
#else
    Q_UNUSED(mode)
#endif
}

void FolderComparePage::alignOtherSide()
{
    const FolderNode *node = currentActiveNode();
    if (!node) {
        QMessageBox::information(this, QStringLiteral("对齐方式"),
                                 QStringLiteral("请先选择一个条目。"));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("对齐方式"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(QStringLiteral("在另一侧定位对应条目："), &dialog));
    auto *modeBox = new QComboBox(&dialog);
    modeBox->addItem(QStringLiteral("按相对路径对齐"));
    modeBox->addItem(QStringLiteral("按名称对齐（同级优先）"));
    layout->addWidget(modeBox);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;

    QString otherPath;
    if (modeBox->currentIndex() == 0) {
        otherPath = relativePathForNode(node);
    } else {
        const QString name = node->name;
        const QString currentPath = relativePathForNode(node);
        const int currentSlash = currentPath.lastIndexOf(QLatin1Char('/'));
        const QString currentParent = currentSlash < 0 ? QString()
                                                       : currentPath.left(currentSlash);
        QStringList candidates;
        for (auto it = m_nodeByPath.constBegin(); it != m_nodeByPath.constEnd(); ++it) {
            if (it.value() && it.value()->name == name)
                candidates.append(it.key());
        }
        std::sort(candidates.begin(), candidates.end());
        for (const QString &candidate : candidates) {
            const int slash = candidate.lastIndexOf(QLatin1Char('/'));
            const QString parent = slash < 0 ? QString() : candidate.left(slash);
            if (parent == currentParent) {
                otherPath = candidate;
                break;
            }
        }
        if (otherPath.isEmpty() && !candidates.isEmpty())
            otherPath = candidates.first();
    }

    const QModelIndex otherIndex = indexByPath(otherPath, !m_leftActive);
    if (!otherIndex.isValid()) {
        QMessageBox::information(this, QStringLiteral("对齐方式"),
                                 QStringLiteral("另一侧没有可对齐的条目。"));
        return;
    }

    QTreeView *activeTree = m_leftActive ? m_leftTree : m_rightTree;
    QTreeView *otherTree = m_leftActive ? m_rightTree : m_leftTree;
    m_syncingSelection = true;
    if (activeTree && activeTree->currentIndex().isValid())
        activeTree->scrollTo(activeTree->currentIndex(), QAbstractItemView::EnsureVisible);
    otherTree->setCurrentIndex(otherIndex);
    otherTree->scrollTo(otherIndex, QAbstractItemView::PositionAtCenter);
    m_syncingSelection = false;
    emit stateChanged();
}

void FolderComparePage::compareContentsForSelection()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("defaults"));
    const bool skip = settings.value(QStringLiteral("compareContentsSkip"), false).toBool();
    const ContentCompareMode mode = contentCompareModeFromKey(
        settings.value(QStringLiteral("compareContentsMode"), QStringLiteral("crc")).toString());
    const bool includeHidden =
        settings.value(QStringLiteral("compareContentsIncludeHidden"), m_options.includeHidden)
            .toBool();
    const bool showResult =
        settings.value(QStringLiteral("compareContentsShowResult"), false).toBool();
    settings.endGroup();

    // 勾选过「不再显示」就直接按上次选项执行；工具栏入口始终弹窗，可恢复。
    if (!skip) {
        showCompareContentsDialog();
        return;
    }
    applyContentCompareOptions(mode, includeHidden, showResult);
}

void FolderComparePage::showContentCompareResults()
{
    showCompareResults();
}

FolderComparePage::CompareSummary FolderComparePage::buildCompareSummary() const
{
    CompareSummary summary;
    const FolderNode *root = m_engine.root();
    if (!root)
        return summary;

    std::function<void(const FolderNode *)> walk = [&](const FolderNode *node) {
        for (const auto &child : node->children) {
            const FolderNode *current = child.get();
            const QString path = relativePathForNode(current);
            // 已忽略的条目连同子项一起不计入统计，与树里的显示口径一致。
            if (!path.isEmpty() && m_ignoredPaths.contains(path)) {
                ++summary.ignoredEntries;
                continue;
            }

            const bool leftExists = current->left.exists;
            const bool rightExists = current->right.exists;
            const bool leftDir = leftExists && current->left.isDir;
            const bool rightDir = rightExists && current->right.isDir;

            if (leftDir && rightDir) {
                if (current->status == EntryStatus::Same)
                    ++summary.sameDirs;
                else
                    ++summary.differentDirs;
                walk(current);
                continue;
            }

            if (leftExists && rightExists) {
                if (leftDir != rightDir) {
                    ++summary.typeDifferentFiles;
                    continue;
                }
                switch (current->status) {
                case EntryStatus::Same:
                    ++summary.sameFiles;
                    break;
                case EntryStatus::LeftOnly:
                    ++summary.leftOnlyFiles;
                    break;
                case EntryStatus::RightOnly:
                    ++summary.rightOnlyFiles;
                    break;
                case EntryStatus::Different:
                    switch (current->reason) {
                    case DifferenceReason::SizeDifferent:
                        ++summary.sizeDifferentFiles;
                        break;
                    case DifferenceReason::TimestampDifferent:
                        ++summary.timeDifferentFiles;
                        break;
                    case DifferenceReason::ContentUnreadable:
                        ++summary.contentUnreadableFiles;
                        break;
                    case DifferenceReason::ContentDifferent:
                    default:
                        ++summary.contentDifferentFiles;
                        break;
                    }
                    break;
                }
                continue;
            }

            // 只有一侧存在：文件夹与文件分开统计，并继续统计子项。
            if (leftDir)
                ++summary.leftOnlyDirs;
            else if (rightDir)
                ++summary.rightOnlyDirs;
            else if (leftExists)
                ++summary.leftOnlyFiles;
            else
                ++summary.rightOnlyFiles;
            walk(current);
        }
    };
    walk(root);

    return summary;
}

QVector<FolderComparePage::CompareResultRow> FolderComparePage::buildCompareResultRows() const
{
    QVector<CompareResultRow> rows;
    const FolderNode *root = m_engine.root();
    if (!root)
        return rows;

    std::function<void(const FolderNode *)> walk = [&](const FolderNode *node) {
        for (const auto &child : node->children) {
            const FolderNode *current = child.get();
            const QString path = relativePathForNode(current);
            if (!path.isEmpty() && m_ignoredPaths.contains(path))
                continue;

            const bool leftDir = current->left.exists && current->left.isDir;
            const bool rightDir = current->right.exists && current->right.isDir;
            if (leftDir && rightDir) {
                // 两侧都是文件夹：差异体现在子项里，避免目录行与子项重复。
                walk(current);
                continue;
            }

            if (current->status != EntryStatus::Same) {
                CompareResultRow row;
                row.path = path;
                row.status = current->status;
                row.reason = current->reason;
                row.leftExists = current->left.exists;
                row.rightExists = current->right.exists;
                row.leftDir = leftDir;
                row.rightDir = rightDir;
                row.leftSize = current->left.size;
                row.rightSize = current->right.size;
                row.leftModified = current->left.modified;
                row.rightModified = current->right.modified;
                rows.append(row);
            }

            if (leftDir || rightDir)
                walk(current);
        }
    };
    walk(root);

    // 固定按相对路径排序：同样的输入始终得到同样的清单顺序。
    std::sort(rows.begin(), rows.end(), [](const CompareResultRow &a, const CompareResultRow &b) {
        return QString::compare(a.path, b.path, Qt::CaseSensitive) < 0;
    });
    return rows;
}

QString FolderComparePage::compareSummaryText() const
{
    const CompareSummary summary = buildCompareSummary();

    QStringList lines;
    lines.append(QStringLiteral("共比较 %1 个文件、%2 个文件夹。")
                     .arg(summary.totalFiles())
                     .arg(summary.totalDirs()));

    QString files = QStringLiteral("文件：相同 %1，大小不同 %2，修改时间不同 %3，内容不同 %4，"
                                   "类型不同 %5，仅左侧 %6，仅右侧 %7。")
                        .arg(summary.sameFiles)
                        .arg(summary.sizeDifferentFiles)
                        .arg(summary.timeDifferentFiles)
                        .arg(summary.contentDifferentFiles)
                        .arg(summary.typeDifferentFiles)
                        .arg(summary.leftOnlyFiles)
                        .arg(summary.rightOnlyFiles);
    if (summary.contentUnreadableFiles > 0) {
        files += QStringLiteral("其中 %1 个文件内容无法读取，按不同处理。")
                     .arg(summary.contentUnreadableFiles);
    }
    lines.append(files);

    lines.append(QStringLiteral("文件夹：相同 %1，含差异 %2，仅左侧 %3，仅右侧 %4。")
                     .arg(summary.sameDirs)
                     .arg(summary.differentDirs)
                     .arg(summary.leftOnlyDirs)
                     .arg(summary.rightOnlyDirs));

    if (summary.ignoredEntries > 0) {
        lines.append(QStringLiteral("已忽略 %1 项，未计入以上统计。").arg(summary.ignoredEntries));
    }

    if (m_options.compareContents) {
        lines.append(QStringLiteral("比较方式：%1（按内容判定，忽略时间戳）；大小比较：%2。")
                         .arg(contentModeDisplayName(true, m_options.contentMode),
                              sizeModeDisplayName(m_options)));
    } else {
        lines.append(QStringLiteral("比较方式：快速比较（大小 + 时间戳）；时间容差 %1 秒；"
                                    "大小比较：%2。")
                         .arg(m_options.timestampToleranceSeconds)
                         .arg(sizeModeDisplayName(m_options)));
    }
    return lines.join(QLatin1Char('\n'));
}

QString FolderComparePage::buildCompareResultsCsv() const
{
    QStringList lines;
    lines.append(QStringLiteral("相对路径,状态,差异原因,左侧大小(字节),右侧大小(字节),"
                                "左侧修改时间,右侧修改时间"));
    const QVector<CompareResultRow> rows = buildCompareResultRows();
    for (const CompareResultRow &row : rows) {
        const bool leftFile = row.leftExists && !row.leftDir;
        const bool rightFile = row.rightExists && !row.rightDir;
        const QString leftSize = leftFile ? QString::number(row.leftSize) : QString();
        const QString rightSize = rightFile ? QString::number(row.rightSize) : QString();
        const QString leftTime = leftFile && row.leftModified.isValid()
            ? row.leftModified.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
            : QString();
        const QString rightTime = rightFile && row.rightModified.isValid()
            ? row.rightModified.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
            : QString();
        lines.append(QStringList{csvField(row.path), csvField(entryStatusName(row.status)),
                                 csvField(differenceReasonName(row.reason)), csvField(leftSize),
                                 csvField(rightSize), csvField(leftTime), csvField(rightTime)}
                         .join(QLatin1Char(',')));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

bool FolderComparePage::writeCompareResultsCsv(const QString &path, QString *error) const
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法写入文件：%1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    // 带 UTF-8 BOM，Excel 打开时才能正确识别中文。
    file.write(QByteArrayLiteral("\xEF\xBB\xBF"));
    file.write(buildCompareResultsCsv().toUtf8());
    const bool ok = file.error() == QFileDevice::NoError;
    file.close();
    if (!ok && error)
        *error = QStringLiteral("写入文件失败：%1").arg(QDir::toNativeSeparators(path));
    return ok;
}

void FolderComparePage::exportCompareResults()
{
    const QVector<CompareResultRow> rows = buildCompareResultRows();
    if (rows.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("导出比较结果"),
                                 QStringLiteral("当前没有差异，无需导出。"));
        return;
    }

    const QString start = m_leftPath.isEmpty() ? QDir::homePath() : m_leftPath;
    const QString suggested = QDir(start).filePath(QStringLiteral("比较结果.csv"));
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出比较结果"), suggested,
        QStringLiteral("CSV 文件 (*.csv);;文本文件 (*.txt)"));
    if (path.isEmpty())
        return;

    QString error;
    if (!writeCompareResultsCsv(path, &error)) {
        showErrorDialog(this, QStringLiteral("导出比较结果"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("导出比较结果"),
                             QStringLiteral("已导出 %1 处差异到：\n%2")
                                 .arg(rows.size())
                                 .arg(QDir::toNativeSeparators(path)));
}

void FolderComparePage::showCompareResults()
{
    if (!m_engine.root()) {
        QMessageBox::information(this, QStringLiteral("比较结果"),
                                 QStringLiteral("还没有可以显示的比较结果。"));
        return;
    }

    const QVector<CompareResultRow> rows = buildCompareResultRows();

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("compareResultsDialog"));
    dialog.setWindowTitle(QStringLiteral("比较结果"));
    dialog.resize(780, 480);

    auto *layout = new QVBoxLayout(&dialog);

    auto *summary = new QLabel(compareSummaryText(), &dialog);
    summary->setObjectName(QStringLiteral("compareResultsSummary"));
    summary->setWordWrap(true);
    summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(summary);

    auto *table = new QTableWidget(rows.size(), 5, &dialog);
    table->setObjectName(QStringLiteral("compareResultsTable"));
    table->setHorizontalHeaderLabels({QStringLiteral("状态"), QStringLiteral("差异原因"),
                                      QStringLiteral("相对路径"), QStringLiteral("左侧大小"),
                                      QStringLiteral("右侧大小")});
    table->verticalHeader()->setVisible(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);

    for (int row = 0; row < rows.size(); ++row) {
        const CompareResultRow &item = rows.at(row);
        const QStringList cells = {
            entryStatusName(item.status),
            reasonCellText(item.status, item.reason),
            item.path,
            sizeCellText(item.leftExists, item.leftDir, item.leftSize),
            sizeCellText(item.rightExists, item.rightDir, item.rightSize),
        };
        for (int column = 0; column < cells.size(); ++column) {
            auto *cell = new QTableWidgetItem(cells.at(column));
            cell->setFlags(cell->flags() & ~Qt::ItemIsEditable);
            if (column == 0)
                cell->setForeground(entryStatusTextColor(item.status));
            if (column >= 3)
                cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (column == 2)
                cell->setData(Qt::UserRole, item.path);
            table->setItem(row, column, cell);
        }
    }

    QHeaderView *header = table->horizontalHeader();
    header->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(2, QHeaderView::Stretch);
    header->setSectionResizeMode(3, QHeaderView::Fixed);
    header->setSectionResizeMode(4, QHeaderView::Fixed);
    header->resizeSection(3, 92);
    header->resizeSection(4, 92);

    // 双击一行回到两侧定位该条目，方便在大目录里从清单跳回结果。
    connect(table, &QTableWidget::cellDoubleClicked, &dialog,
            [this, &dialog, table](int row, int) {
                QTableWidgetItem *cell = table->item(row, 2);
                const QString path = cell ? cell->data(Qt::UserRole).toString() : QString();
                dialog.accept();
                revealNode(path);
            });

    layout->addWidget(table, 1);

    auto *buttons = new QDialogButtonBox(&dialog);
    QPushButton *exportButton = buttons->addButton(QStringLiteral("导出为 CSV..."),
                                                   QDialogButtonBox::ActionRole);
    QPushButton *copyButton = buttons->addButton(QStringLiteral("复制清单"),
                                                 QDialogButtonBox::ActionRole);
    QPushButton *closeButton = buttons->addButton(QStringLiteral("关闭"), QDialogButtonBox::RejectRole);
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::reject);

    connect(exportButton, &QPushButton::clicked, this, [this]() { exportCompareResults(); });
    connect(copyButton, &QPushButton::clicked, this, [this, rows]() {
        QStringList lines;
        lines.append(QStringLiteral("状态\t差异原因\t相对路径\t左侧大小\t右侧大小"));
        for (const CompareResultRow &item : rows) {
            lines.append(QStringList{entryStatusName(item.status),
                                     reasonCellText(item.status, item.reason), item.path,
                                     sizeCellText(item.leftExists, item.leftDir, item.leftSize),
                                     sizeCellText(item.rightExists, item.rightDir, item.rightSize)}
                             .join(QLatin1Char('\t')));
        }
        QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
        QMessageBox::information(this, QStringLiteral("复制清单"),
                                 QStringLiteral("已复制 %1 处差异到剪贴板。").arg(rows.size()));
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    dialog.exec();
}

QString FolderComparePage::describeDifference(const FolderNode *node) const
{
    if (!node || node->status == EntryStatus::Same)
        return QString();

    switch (node->reason) {
    case DifferenceReason::LeftOnly:
    case DifferenceReason::RightOnly:
        return differenceReasonName(node->reason);
    case DifferenceReason::TypeMismatch:
        return QStringLiteral("一侧是文件夹、一侧是文件（左%1，右%2）")
            .arg(node->left.isDir ? QStringLiteral("文件夹") : QStringLiteral("文件"),
                 node->right.isDir ? QStringLiteral("文件夹") : QStringLiteral("文件"));
    case DifferenceReason::SizeDifferent: {
        const auto readableSize = [](const FolderEntry &entry) {
            if (!entry.exists || entry.isDir)
                return QStringLiteral("—");
            return formatBytesShort(entry.size);
        };
        return QStringLiteral("大小不同（左 %1，右 %2）")
            .arg(readableSize(node->left), readableSize(node->right));
    }
    case DifferenceReason::TimestampDifferent: {
        const qint64 delta = qAbs(node->left.modified.secsTo(node->right.modified));
        return QStringLiteral("修改时间不同（相差 %1 秒；左 %2，右 %3）")
            .arg(QString::number(delta), formatDateTime(node->left.modified),
                 formatDateTime(node->right.modified));
    }
    case DifferenceReason::ContentDifferent:
        return QStringLiteral("内容不同（%1）")
            .arg(contentModeDisplayName(true, m_options.contentMode));
    case DifferenceReason::ContentUnreadable:
        return QStringLiteral("内容无法读取，按不同处理");
    case DifferenceReason::ChildDifferent:
        return QStringLiteral("子项存在差异");
    case DifferenceReason::None:
    default:
        return QStringLiteral("差异");
    }
}

QList<const FolderNode *> FolderComparePage::visibleDifferenceNodes() const
{
    QList<const FolderNode *> nodes;
    if (!m_leftModel)
        return nodes;

    // 按当前树里的显示顺序遍历：过滤、排序、折叠都已被模型体现。
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        const int count = m_leftModel->rowCount(parent);
        for (int row = 0; row < count; ++row) {
            const QModelIndex index = m_leftModel->index(row, 0, parent);
            const FolderNode *node = nodeForIndex(index);
            if (node) {
                const bool leftDir = node->left.exists && node->left.isDir;
                const bool rightDir = node->right.exists && node->right.isDir;
                // 两侧都是文件夹的差异行只是容器，导航时跳过，直接落到子项。
                if (node->status != EntryStatus::Same && !(leftDir && rightDir))
                    nodes.append(node);
            }
            walk(index);
        }
    };
    walk(QModelIndex());
    return nodes;
}

void FolderComparePage::goToNextDifference(bool forward)
{
    const QList<const FolderNode *> nodes = visibleDifferenceNodes();
    if (nodes.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("差异导航"),
                                 QStringLiteral("当前显示范围内没有差异。"));
        return;
    }

    const FolderNode *current = currentActiveNode();
    int position = -1;
    for (int i = 0; i < nodes.size(); ++i) {
        if (nodes.at(i) == current) {
            position = i;
            break;
        }
    }

    int target = 0;
    if (position >= 0) {
        const int step = forward ? 1 : -1;
        target = (position + step + nodes.size()) % nodes.size();
    } else {
        target = forward ? 0 : nodes.size() - 1;
    }
    revealNode(relativePathForNode(nodes.at(target)));
}

void FolderComparePage::revealNode(const QString &path)
{
    if (path.isEmpty())
        return;

    m_syncingSelection = true;
    for (int side = 0; side < 2; ++side) {
        const bool leftSide = side == 0;
        QTreeView *tree = leftSide ? m_leftTree : m_rightTree;
        if (!tree)
            continue;
        const QModelIndex index = indexByPath(path, leftSide);
        if (!index.isValid())
            continue;
        for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent())
            tree->expand(parent);
        tree->setCurrentIndex(index);
        tree->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect
                                                 | QItemSelectionModel::Rows);
        tree->scrollTo(index, QAbstractItemView::PositionAtCenter);
    }
    m_syncingSelection = false;
    emit stateChanged();
}

void FolderComparePage::transferSelectionToFolder(bool moveSource)
{
    const QString actionName = moveSource ? QStringLiteral("移动") : QStringLiteral("复制");
    const QStringList paths = captureSelection().paths;
    if (paths.isEmpty()) {
        QMessageBox::information(this, actionName,
                                 QStringLiteral("请先选择要%1的条目。").arg(actionName));
        return;
    }

    const bool leftSource = m_leftActive;
    QString start = leftSource ? m_rightPath : m_leftPath;
    if (start.isEmpty())
        start = leftSource ? m_leftPath : m_rightPath;
    const QString targetDir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("%1到文件夹").arg(actionName), start);
    if (targetDir.isEmpty())
        return;

    struct Job {
        QString source;
        QString name;
        bool isDir = false;
    };
    QVector<Job> jobs;
    QStringList skipped;
    for (const QString &relative : paths) {
        const FolderNode *node = m_nodeByPath.value(relative);
        if (!node)
            continue;
        const FolderEntry &entry = leftSource ? node->left : node->right;
        if (!entry.exists) {
            skipped.append(relative);
            continue;
        }
        Job job;
        job.source = entry.path;
        job.name = entry.name;
        job.isDir = entry.isDir;
        jobs.append(job);
    }

    if (jobs.isEmpty()) {
        QMessageBox::information(this, actionName,
                                 QStringLiteral("所选条目在%1不存在，无法%2。")
                                     .arg(leftSource ? QStringLiteral("左侧")
                                                     : QStringLiteral("右侧"))
                                     .arg(actionName));
        return;
    }

    QString question = QStringLiteral("将%1选中的 %2 项%3到：\n%4？")
                           .arg(leftSource ? QStringLiteral("左侧") : QStringLiteral("右侧"))
                           .arg(jobs.size())
                           .arg(actionName, QDir::toNativeSeparators(targetDir));
    if (!skipped.isEmpty())
        question += QStringLiteral("\n其中 %1 项在源侧不存在，将跳过。").arg(skipped.size());
    if (moveSource)
        question += QStringLiteral("\n移动成功后源条目会被删除。");
    question += QStringLiteral("\n目标文件夹中已存在的同名文件会被覆盖。");

    if (QMessageBox::question(this, actionName, question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    int done = 0;
    QStringList failures;
    for (const Job &job : jobs) {
        const QString targetPath = QDir(targetDir).filePath(job.name);
        const QString sourceAbsolute = QFileInfo(job.source).absoluteFilePath();
        const QString targetAbsolute = QFileInfo(targetPath).absoluteFilePath();
        if (sourceAbsolute == targetAbsolute
            || (job.isDir && targetAbsolute.startsWith(sourceAbsolute + QLatin1Char('/')))) {
            failures.append(QStringLiteral("%1：目标位于源文件夹内部").arg(job.name));
            continue;
        }

        QString error;
        if (!copyRecursively(job.source, targetPath, &error)) {
            failures.append(error.isEmpty() ? job.name : error);
            continue;
        }
        if (moveSource) {
            const QFileInfo info(job.source);
            const bool removed = (info.isDir() && !info.isSymbolicLink())
                ? QDir(job.source).removeRecursively()
                : QFile::remove(job.source);
            if (!removed) {
                failures.append(QStringLiteral("%1：已复制但无法删除源条目").arg(job.name));
                continue;
            }
        }
        ++done;
    }

    refreshCompare();

    if (failures.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("%1完成").arg(actionName),
                                 QStringLiteral("已%1 %2 项到 %3。")
                                     .arg(actionName)
                                     .arg(done)
                                     .arg(QDir::toNativeSeparators(targetDir)));
    } else {
        QMessageBox::warning(this, QStringLiteral("%1完成").arg(actionName),
                             QStringLiteral("已%1 %2 项，失败 %3 项：\n\n%4")
                                 .arg(actionName)
                                 .arg(done)
                                 .arg(failures.size())
                                 .arg(failures.mid(0, 12).join(QLatin1Char('\n'))));
    }
}

void FolderComparePage::showPropertiesForSelection()
{
    const SelectionSnapshot snapshot = captureSelection();
    if (snapshot.paths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("属性"),
                                 QStringLiteral("请先选择条目。"));
        return;
    }

    if (!snapshot.multi) {
        const FolderNode *node = m_nodeByPath.value(snapshot.paths.first());
        if (!node)
            return;
        const auto describe = [](const FolderEntry &entry) {
            if (!entry.exists)
                return QStringLiteral("（此侧没有该条目）");
            QStringList lines;
            lines.append(QStringLiteral("名称：%1").arg(entry.name));
            lines.append(QStringLiteral("路径：%1").arg(QDir::toNativeSeparators(entry.path)));
            lines.append(QStringLiteral("类型：%1")
                             .arg(entry.isDir ? QStringLiteral("文件夹") : QStringLiteral("文件")));
            lines.append(QStringLiteral("大小：%1")
                             .arg(entry.isDir ? QStringLiteral("—")
                                              : QStringLiteral("%1 字节").arg(entry.size)));
            lines.append(QStringLiteral("修改时间：%1").arg(formatDateTime(entry.modified)));
            lines.append(QStringLiteral("属性：%1").arg(describeFileAttributes(entry.path)));
            return lines.join(QLatin1Char('\n'));
        };

        const QString text = QStringLiteral("相对路径：%1\n比较结果：%2\n\n【左侧】\n%3\n\n【右侧】\n%4")
                                 .arg(relativePathForNode(node), entryStatusName(node->status),
                                      describe(node->left), describe(node->right));
        QMessageBox::information(this, QStringLiteral("属性"), text);
        return;
    }

    int files = 0;
    int dirs = 0;
    int bothSides = 0;
    int leftOnly = 0;
    int rightOnly = 0;
    qint64 leftBytes = 0;
    qint64 rightBytes = 0;
    QStringList names;
    for (const QString &path : snapshot.paths) {
        const FolderNode *node = m_nodeByPath.value(path);
        if (!node)
            continue;
        if (names.size() < 15)
            names.append(path);
        if (node->left.exists && !node->left.isDir)
            leftBytes += node->left.size;
        if (node->right.exists && !node->right.isDir)
            rightBytes += node->right.size;
        if ((node->left.exists && node->left.isDir) || (node->right.exists && node->right.isDir))
            ++dirs;
        else
            ++files;
        if (node->left.exists && node->right.exists)
            ++bothSides;
        else if (node->left.exists)
            ++leftOnly;
        else
            ++rightOnly;
    }

    QString text = QStringLiteral("选中 %1 项\n文件夹 %2 个，文件 %3 个\n两侧都有 %4 项，"
                                  "仅左侧 %5 项，仅右侧 %6 项\n左侧合计 %7\n右侧合计 %8\n\n%9")
                       .arg(snapshot.paths.size())
                       .arg(dirs)
                       .arg(files)
                       .arg(bothSides)
                       .arg(leftOnly)
                       .arg(rightOnly)
                       .arg(formatBytesExact(leftBytes), formatBytesExact(rightBytes),
                            names.join(QLatin1Char('\n')));
    QMessageBox::information(this, QStringLiteral("属性"), text);
}

void FolderComparePage::touchSelection()
{
    const SelectionSnapshot snapshot = captureSelection();
    QStringList targets;
    int skippedDirs = 0;
    for (const QString &path : snapshot.paths) {
        const FolderNode *node = m_nodeByPath.value(path);
        if (!node)
            continue;
        const FolderEntry &entry = m_leftActive ? node->left : node->right;
        if (!entry.exists)
            continue;
        if (entry.isDir) {
            ++skippedDirs;
            continue;
        }
        targets.append(entry.path);
    }

    if (targets.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("接触"),
                                 QStringLiteral("所选条目中没有可接触的文件。"));
        return;
    }

    QString question = QStringLiteral("将%1中 %2 个文件的修改时间改为当前时间？")
                           .arg(m_leftActive ? QStringLiteral("左侧") : QStringLiteral("右侧"))
                           .arg(targets.size());
    if (skippedDirs > 0)
        question += QStringLiteral("\n将跳过 %1 个文件夹。").arg(skippedDirs);
    if (QMessageBox::question(this, QStringLiteral("接触"), question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    const QDateTime now = QDateTime::currentDateTime();
    int touched = 0;
    QStringList failures;
    for (const QString &path : targets) {
        QFile file(path);
        if (!file.open(QIODevice::ReadWrite)) {
            failures.append(QStringLiteral("%1：无法写入").arg(QDir::toNativeSeparators(path)));
            continue;
        }
        const bool ok = file.setFileTime(now, QFileDevice::FileModificationTime);
        file.close();
        if (ok)
            ++touched;
        else
            failures.append(QStringLiteral("%1：设置时间失败").arg(QDir::toNativeSeparators(path)));
    }

    refreshCompare();

    if (!failures.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("接触完成"),
                             QStringLiteral("已接触 %1 项，失败 %2 项：\n\n%3")
                                 .arg(touched)
                                 .arg(failures.size())
                                 .arg(failures.mid(0, 12).join(QLatin1Char('\n'))));
    }
}

void FolderComparePage::excludeSelection()
{
    const SelectionSnapshot snapshot = captureSelection();
    QStringList patterns = m_options.excludePatterns;
    int added = 0;
    for (const QString &path : snapshot.paths) {
        const FolderNode *node = m_nodeByPath.value(path);
        if (!node || node->name.isEmpty())
            continue;
        if (patterns.contains(node->name, Qt::CaseInsensitive))
            continue;
        patterns.append(node->name);
        ++added;
    }

    if (added == 0) {
        QMessageBox::information(this, QStringLiteral("排除"),
                                 QStringLiteral("所选条目已在排除列表中。"));
        return;
    }

    m_options.excludePatterns = patterns;
    rebuildModels();
    emit stateChanged();
}

void FolderComparePage::createFolderOnActiveSide()
{
    const QString root = m_leftActive ? m_leftPath : m_rightPath;
    if (root.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("新建文件夹"),
                                 QStringLiteral("请先为%1选择文件夹。")
                                     .arg(m_leftActive ? QStringLiteral("左侧")
                                                       : QStringLiteral("右侧")));
        return;
    }

    // 目录条目内部创建，文件条目在其所在目录创建，没有选中时建在根目录。
    QString base = root;
    const QString rootClean = QDir(root).absolutePath();
    if (const FolderEntry *entry = activeEntryFor(currentActiveNode())) {
        base = entry->isDir ? entry->path : QFileInfo(entry->path).absolutePath();
        const QString baseClean = QDir(base).absolutePath();
        if (baseClean != rootClean && !baseClean.startsWith(rootClean + QLatin1Char('/')))
            base = root;
    } else {
        base = root;
    }

    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("新建文件夹"),
                                               QStringLiteral("文件夹名称："), QLineEdit::Normal,
                                               QStringLiteral("新建文件夹"), &ok);
    const QString clean = name.trimmed();
    if (!ok || clean.isEmpty())
        return;
    if (clean.contains(QLatin1Char('/')) || clean.contains(QLatin1Char('\\'))) {
        QMessageBox::warning(this, QStringLiteral("新建文件夹"),
                             QStringLiteral("名称不能包含路径分隔符。"));
        return;
    }

    const QString target = QDir(base).filePath(clean);
    if (QFileInfo::exists(target)) {
        QMessageBox::warning(this, QStringLiteral("新建文件夹"),
                             QStringLiteral("同名条目已存在：%1").arg(clean));
        return;
    }
    if (!QDir(base).mkdir(clean)) {
        QMessageBox::warning(this, QStringLiteral("新建文件夹"),
                             QStringLiteral("创建失败：%1").arg(QDir::toNativeSeparators(target)));
        return;
    }
    refreshCompare();
}

void FolderComparePage::copySelectionNamesToClipboard()
{
    const SelectionSnapshot snapshot = captureSelection();
    QStringList names;
    for (const QString &path : snapshot.paths) {
        const QString name = QFileInfo(path).fileName();
        if (!name.isEmpty() && !names.contains(name))
            names.append(name);
    }
    if (names.isEmpty())
        names = snapshot.paths;
    if (names.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("复制文件名"),
                                 QStringLiteral("请先选择条目。"));
        return;
    }
    QGuiApplication::clipboard()->setText(names.join(QLatin1Char('\n')));
}

void FolderComparePage::copySelectionPathsToClipboard(bool absolute)
{
    const SelectionSnapshot snapshot = captureSelection();
    QStringList values;
    for (const QString &path : snapshot.paths) {
        if (!absolute) {
            values.append(path);
            continue;
        }
        const FolderNode *node = m_nodeByPath.value(path);
        if (!node)
            continue;
        const FolderEntry &active = m_leftActive ? node->left : node->right;
        const FolderEntry &other = m_leftActive ? node->right : node->left;
        const QString source = active.exists ? active.path
                                             : (other.exists ? other.path : QString());
        if (!source.isEmpty())
            values.append(QDir::toNativeSeparators(source));
    }
    if (values.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("复制路径"),
                                 QStringLiteral("所选条目在活动侧不存在。"));
        return;
    }
    QGuiApplication::clipboard()->setText(values.join(QLatin1Char('\n')));
}

void FolderComparePage::setSelectionIgnored(bool ignored)
{
    const QStringList paths = captureSelection().paths;
    if (paths.isEmpty())
        return;
    for (const QString &path : paths) {
        if (ignored)
            m_ignoredPaths.insert(path);
        else
            m_ignoredPaths.remove(path);
    }
    rebuildModels();
    emit stateChanged();
}

void FolderComparePage::showIgnoredPathsDialog()
{
    if (m_ignoredPaths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("已忽略项"),
                                 QStringLiteral("当前没有被忽略的条目。"));
        return;
    }

    QStringList paths;
    paths.reserve(m_ignoredPaths.size());
    for (const QString &path : m_ignoredPaths)
        paths.append(path);
    std::sort(paths.begin(), paths.end());

    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("已忽略项"));
    box.setIcon(QMessageBox::Information);
    box.setText(QStringLiteral("已忽略 %1 项（隐藏但仍参与比较）：").arg(paths.size()));
    box.setDetailedText(paths.join(QLatin1Char('\n')));
    QPushButton *restoreButton = box.addButton(QStringLiteral("全部恢复"), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Close);
    box.exec();

    if (box.clickedButton() == restoreButton) {
        m_ignoredPaths.clear();
        rebuildModels();
        emit stateChanged();
    }
}

void FolderComparePage::alignScrollAndSelection()
{
    if (!m_leftTree || !m_rightTree)
        return;

    const FolderNode *node = nodeForIndex(m_leftTree->currentIndex());
    if (node) {
        const QModelIndex rightIndex = indexByPath(relativePathForNode(node), false);
        if (rightIndex.isValid()) {
            m_syncingSelection = true;
            m_rightTree->setCurrentIndex(rightIndex);
            m_syncingSelection = false;
        }
    }

    m_syncingScroll = true;
    m_rightTree->verticalScrollBar()->setValue(m_leftTree->verticalScrollBar()->value());
    m_syncingScroll = false;
    emit stateChanged();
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
