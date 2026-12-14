#pragma once

#include "comparepage.h"
#include "textcompareengine.h"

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

    QJsonObject sessionOptions() const override;
    void applySessionOptions(const QJsonObject &options) override;
    QJsonObject viewState() const override;
    void applyViewState(const QJsonObject &state) override;

private:
    enum class ViewMode {
        All,
        Differences,
        Same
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
    void applyAllHighlights();
    void updateInfoLabels();
    void updateStatusBar();
    void updateCursorPosition();
    void updateViewActions();
    void updateEncodingActions();
    void updateEditorPlaceholders();

    void startChunkedFill();
    void fillChunk();
    void cancelChunkedFill();

    void syncScroll(int value, bool fromLeft);
    void goToSection(int delta);
    void showSectionList();
    void showRulesDialog();
    void setEncodingOverride(bool leftSide, const QString &encoding);
    void setEditorFontSize(int pointSize);
    void toggleEditing(bool enabled);
    void saveEditedFiles();
    bool writeSideToDisk(bool leftSide, const QString &text, QString *errorMessage);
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
    DiffResult m_diff;

    QToolBar *m_toolBar = nullptr;
    QAction *m_homeAction = nullptr;
    QAction *m_sessionAction = nullptr;
    QAction *m_allAction = nullptr;
    QAction *m_diffAction = nullptr;
    QAction *m_sameAction = nullptr;
    QAction *m_upDownAction = nullptr;
    QAction *m_minorAction = nullptr;
    QAction *m_rulesAction = nullptr;
    QAction *m_formatAction = nullptr;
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

    QVector<int> m_sectionBlockLeft;
    QVector<int> m_sectionBlockRight;
};
