#include "foldercomparepage.h"

#include "foldercomparepage_p.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileDialog>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QTableWidget>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

// 文件夹比较页：结果汇总、差异说明、CSV 导出与会话状态读写。

namespace {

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

} // namespace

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
