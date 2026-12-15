#include "foldercomparepage.h"

#include "foldercomparepage_p.h"
#include "icons.h"

#include <QAbstractItemView>
#include <QAction>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QInputDialog>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

// 文件夹比较页：选中项操作、右键菜单与拖拽落地后的文件操作。

namespace {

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

} // namespace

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
