#include "foldercomparepage.h"

#include "foldercomparepage_p.h"
#include "icons.h"
#include "pathbar.h"

#include <QAbstractItemView>
#include <QAction>
#include <QDir>
#include <QHeaderView>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QJsonObject>
#include <QMessageBox>
#include <QScrollBar>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTreeView>

#include <algorithm>
#include <functional>

// 文件夹比较页：模型构建、排序与两侧展开/选中/滚动同步。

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

void FolderComparePage::setStatusFilter(StatusFilter filter)
{
    if (m_statusFilter == filter)
        return;
    m_statusFilter = filter;
    updateStatusActions();
    rebuildModels();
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
