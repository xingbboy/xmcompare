#pragma once

#include "comparepage.h"
#include "textcompareengine.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QVector>

class QAction;
class QActionGroup;
class QCheckBox;
class QLabel;
class QLineEdit;
class QTimer;
class QToolBar;
class QSplitter;
class CodeEditor;
class PathBar;
class SyntaxHighlighter;

class TextComparePage : public ComparePage {
    Q_OBJECT

public:
    TextComparePage(const QString &leftPath, const QString &rightPath, QWidget *parent = nullptr);

    SessionType sessionType() const override { return SessionType::Text; }
    QString leftPath() const override { return m_leftPath; }
    QString rightPath() const override { return m_rightPath; }
    void setPaths(const QString &left, const QString &right) override;
    QString sessionTitle() const override;

    void browseLeft() override;
    void browseRight() override;
    void swapSides() override;
    void refreshCompare() override;
    void copySelection() override;
    bool supportsFind() const override { return true; }
    void findText() override;

    bool supportsSyntaxHighlight() const override { return true; }
    bool syntaxHighlightEnabled() const override { return m_syntaxEnabled; }
    void setSyntaxHighlightEnabled(bool enabled) override;
    void setToolBarVisible(bool visible) override;
    void setStatusBarVisible(bool visible) override;
    void setToolBarIconSize(int size) override;
    void setEditorFontSize(int pointSize) override;
    void setDefaultEncoding(const QString &encoding) override;

    QJsonObject sessionOptions() const override;
    void applySessionOptions(const QJsonObject &options) override;
    QJsonObject viewState() const override;
    void applyViewState(const QJsonObject &state) override;

    bool editing() const { return m_editing; }
    bool readOnlyLargeFile() const { return m_readOnlyMode; }
    QString readOnlyReason() const { return m_readOnlyReason; }
    bool foldingEnabled() const { return m_foldingEnabled; }
    int conflictCount() const;
    bool mergeToFile(const QString &targetPath, bool preferLeft, QString *errorMessage = nullptr);
    bool mergeToSide(bool leftTarget, bool preferLeft, QString *errorMessage = nullptr);
    QString buildMergedText(bool preferLeft) const;
    void setFoldingEnabled(bool enabled);
    void expandAllFolds();
    void collapseAllFolds();

private:
    enum class ViewMode {
        All,
        Differences,
        Same,
        Conflicts
    };

    void buildUi();
    void createToolbar();
    QWidget *createPane(bool leftSide);
    QWidget *createStatusBar();

    void loadFiles(bool initialLoad);
    void recomputeDiff();
    void applyViewMode(ViewMode mode, bool preserveScroll = false);
    void buildAllView();
    void buildFilteredView();
    void buildFoldedView();
    void buildRowViews();
    void applyAllHighlights();
    void updateInfoLabels();
    void updateStatusBar();
    void updateCursorPosition();
    void updateViewActions();
    void updateEncodingActions();
    void updateEditorPlaceholders();
    void updateDisplayOptions();
    void updateReadOnlyState();
    void updateSyntaxHighlighters();

    void startChunkedFill();
    void fillChunk();
    void cancelChunkedFill();

    void syncScroll(int value, bool fromLeft);
    void goToSection(int delta);
    void showSectionList();
    void showRulesDialog();
    void showMergeDialog();
    void setEncodingOverride(bool leftSide, const QString &encoding);
    void toggleEditing(bool enabled);
    void saveEditedFiles();
    bool writeSideToDisk(bool leftSide, const QString &text, QString *errorMessage);
    bool writeTextToPath(const QString &path, const QString &text, const QString &encoding,
                         const QString &eol, const QByteArray &bom, QString *errorMessage);
    void reloadPreservingView();
    void copySectionToSide(bool leftTarget, bool allSections);
    void showFindBar();
    void hideFindBar();
    void findNext(bool backward);
    void updateFindHighlights();
    void scrollEditorToLine(CodeEditor *editor, int lineNumber);
    void scrollEditorToBlock(CodeEditor *editor, int blockNumber);
    void setActiveSide(bool leftSide);
    CodeEditor *activeEditor() const;
    static QString viewModeKey(ViewMode mode);
    static ViewMode viewModeFromKey(const QString &key, ViewMode fallback);
    bool sectionIsConflict(const DiffSection &section) const;
    int visibleRowCount() const;

    void toggleBookmark();
    void goToBookmark(bool forward);
    void updateBookmarkMarkers();
    bool jumpToLine(int lineNumber);

    TextFileData currentFile(bool leftSide) const;
    QString currentText(bool leftSide) const;
    QString displayTitle() const;

