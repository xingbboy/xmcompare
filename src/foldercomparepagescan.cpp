#include "foldercomparepage.h"

#include "foldercomparepage_p.h"
#include "pathbar.h"

#include <QAction>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStorageInfo>
#include <QTimer>

#include <exception>
#include <QTreeView>

// 文件夹比较页：比较流程、进度、状态栏与工具栏动作状态。

void FolderComparePage::runCompare(bool initialLoad)
{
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

void FolderComparePage::refreshCompare()
{
    runCompare(false);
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

void FolderComparePage::copySelection()
{
    copySelectionToOtherSide();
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
