#pragma once

#include "comparepage.h"
#include "foldercompareengine.h"

#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QPoint>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <functional>

class QAction;
class QComboBox;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QProgressBar;
class QStandardItem;
class QStandardItemModel;
class QTimer;
class QToolBar;
class QTreeView;
class QSplitter;
class PathBar;

class FolderComparePage : public ComparePage {
    Q_OBJECT

public:
    FolderComparePage(const QString &leftPath, const QString &rightPath, QWidget *parent = nullptr);

    SessionType sessionType() const override { return SessionType::Folder; }
    QString leftPath() const override { return m_leftPath; }
    QString rightPath() const override { return m_rightPath; }
    void setPaths(const QString &left, const QString &right) override;
    QString sessionTitle() const override;

    void browseLeft() override;
    void browseRight() override;
    void swapSides() override;
    void refreshCompare() override;
    void copySelection() override;

    void setToolBarVisible(bool visible) override;
    void setStatusBarVisible(bool visible) override;
    void setToolBarIconSize(int size) override;
    void setEditorFontSize(int pointSize) override;

    QJsonObject sessionOptions() const override;
    void applySessionOptions(const QJsonObject &options) override;
    QJsonObject viewState() const override;
    void applyViewState(const QJsonObject &state) override;
    void applyViewStateNow(const QJsonObject &state);

    bool lastCompareOk() const { return m_lastCompareOk; }
    bool lastCompareCancelled() const { return m_lastCancelled; }
    bool comparing() const { return m_scanRunning; }
    QVector<FolderScanIssue> scanIssues() const { return m_engine.issues(); }
    FolderCompareOptions compareOptions() const { return m_options; }
    void setCompareOptions(const FolderCompareOptions &options);

signals:
    void textCompareRequested(const QString &leftPath, const QString &rightPath);
    void newFolderViewRequested(const QString &leftPath, const QString &rightPath);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class StatusFilter {
        All,
        Different,
        LeftOnly,
        RightOnly,
        Same,
        Newer,
        Older
    };

    enum ItemRole {
        NodeRole = Qt::UserRole + 1,
        StatusColorRole,
        ExistsRole,
        IsDirRole
    };

    // 右键菜单需要的选择快照：一次性算好选择范围与两侧存在情况，
    // 菜单项启用状态完全由它推导，避免逐项重复扫描模型。
    struct SelectionSnapshot {
        QStringList paths;      // 去重后的相对路径，先左侧后右侧
        QStringList leftPaths;  // 左侧树中的选中项
        QStringList rightPaths; // 右侧树中的选中项
        int total = 0;
        int existingOnActive = 0;  // 活动侧存在的条目数
        int existingOnOther = 0;   // 另一侧存在的条目数
        int filesOnActive = 0;
        int dirsOnActive = 0;
        int filesAnySide = 0;
        bool multi = false;
        bool hasDir = false;
        bool hasFile = false;
        bool hasLeft = false;
        bool hasRight = false;
    };

    // 比较结果的汇总口径：按当前比较结果统计，已忽略项单独计数、不计入差异分类。
    struct CompareSummary {
        int sameFiles = 0;
        int leftOnlyFiles = 0;
        int rightOnlyFiles = 0;
        int sizeDifferentFiles = 0;
        int timeDifferentFiles = 0;
        int contentDifferentFiles = 0;
        int contentUnreadableFiles = 0;
        int typeDifferentFiles = 0;
        int sameDirs = 0;
        int differentDirs = 0;
        int leftOnlyDirs = 0;
        int rightOnlyDirs = 0;
        int ignoredEntries = 0;

        int totalFiles() const
        {
            return sameFiles + leftOnlyFiles + rightOnlyFiles + sizeDifferentFiles
                + timeDifferentFiles + contentDifferentFiles + contentUnreadableFiles
                + typeDifferentFiles;
        }
        int totalDirs() const
        {
            return sameDirs + differentDirs + leftOnlyDirs + rightOnlyDirs;
        }
    };

    // 比较结果清单的一行：排序、加表、导出共用同一份数据，保证口径一致。
    struct CompareResultRow {
        QString path;
        EntryStatus status = EntryStatus::Same;
        DifferenceReason reason = DifferenceReason::None;
        bool leftExists = false;
        bool rightExists = false;
        bool leftDir = false;
        bool rightDir = false;
        qint64 leftSize = 0;
        qint64 rightSize = 0;
        QDateTime leftModified;
        QDateTime rightModified;
    };