    TextCompareEngine m_engine;
    TextCompareOptions m_options;
    TextFileData m_leftFile;
    TextFileData m_rightFile;
    QString m_leftPath;
    QString m_rightPath;
    QString m_leftText;
    QString m_rightText;
    QString m_leftEncodingOverride;
    QString m_rightEncodingOverride;
    QString m_defaultEncoding;
    DiffResult m_diff;

    QToolBar *m_toolBar = nullptr;
    QAction *m_homeAction = nullptr;
    QAction *m_sessionAction = nullptr;
    QAction *m_allAction = nullptr;
    QAction *m_diffAction = nullptr;
    QAction *m_sameAction = nullptr;
    QAction *m_conflictAction = nullptr;
    QAction *m_upDownAction = nullptr;
    QAction *m_minorAction = nullptr;
    QAction *m_rulesAction = nullptr;
    QAction *m_formatAction = nullptr;
    QAction *m_mergeAction = nullptr;
    QAction *m_copyAction = nullptr;
    QAction *m_editAction = nullptr;
    QAction *m_saveAction = nullptr;
    QAction *m_copyToLeftAction = nullptr;
    QAction *m_copyToRightAction = nullptr;
    QAction *m_copyAllAction = nullptr;
    QAction *m_prevSectionAction = nullptr;
    QAction *m_nextSectionAction = nullptr;
    QAction *m_partialAction = nullptr;
    QAction *m_swapAction = nullptr;
    QAction *m_reloadAction = nullptr;
    QAction *m_foldAction = nullptr;
    QAction *m_expandAllFoldsAction = nullptr;
    QAction *m_collapseAllFoldsAction = nullptr;
    QAction *m_lineNumbersAction = nullptr;
    QAction *m_wordWrapAction = nullptr;
    QAction *m_whitespaceAction = nullptr;
    QAction *m_syntaxAction = nullptr;
    QAction *m_toggleBookmarkAction = nullptr;
    QAction *m_nextBookmarkAction = nullptr;
    QAction *m_prevBookmarkAction = nullptr;
    QActionGroup *m_leftEncodingGroup = nullptr;
    QActionGroup *m_rightEncodingGroup = nullptr;

    QSplitter *m_splitter = nullptr;
    PathBar *m_leftPathBar = nullptr;
    PathBar *m_rightPathBar = nullptr;
    QLabel *m_leftInfoLabel = nullptr;
    QLabel *m_rightInfoLabel = nullptr;
    CodeEditor *m_leftEditor = nullptr;
    CodeEditor *m_rightEditor = nullptr;

    QLabel *m_binaryLabel = nullptr;
    QLabel *m_sameLabel = nullptr;
    QLabel *m_changedLabel = nullptr;
    QLabel *m_insertedLabel = nullptr;
    QLabel *m_deletedLabel = nullptr;
    QLabel *m_minorLabel = nullptr;
    QLabel *m_eolLabel = nullptr;
    QLabel *m_positionLabel = nullptr;
    QLabel *m_loadTimeLabel = nullptr;
    QLabel *m_readOnlyLabel = nullptr;
    QWidget *m_statusBar = nullptr;

    QWidget *m_findBar = nullptr;
    QLineEdit *m_findEdit = nullptr;
    QCheckBox *m_findCaseCheck = nullptr;
    QLabel *m_findInfoLabel = nullptr;

    QTimer *m_editTimer = nullptr;
    QTimer *m_fillTimer = nullptr;
    QStringList m_fillLeftLines;
    QStringList m_fillRightLines;
    int m_fillIndex = 0;
    int m_editorFontSize = 10;
    int m_pendingScrollLeft = -1;
    int m_pendingScrollRight = -1;

    ViewMode m_viewMode = ViewMode::All;
    int m_currentSection = -1;
    int m_lastLoadMs = 0;
    bool m_syncScroll = true;
    bool m_syncingScroll = false;
    bool m_editing = false;
    bool m_loading = false;
    bool m_leftActive = true;
    bool m_leftDirty = false;
    bool m_rightDirty = false;
    bool m_syntaxEnabled = true;
    bool m_foldingEnabled = false;
    bool m_lineNumbersVisible = true;
    bool m_wordWrapEnabled = false;
    bool m_showWhitespace = false;
    bool m_readOnlyMode = false;
    QString m_readOnlyReason;

    QSet<int> m_expandedFoldStarts;
    QHash<int, int> m_foldMarkerRow;      // 折叠占位行 -> 起始差异行
    QHash<int, int> m_foldMarkerCount;    // 折叠占位行 -> 折叠行数
    QSet<int> m_bookmarkLines;

    SyntaxHighlighter *m_leftHighlighter = nullptr;
    SyntaxHighlighter *m_rightHighlighter = nullptr;

    QVector<int> m_sectionBlockLeft;
    QVector<int> m_sectionBlockRight;
};
