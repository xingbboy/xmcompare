#pragma once

#include "comparepage.h"
#include "foldercompareengine.h"

#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QSet>

#include <functional>

class QAction;
class QComboBox;
class QLabel;
class QStandardItem;
class QStandardItemModel;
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

    QJsonObject sessionOptions() const override;
    void applySessionOptions(const QJsonObject &options) override;
    QJsonObject viewState() const override;
    void applyViewState(const QJsonObject &state) override;

signals:
    void textCompareRequested(const QString &leftPath, const QString &rightPath);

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

    void buildUi();
    QWidget *createSidePanel(bool leftSide);
    QTreeView *createTreeView(bool leftSide);
    void createToolbar();

    void runCompare(bool initialLoad);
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
    void showRulesDialog();
    void selectByStatus(EntryStatus status, bool includeOrphans);
    void selectFilteredResults();
    void openSelectedEntry(bool revealInFolder, bool showProperties);
    void copySelectionToOtherSide();
    void copySelectionToSide(bool leftTarget);
    void copyPathsToSide(const QStringList &paths, bool leftTarget);
    void deleteSelection();
    void openTextCompareForSelection();
    void setStatusFilter(StatusFilter filter);
    void updateDisplayActions();
    void sortByColumn(int column);
    bool nodeLess(const FolderNode *a, const FolderNode *b) const;

    QStringList selectedPaths(QTreeView *tree) const;
    void restoreSelection(const QStringList &leftPaths, const QStringList &rightPaths);
    void setContentMode(bool compareContents);

    const FolderNode *nodeForIndex(const QModelIndex &index) const;
    bool nodeMatchesStatus(const FolderNode *node) const;
    bool nameMatchesFilter(const QString &name) const;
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
    QAction *m_byteContentAction = nullptr;

    QComboBox *m_filterEdit = nullptr;
    QAction *m_applyFilterAction = nullptr;
    QAction *m_clearFilterAction = nullptr;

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

    QHash<QString, QModelIndex> m_leftIndexByPath;
    QHash<QString, QModelIndex> m_rightIndexByPath;
    QHash<QString, const FolderNode *> m_nodeByPath;
    QSet<QString> m_expandedPaths;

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
};