    void buildUi();
    QWidget *createSidePanel(bool leftSide);
    QTreeView *createTreeView(bool leftSide);
    void createToolbar();

    void runCompare(bool initialLoad);
    void scanStep();
    void completeScan(bool cancelled);
    void updateScanProgress();
    void showScanProgress(bool visible);
    void rebuildModels();
    void populateSide(QStandardItem *parentLeft, QStandardItem *parentRight,
                      const FolderNode *node,
                      const std::function<bool(const FolderNode *)> &visible);
    QList<QStandardItem *> makeRow(const FolderNode *node, bool leftSide) const;

    void syncExpansion(const QModelIndex &sourceIndex, bool expanded);
    void syncCurrentRow(const QModelIndex &sourceIndex, bool leftSide);
    void syncScroll(int value, bool fromLeft);
    void applyExpansion();
    void expandAllTrees();
    void collapseAllTrees();

    void navigateSide(bool leftSide, const QString &path);
    void updateStatusBars();
    void updateFilterState();
    void updateStatusActions();
    void updateContentActions();
    void updateSyncActions();
    void showRulesDialog();
    void showCompareContentsDialog();
    void applyContentCompareOptions(ContentCompareMode mode, bool includeHidden, bool showResult);
    void showIssuesDialog();
    void updateIssueActions();
    void selectByStatus(EntryStatus status, bool includeOrphans);
    void selectFilteredResults();
    void openSelectedEntry(bool revealInFolder, bool showProperties);
    void copySelectionToOtherSide();
    void copySelectionToSide(bool leftTarget);
    void copyPathsToSide(const QStringList &paths, bool leftTarget);
    void transferPathsToSide(const QStringList &paths, bool leftTarget, bool moveSource);
    void transferSelectionToFolder(bool moveSource);
    void deleteSelection();
    void openTextCompareForSelection();

    void showCompareResults();
    CompareSummary buildCompareSummary() const;
    QVector<CompareResultRow> buildCompareResultRows() const;
    QString compareSummaryText() const;
    QString buildCompareResultsCsv() const;
    bool writeCompareResultsCsv(const QString &path, QString *error) const;
    void exportCompareResults();
    void goToNextDifference(bool forward);
    QList<const FolderNode *> visibleDifferenceNodes() const;
    void revealNode(const QString &path);
    QString describeDifference(const FolderNode *node) const;

    void showContextMenu(QTreeView *tree, bool leftSide, const QPoint &pos);
    SelectionSnapshot captureSelection() const;
    const FolderNode *currentActiveNode() const;
    const FolderEntry *activeEntryFor(const FolderNode *node) const;
    void openFolderForSelection();
    void expandSelectedFolders(bool expand);
    void setSelectionAsBaseFolder(bool otherSide);
    void openSelectionInNewView();
    void openSelectionWithProgram(const QString &mode);
    void alignOtherSide();
    void compareContentsForSelection();
    void showContentCompareResults();
    void showPropertiesForSelection();
    void touchSelection();
    void excludeSelection();
    void createFolderOnActiveSide();
    void copySelectionNamesToClipboard();
    void copySelectionPathsToClipboard(bool absolute);
    void setSelectionIgnored(bool ignored);
    void showIgnoredPathsDialog();
    void alignScrollAndSelection();
    void setStatusFilter(StatusFilter filter);
    void updateDisplayActions();
    void sortByColumn(int column);
    bool nodeLess(const FolderNode *a, const FolderNode *b) const;

    void applyDroppedPaths(const QStringList &paths, bool leftSide);
    void setBothPaths(const QString &left, const QString &right);
    void setSyncScrollEnabled(bool enabled);
    void setSyncSelectionEnabled(bool enabled);

    QStringList selectedPaths(QTreeView *tree) const;
    void restoreSelection(const QStringList &leftPaths, const QStringList &rightPaths);
    void setContentMode(bool compareContents, ContentCompareMode mode);

    const FolderNode *nodeForIndex(const QModelIndex &index) const;
    bool nodeMatchesStatus(const FolderNode *node) const;
    bool nodeMatchesNameFilter(const FolderNode *node) const;
    QString relativePathForNode(const FolderNode *node) const;
    QModelIndex indexByPath(const QString &path, bool leftSide) const;
    void setActiveSide(bool leftSide);
    bool filterNarrows() const;

    FolderCompareEngine m_engine;
    FolderCompareOptions m_options;

    QString m_leftPath;
    QString m_rightPath;

    QToolBar *m_toolBar = nullptr;
    QAction *m_homeAction = nullptr;
    QAction *m_allAction = nullptr;
    QAction *m_diffAction = nullptr;
    QAction *m_sameAction = nullptr;
    QAction *m_newerAction = nullptr;
    QAction *m_olderAction = nullptr;
    QAction *m_filterAction = nullptr;
    QAction *m_displayAction = nullptr;
    QAction *m_displayAllAction = nullptr;
    QAction *m_displayDiffAction = nullptr;
    QAction *m_displayLeftAction = nullptr;
    QAction *m_displayRightAction = nullptr;
    QAction *m_displaySameAction = nullptr;
    QAction *m_rulesAction = nullptr;
    QAction *m_contentAction = nullptr;
    QAction *m_copyAction = nullptr;
    QAction *m_deleteAction = nullptr;
    QAction *m_expandAction = nullptr;
    QAction *m_collapseAction = nullptr;
    QAction *m_selectAction = nullptr;
    QAction *m_fileAction = nullptr;
    QAction *m_refreshAction = nullptr;
    QAction *m_fastContentAction = nullptr;
    QAction *m_crcContentAction = nullptr;
    QAction *m_binaryContentAction = nullptr;
    QAction *m_rulesContentAction = nullptr;
    QAction *m_compareContentsAction = nullptr;
    QAction *m_syncScrollAction = nullptr;
    QAction *m_syncSelectionAction = nullptr;
    QAction *m_cancelScanAction = nullptr;
    QAction *m_issuesAction = nullptr;
    QAction *m_prevDiffAction = nullptr;
    QAction *m_nextDiffAction = nullptr;
    // 右键菜单里带快捷键的项做成常驻动作，菜单关闭后快捷键仍然有效。
    QAction *m_comparePairAction = nullptr;
    QAction *m_alignPairAction = nullptr;
    QAction *m_copyToOtherSideAction = nullptr;
    QAction *m_newFolderShortcutAction = nullptr;
    QAction *m_refreshSelectionAction = nullptr;

    QComboBox *m_filterEdit = nullptr;
    QAction *m_applyFilterAction = nullptr;
    QAction *m_clearFilterAction = nullptr;

    QLabel *m_scanLabel = nullptr;
    QProgressBar *m_scanBar = nullptr;

    QSplitter *m_splitter = nullptr;
    QTreeView *m_leftTree = nullptr;
    QTreeView *m_rightTree = nullptr;
    QStandardItemModel *m_leftModel = nullptr;
    QStandardItemModel *m_rightModel = nullptr;
    PathBar *m_leftPathBar = nullptr;
    PathBar *m_rightPathBar = nullptr;
    QLabel *m_leftCountLabel = nullptr;
    QLabel *m_rightCountLabel = nullptr;
    QLabel *m_leftDiskLabel = nullptr;
    QLabel *m_rightDiskLabel = nullptr;
    QWidget *m_leftStatusRow = nullptr;
    QWidget *m_rightStatusRow = nullptr;

    QHash<QString, QModelIndex> m_leftIndexByPath;
    QHash<QString, QModelIndex> m_rightIndexByPath;
    QHash<QString, const FolderNode *> m_nodeByPath;
    QSet<QString> m_expandedPaths;
    QSet<QString> m_ignoredPaths;

    QTimer *m_scanTimer = nullptr;
    bool m_scanRunning = false;
    bool m_lastCancelled = false;
    bool m_pendingInitialLoad = true;

    StatusFilter m_statusFilter = StatusFilter::All;
    bool m_filterEnabled = false;
    QString m_filterPattern;
    int m_sortColumn = 0;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;

    bool m_leftActive = true;
    bool m_syncingSelection = false;
    bool m_syncingExpansion = false;
    bool m_syncingScroll = false;
    bool m_rebuilding = false;
    bool m_initialExpansionDone = false;
    bool m_lastCompareOk = false;
    bool m_syncScrollEnabled = true;
    bool m_syncSelectionEnabled = true;
    bool m_pendingResultDialog = false;
    // 扫描未完成时先记下视图状态，等模型建好后再应用，避免滚动/选中被空模型吞掉。
    QJsonObject m_pendingViewState;
    int m_pendingLeftScroll = -1;
    int m_pendingRightScroll = -1;
    // 重新扫描前引擎会释放旧节点树，模型必须先清空以免条目里残留悬空指针；
    // 选中项暂存下来，等扫描结束重建模型时再恢复。
    QStringList m_pendingSelectionLeft;
    QStringList m_pendingSelectionRight;
    bool m_pendingSelectionValid = false;
    double m_treeFontSize = 8.8;
};
