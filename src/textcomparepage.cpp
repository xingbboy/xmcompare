#include "textcomparepage.h"

#include "codeeditor.h"
#include "icons.h"
#include "pageui.h"
#include "pathbar.h"
#include "syntaxhighlighter.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

// 文本比较页：界面骨架、两侧编辑器面板与文件加载。

TextComparePage::TextComparePage(const QString &leftPath, const QString &rightPath, QWidget *parent)
    : ComparePage(parent)
    , m_leftPath(leftPath)
    , m_rightPath(rightPath)
{
    buildUi();

    QSettings defaultSettings;
    defaultSettings.beginGroup(QStringLiteral("defaults"));
    m_defaultEncoding = defaultSettings.value(QStringLiteral("defaultEncoding")).toString();
    defaultSettings.endGroup();

    m_leftHighlighter = new SyntaxHighlighter(m_leftEditor->document());
    m_rightHighlighter = new SyntaxHighlighter(m_rightEditor->document());

    m_editTimer = new QTimer(this);
    m_editTimer->setSingleShot(true);
    m_editTimer->setInterval(320);
    connect(m_editTimer, &QTimer::timeout, this, [this]() {
        if (!m_editing || m_viewMode != ViewMode::All)
            return;
        recomputeDiff();
        applyAllHighlights();
        updateStatusBar();
    });

    setPaths(leftPath, rightPath);
}

void TextComparePage::buildUi()
{
    setObjectName(QStringLiteral("textComparePage"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    createToolbar();
    layout->addWidget(m_toolBar);

    createContextActions();

    m_findBar = new QWidget(this);
    m_findBar->setObjectName(QStringLiteral("findBar"));
    m_findBar->setAttribute(Qt::WA_StyledBackground, true);
    m_findBar->setStyleSheet(QStringLiteral(
        "QWidget#findBar { background: #f6f7f9; border-bottom: 1px solid #dfe3e8; }"
        "QLabel { background: transparent; }"));
    m_findBar->setFixedHeight(28);
    auto *findLayout = new QHBoxLayout(m_findBar);
    findLayout->setContentsMargins(8, 2, 6, 2);
    findLayout->setSpacing(6);

    auto *findLabel = new QLabel(QStringLiteral("查找:"), m_findBar);
    findLayout->addWidget(findLabel);
    m_findEdit = new QLineEdit(m_findBar);
    m_findEdit->setFixedWidth(220);
    m_findEdit->setPlaceholderText(QStringLiteral("输入要查找的文本"));
    findLayout->addWidget(m_findEdit);
    m_findCaseCheck = new QCheckBox(QStringLiteral("区分大小写"), m_findBar);
    findLayout->addWidget(m_findCaseCheck);

    auto *findPrevButton = new QToolButton(m_findBar);
    findPrevButton->setText(QStringLiteral("上一个"));
    findPrevButton->setAutoRaise(true);
    auto *findNextButton = new QToolButton(m_findBar);
    findNextButton->setText(QStringLiteral("下一个"));
    findNextButton->setAutoRaise(true);
    findLayout->addWidget(findPrevButton);
    findLayout->addWidget(findNextButton);

    m_findInfoLabel = new QLabel(m_findBar);
    m_findInfoLabel->setStyleSheet(QStringLiteral("color: #6b7280;"));
    findLayout->addWidget(m_findInfoLabel);
    findLayout->addStretch(1);

    auto *findCloseButton = new QToolButton(m_findBar);
    findCloseButton->setText(QStringLiteral("×"));
    findCloseButton->setAutoRaise(true);
    findCloseButton->setToolTip(QStringLiteral("关闭查找（Esc）"));
    findLayout->addWidget(findCloseButton);

    m_findBar->hide();
    layout->addWidget(m_findBar);

    connect(m_findEdit, &QLineEdit::textChanged, this, [this]() { updateFindHighlights(); });
    connect(m_findEdit, &QLineEdit::returnPressed, this, [this]() { findNext(false); });
    connect(m_findCaseCheck, &QCheckBox::toggled, this, [this]() { updateFindHighlights(); });
    connect(findPrevButton, &QToolButton::clicked, this, [this]() { findNext(true); });
    connect(findNextButton, &QToolButton::clicked, this, [this]() { findNext(false); });
    connect(findCloseButton, &QToolButton::clicked, this, [this]() { hideFindBar(); });

    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, [this]() {
        if (m_findBar && m_findBar->isVisible())
            hideFindBar();
    });

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setHandleWidth(1);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->addWidget(createPane(true));
    m_splitter->addWidget(createPane(false));
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({600, 600});
    layout->addWidget(m_splitter, 1);

    layout->addWidget(createStatusBar());

    m_leftPathBar->setPath(m_leftPath);
    m_rightPathBar->setPath(m_rightPath);
}

void TextComparePage::createToolbar()
{
    m_toolBar = createCompareToolBar(this, QStringLiteral("textToolBar"));

    auto makeAction = [this](IconKind icon, const QString &text, const QString &tip) {
        return addCompareToolBarAction(m_toolBar, this, icon, text, tip);
    };

    m_homeAction = makeAction(IconKind::Home, QStringLiteral("主页"), QStringLiteral("返回会话主页"));
    connect(m_homeAction, &QAction::triggered, this, &ComparePage::homeRequested);
    m_sessionAction = makeAction(IconKind::Session, QStringLiteral("会话"), QStringLiteral("会话操作"));
    m_toolBar->addSeparator();

    m_allAction = makeAction(IconKind::All, QStringLiteral("全部"), QStringLiteral("显示全部内容"));
    m_diffAction = makeAction(IconKind::Diff, QStringLiteral("差异"), QStringLiteral("仅显示差异区段"));
    m_sameAction = makeAction(IconKind::Same, QStringLiteral("相同"), QStringLiteral("仅显示相同区段"));
    m_conflictAction = makeAction(IconKind::Merge, QStringLiteral("冲突"),
                                  QStringLiteral("仅显示两侧都修改的冲突区段"));
    m_upDownAction = makeAction(IconKind::UpDown, QStringLiteral("上下"), QStringLiteral("上下同步滚动"));
    m_minorAction = makeAction(IconKind::Minor, QStringLiteral("次要"), QStringLiteral("显示空白/大小写等次要差异"));

    auto *viewGroup = new QActionGroup(this);
    viewGroup->setExclusive(true);
    for (QAction *action : {m_allAction, m_diffAction, m_sameAction, m_conflictAction}) {
        action->setCheckable(true);
        viewGroup->addAction(action);
    }
    m_allAction->setChecked(true);

    m_upDownAction->setCheckable(true);
    m_upDownAction->setChecked(true);
    m_minorAction->setCheckable(true);
    m_minorAction->setChecked(true);

    connect(m_allAction, &QAction::triggered, this,
            [this]() { applyViewMode(ViewMode::All); });
    connect(m_diffAction, &QAction::triggered, this,
            [this]() { applyViewMode(ViewMode::Differences); });
    connect(m_sameAction, &QAction::triggered, this,
            [this]() { applyViewMode(ViewMode::Same); });
    connect(m_conflictAction, &QAction::triggered, this,
            [this]() { applyViewMode(ViewMode::Conflicts); });
    connect(m_upDownAction, &QAction::toggled, this, [this](bool checked) {
        m_syncScroll = checked;
        if (checked && m_viewMode == ViewMode::All) {
            syncScroll(m_leftEditor->verticalScrollBar()->value(), true);
        }
    });
    connect(m_minorAction, &QAction::toggled, this, [this](bool checked) {
        m_options.showMinor = checked;
        recomputeDiff();
        applyViewMode(m_viewMode);
    });

    m_toolBar->addSeparator();
    m_rulesAction = makeAction(IconKind::Rules, QStringLiteral("规则"), QStringLiteral("文本比较规则"));
    m_formatAction = makeAction(IconKind::Format, QStringLiteral("格式"), QStringLiteral("编码与显示格式"));
    m_toolBar->addSeparator();
    m_copyAction = makeAction(IconKind::Copy, QStringLiteral("复制"), QStringLiteral("复制选中文本"));
    m_editAction = makeAction(IconKind::Edit, QStringLiteral("编辑"), QStringLiteral("切换编辑模式"));
    m_editAction->setCheckable(true);

    connect(m_rulesAction, &QAction::triggered, this, &TextComparePage::showRulesDialog);
    connect(m_copyAction, &QAction::triggered, this, &TextComparePage::copySelection);
    connect(m_editAction, &QAction::toggled, this, &TextComparePage::toggleEditing);

    m_saveAction = makeAction(IconKind::Save, QStringLiteral("保存"),
                              QStringLiteral("保存修改到文件（Ctrl+S）"));
    m_saveAction->setShortcut(QKeySequence::Save);
    m_saveAction->setEnabled(false);
    connect(m_saveAction, &QAction::triggered, this, &TextComparePage::saveEditedFiles);

    m_toolBar->addSeparator();
    m_prevSectionAction = makeAction(IconKind::PrevSection, QStringLiteral("上一区段"),
                                     QStringLiteral("上一个差异区段"));
    m_nextSectionAction = makeAction(IconKind::NextSection, QStringLiteral("下一区段"),
                                     QStringLiteral("下一个差异区段"));
    m_partialAction = makeAction(IconKind::Partial, QStringLiteral("部分"),
                                 QStringLiteral("跳转到指定区段"));
    connect(m_prevSectionAction, &QAction::triggered, this, [this]() { goToSection(-1); });
    connect(m_nextSectionAction, &QAction::triggered, this, [this]() { goToSection(1); });
    connect(m_partialAction, &QAction::triggered, this, &TextComparePage::showSectionList);

    m_copyToLeftAction = makeAction(IconKind::Copy, QStringLiteral("复制到左"),
                                    QStringLiteral("把当前差异区段复制到左侧"));
    m_copyToRightAction = makeAction(IconKind::Copy, QStringLiteral("复制到右"),
                                     QStringLiteral("把当前差异区段复制到右侧"));
    m_copyAllAction = makeAction(IconKind::Copy, QStringLiteral("全部复制"),
                                 QStringLiteral("把所有差异区段复制到一侧"));
    connect(m_copyToLeftAction, &QAction::triggered, this,
            [this]() { copySectionToSide(true, false); });
    connect(m_copyToRightAction, &QAction::triggered, this,
            [this]() { copySectionToSide(false, false); });

    auto *copyAllMenu = new QMenu(this);
    copyAllMenu->addAction(QStringLiteral("全部复制到左"), this,
                           [this]() { copySectionToSide(true, true); });
    copyAllMenu->addAction(QStringLiteral("全部复制到右"), this,
                           [this]() { copySectionToSide(false, true); });
    m_copyAllAction->setMenu(copyAllMenu);

    // 差异导航快捷键：Alt+↓ / Alt+↑（作用域限制在比较页内）。
    m_nextSectionAction->setShortcut(QKeySequence(QStringLiteral("Alt+Down")));
    m_nextSectionAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_prevSectionAction->setShortcut(QKeySequence(QStringLiteral("Alt+Up")));
    m_prevSectionAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(m_nextSectionAction);
    addAction(m_prevSectionAction);

    m_mergeAction = makeAction(IconKind::Merge, QStringLiteral("合并"),
                               QStringLiteral("合并输出"));
    auto *mergeMenu = new QMenu(this);
    mergeMenu->addAction(QStringLiteral("保存合并结果…"), this,
                         [this]() { showMergeDialog(); });
    mergeMenu->addSeparator();
    mergeMenu->addAction(QStringLiteral("仅显示冲突"), this, [this]() {
        applyViewMode(m_viewMode == ViewMode::Conflicts ? ViewMode::All : ViewMode::Conflicts);
    });
    m_mergeAction->setMenu(mergeMenu);

    m_toggleBookmarkAction = new QAction(makeIcon(IconKind::Bookmark), QStringLiteral("书签"),
                                        this);
    m_toggleBookmarkAction->setToolTip(QStringLiteral("切换书签（Ctrl+F2）"));
    m_toggleBookmarkAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+F2")));
    m_toggleBookmarkAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_toggleBookmarkAction, &QAction::triggered, this,
            &TextComparePage::toggleBookmark);
    addAction(m_toggleBookmarkAction);

    m_nextBookmarkAction = new QAction(QStringLiteral("下一个书签"), this);
    m_nextBookmarkAction->setShortcut(QKeySequence(QStringLiteral("Shift+F2")));
    m_nextBookmarkAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_nextBookmarkAction, &QAction::triggered, this, [this]() { goToBookmark(true); });
    addAction(m_nextBookmarkAction);

    m_prevBookmarkAction = new QAction(QStringLiteral("上一个书签"), this);
    m_prevBookmarkAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F2")));
    m_prevBookmarkAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_prevBookmarkAction, &QAction::triggered, this, [this]() { goToBookmark(false); });
    addAction(m_prevBookmarkAction);

    auto *bookmarkMenu = new QMenu(this);
    bookmarkMenu->addAction(QStringLiteral("切换书签（Ctrl+F2）"), this,
                            &TextComparePage::toggleBookmark);
    bookmarkMenu->addAction(QStringLiteral("下一个书签（Shift+F2）"), this,
                            [this]() { goToBookmark(true); });
    bookmarkMenu->addAction(QStringLiteral("上一个书签（Ctrl+Shift+F2）"), this,
                            [this]() { goToBookmark(false); });
    bookmarkMenu->addSeparator();
    bookmarkMenu->addAction(QStringLiteral("清除全部书签"), this, [this]() {
        m_bookmarkLines.clear();
        updateBookmarkMarkers();
        emit stateChanged();
    });

    m_toolBar->addSeparator();
    m_swapAction = makeAction(IconKind::Swap, QStringLiteral("交换"), QStringLiteral("交换左右两侧"));
    m_reloadAction = makeAction(IconKind::Reload, QStringLiteral("重载"), QStringLiteral("重新读取文件"));
    connect(m_swapAction, &QAction::triggered, this, &TextComparePage::swapSides);
    connect(m_reloadAction, &QAction::triggered, this, &TextComparePage::refreshCompare);

    auto *sessionMenu = new QMenu(this);
    sessionMenu->addAction(QStringLiteral("选择左侧文件…"), this,
                           [this]() { browseLeft(); });
    sessionMenu->addAction(QStringLiteral("选择右侧文件…"), this,
                           [this]() { browseRight(); });
    sessionMenu->addSeparator();
    sessionMenu->addAction(QStringLiteral("返回主页"), this, [this]() { emit homeRequested(); });
    m_sessionAction->setMenu(sessionMenu);

    auto *formatMenu = new QMenu(this);

    m_lineNumbersAction = formatMenu->addAction(QStringLiteral("显示行号"));
    m_lineNumbersAction->setCheckable(true);
    m_lineNumbersAction->setChecked(m_lineNumbersVisible);
    connect(m_lineNumbersAction, &QAction::toggled, this, [this](bool checked) {
        m_lineNumbersVisible = checked;
        updateDisplayOptions();
        emit stateChanged();
    });

    m_wordWrapAction = formatMenu->addAction(QStringLiteral("自动换行"));
    m_wordWrapAction->setCheckable(true);
    m_wordWrapAction->setChecked(m_wordWrapEnabled);
    connect(m_wordWrapAction, &QAction::toggled, this, [this](bool checked) {
        m_wordWrapEnabled = checked;
        updateDisplayOptions();
        emit stateChanged();
    });

    m_whitespaceAction = formatMenu->addAction(QStringLiteral("显示空白字符"));
    m_whitespaceAction->setCheckable(true);
    m_whitespaceAction->setChecked(m_showWhitespace);
    connect(m_whitespaceAction, &QAction::toggled, this, [this](bool checked) {
        m_showWhitespace = checked;
        updateDisplayOptions();
        emit stateChanged();
    });

    m_syntaxAction = formatMenu->addAction(QStringLiteral("语法着色"));
    m_syntaxAction->setCheckable(true);
    m_syntaxAction->setChecked(m_syntaxEnabled);
    connect(m_syntaxAction, &QAction::toggled, this,
            [this](bool checked) { setSyntaxHighlightEnabled(checked); });

    formatMenu->addSeparator();
    m_foldAction = formatMenu->addAction(QStringLiteral("折叠相同区块"));
    m_foldAction->setCheckable(true);
    m_foldAction->setChecked(m_foldingEnabled);
    connect(m_foldAction, &QAction::toggled, this,
            [this](bool checked) { setFoldingEnabled(checked); });

    m_expandAllFoldsAction = formatMenu->addAction(QStringLiteral("全部展开"));
    connect(m_expandAllFoldsAction, &QAction::triggered, this,
            &TextComparePage::expandAllFolds);
    m_collapseAllFoldsAction = formatMenu->addAction(QStringLiteral("全部折叠"));
    connect(m_collapseAllFoldsAction, &QAction::triggered, this,
            &TextComparePage::collapseAllFolds);

    formatMenu->addSeparator();
    QAction *conflictItem = formatMenu->addAction(QStringLiteral("仅显示冲突"));
    conflictItem->setCheckable(true);
    conflictItem->setChecked(m_viewMode == ViewMode::Conflicts);
    connect(conflictItem, &QAction::toggled, this, [this](bool checked) {
        applyViewMode(checked ? ViewMode::Conflicts : ViewMode::All);
    });
    connect(m_conflictAction, &QAction::toggled, conflictItem, [conflictItem](bool checked) {
        const QSignalBlocker blocker(conflictItem);
        conflictItem->setChecked(checked);
    });

    formatMenu->addSeparator();
    formatMenu->addMenu(bookmarkMenu);

    formatMenu->addSeparator();
    const QStringList encodings = {QStringLiteral("自动"), QStringLiteral("UTF-8"),
                                   QStringLiteral("UTF-16"), QStringLiteral("GB18030"),
                                   QStringLiteral("Latin-1")};
    auto addEncodingMenu = [&](const QString &title, bool leftSide) {
        QMenu *subMenu = formatMenu->addMenu(title);
        auto *group = new QActionGroup(this);
        group->setExclusive(true);
        for (const QString &encoding : encodings) {
            QAction *action = subMenu->addAction(encoding);
            action->setCheckable(true);
            action->setData(encoding);
            group->addAction(action);
            connect(action, &QAction::triggered, this, [this, leftSide, encoding]() {
                setEncodingOverride(leftSide,
                                    encoding == QLatin1String("自动") ? QString() : encoding);
                updateEncodingActions();
            });
        }
        if (leftSide)
            m_leftEncodingGroup = group;
        else
            m_rightEncodingGroup = group;
    };
    addEncodingMenu(QStringLiteral("左侧编码"), true);
    addEncodingMenu(QStringLiteral("右侧编码"), false);
    formatMenu->addSeparator();
    QMenu *fontMenu = formatMenu->addMenu(QStringLiteral("字体大小"));
    for (int size : {9, 10, 11, 12, 14}) {
        fontMenu->addAction(QStringLiteral("%1 磅").arg(size), this,
                            [this, size]() { setEditorFontSize(size); });
    }
    m_formatAction->setMenu(formatMenu);

    auto enableInstantPopup = [this](QAction *action) {
        if (auto *button = qobject_cast<QToolButton *>(m_toolBar->widgetForAction(action)))
            button->setPopupMode(QToolButton::InstantPopup);
    };
    enableInstantPopup(m_sessionAction);
    enableInstantPopup(m_formatAction);
    enableInstantPopup(m_copyAllAction);
    enableInstantPopup(m_mergeAction);

    updateViewActions();
    updateEncodingActions();
}

QWidget *TextComparePage::createPane(bool leftSide)
{
    auto *pane = new QWidget(this);
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *pathRow = new QWidget(pane);
    pathRow->setObjectName(QStringLiteral("textPathRow"));
    pathRow->setAttribute(Qt::WA_StyledBackground, true);
    pathRow->setStyleSheet(QStringLiteral(
        "QWidget#textPathRow { background: #f0f0f0; border-bottom: 1px solid #808080; }"));
    pathRow->setFixedHeight(26);
    auto *pathLayout = new QHBoxLayout(pathRow);
    pathLayout->setContentsMargins(2, 1, 2, 2);
    pathLayout->setSpacing(1);

    auto *pathBar = new PathBar(PathBar::Mode::File, pathRow);
    pathLayout->addWidget(pathBar, 1);
    if (leftSide)
        m_leftPathBar = pathBar;
    else
        m_rightPathBar = pathBar;

    connect(pathBar, &PathBar::pathActivated, this, [this, leftSide](const QString &path) {
        const QString clean = QDir::fromNativeSeparators(path.trimmed());
        if (clean.isEmpty())
            return;
        if (leftSide) {
            m_leftPath = clean;
            m_leftPathBar->setPath(clean);
        } else {
            m_rightPath = clean;
            m_rightPathBar->setPath(clean);
        }
        loadFiles(false);
    });
    connect(pathBar, &PathBar::browseRequested, this, [this, leftSide]() {
        if (leftSide)
            browseLeft();
        else
            browseRight();
    });
    connect(pathBar, &PathBar::upRequested, this, [this, leftSide]() {
        const QString path = leftSide ? m_leftPath : m_rightPath;
        QString start = QFileInfo(path).absolutePath();
        if (path.isEmpty() || !QFileInfo(start).isDir())
            start = QDir::homePath();
        const QString selected = QFileDialog::getOpenFileName(
            this, leftSide ? QStringLiteral("选择左侧文件") : QStringLiteral("选择右侧文件"), start);
        if (!selected.isEmpty()) {
            if (leftSide) {
                m_leftPath = selected;
                m_leftPathBar->setPath(selected);
            } else {
                m_rightPath = selected;
                m_rightPathBar->setPath(selected);
            }
            loadFiles(false);
        }
    });
    connect(pathBar, &PathBar::refreshRequested, this, &TextComparePage::refreshCompare);

    layout->addWidget(pathRow);

    auto *infoRow = new QWidget(pane);
    infoRow->setObjectName(QStringLiteral("textInfoRow"));
    infoRow->setAttribute(Qt::WA_StyledBackground, true);
    infoRow->setStyleSheet(QStringLiteral("QWidget#textInfoRow { background: #f0f0f0; }"));
    infoRow->setFixedHeight(30);
    auto *infoLayout = new QHBoxLayout(infoRow);
    infoLayout->setContentsMargins(8, 0, 8, 0);
    infoLayout->setSpacing(0);
    auto *infoLabel = new QLabel(infoRow);
    QFont infoFont = infoLabel->font();
    infoFont.setPointSizeF(9.0);
    infoLabel->setFont(infoFont);
    infoLabel->setStyleSheet(QStringLiteral("color: #444;"));
    infoLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    infoLayout->addWidget(infoLabel, 1);

    if (leftSide) {
        m_leftInfoLabel = infoLabel;
        infoLabel->setText(QStringLiteral("未选择文件"));
    } else {
        m_rightInfoLabel = infoLabel;
        infoLabel->setText(QStringLiteral("未选择文件"));
    }
    layout->addWidget(infoRow);

    auto *editor = new CodeEditor(pane);
    if (leftSide)
        m_leftEditor = editor;
    else
        m_rightEditor = editor;

    editor->setPlaceholderText(QStringLiteral("选择文件后显示内容…"));
    editor->setReadOnly(true);
    editor->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(editor, &QWidget::customContextMenuRequested, this,
            [this, leftSide, editor](const QPoint &pos) {
                showEditorContextMenu(leftSide, editor->mapToGlobal(pos));
            });
    editor->setVerticalScrollBarPolicy(leftSide ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    editor->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: #ffffff; selection-background-color: #bcd9f5;"
        " selection-color: #10233a; }"));
    layout->addWidget(editor, 1);

    connect(editor->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this, leftSide](int value) {
                syncScroll(value, leftSide);
                emit stateChanged();
            });
    connect(editor, &CodeEditor::cursorPositionChanged, this, [this, editor, leftSide]() {
        if (editor->hasFocus())
            setActiveSide(leftSide);
        updateCursorPosition();
        const int section = activeSection();
        if (section >= 0)
            m_currentSection = section;
        updateContextActions();
    });
    connect(editor, &QPlainTextEdit::copyAvailable, this,
            [this](bool available) { Q_UNUSED(available) updateContextActions(); });
    connect(editor, &CodeEditor::blockDoubleClicked, this, [this](int blockNumber) {
        // 双击折叠占位行：展开该段相同内容。
        if (!m_foldingEnabled || !m_foldMarkerRow.contains(blockNumber))
            return;
        m_expandedFoldStarts.insert(m_foldMarkerRow.value(blockNumber));
        const int keep = m_leftEditor->verticalScrollBar()->value();
        buildAllView();
        m_syncingScroll = true;
        m_leftEditor->verticalScrollBar()->setValue(keep);
        m_rightEditor->verticalScrollBar()->setValue(keep);
        m_syncingScroll = false;
        emit stateChanged();
    });
    connect(editor, &CodeEditor::textChanged, this, [this, leftSide, editor]() {
        if (m_loading || !m_editing || m_viewMode != ViewMode::All)
            return;
        if (leftSide) {
            m_leftText = editor->toPlainText();
            m_leftDirty = true;
        } else {
            m_rightText = editor->toPlainText();
            m_rightDirty = true;
        }
        updateInfoLabels();
        updateStatusBar();
        // 让「保存」动作（以及 Ctrl+S）随未保存状态立即可用/禁用。
        updateViewActions();
        m_editTimer->start();
    });

    return pane;
}

QWidget *TextComparePage::createStatusBar()
{
    auto *status = new QWidget(this);
    status->setObjectName(QStringLiteral("textStatusBar"));
    status->setAttribute(Qt::WA_StyledBackground, true);
    status->setStyleSheet(QStringLiteral(
        "QWidget#textStatusBar { background: #f0f0f0; border-top: 1px solid #d7d7d7; }"));
    status->setFixedHeight(22);

    auto *layout = new QHBoxLayout(status);
    layout->setContentsMargins(6, 0, 6, 0);
    layout->setSpacing(8);

    auto addSeparator = [&]() {
        auto *line = new QFrame(status);
        line->setFrameShape(QFrame::VLine);
        line->setStyleSheet(QStringLiteral("color: #d0d4d9;"));
        layout->addWidget(line);
    };

    m_binaryLabel = new QLabel(QStringLiteral("二进制无法比较"), status);
    layout->addWidget(m_binaryLabel);
    addSeparator();

    m_sameLabel = new QLabel(QStringLiteral("相同 0"), status);
    m_changedLabel = new QLabel(QStringLiteral("差异 0"), status);
    m_insertedLabel = new QLabel(QStringLiteral("插入 0"), status);
    m_deletedLabel = new QLabel(QStringLiteral("删除 0"), status);
    m_minorLabel = new QLabel(QStringLiteral("次要 0"), status);
    m_ignoredLabel = new QLabel(QStringLiteral("忽略 0"), status);
    for (QLabel *label : {m_sameLabel, m_changedLabel, m_insertedLabel, m_deletedLabel,
                          m_minorLabel, m_ignoredLabel}) {
        layout->addWidget(label);
        addSeparator();
    }

    m_eolLabel = new QLabel(QStringLiteral("行尾 — / —"), status);
    layout->addWidget(m_eolLabel);
    addSeparator();

    m_positionLabel = new QLabel(QStringLiteral("1:1"), status);
    layout->addWidget(m_positionLabel);
    addSeparator();
    m_readOnlyLabel = new QLabel(status);
    m_readOnlyLabel->setStyleSheet(QStringLiteral("color: #b26a00;"));
    m_readOnlyLabel->hide();
    layout->addWidget(m_readOnlyLabel);
    m_loadTimeLabel = new QLabel(QStringLiteral("加载时间: 0.00 秒"), status);
    layout->addWidget(m_loadTimeLabel);
    layout->addStretch(1);

    QFont statusFont = status->font();
    statusFont.setPointSizeF(9.0);
    for (QLabel *label : {m_binaryLabel, m_sameLabel, m_changedLabel, m_insertedLabel,
                          m_deletedLabel, m_minorLabel, m_ignoredLabel, m_eolLabel,
                          m_positionLabel, m_loadTimeLabel, m_readOnlyLabel}) {
        label->setFont(statusFont);
    }

    m_sameLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_changedLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_insertedLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_deletedLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_minorLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_ignoredLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_eolLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_positionLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_loadTimeLabel->setStyleSheet(QStringLiteral("color: #333;"));
    m_statusBar = status;
    return status;
}

void TextComparePage::setPaths(const QString &left, const QString &right)
{
    m_leftPath = QDir::fromNativeSeparators(left.trimmed());
    m_rightPath = QDir::fromNativeSeparators(right.trimmed());
    if (m_leftPathBar)
        m_leftPathBar->setPath(m_leftPath);
    if (m_rightPathBar)
        m_rightPathBar->setPath(m_rightPath);

    m_viewMode = ViewMode::All;
    m_currentSection = -1;
    updateViewActions();
    loadFiles(true);
}

QString TextComparePage::sessionTitle() const
{
    return displayTitle();
}

QString TextComparePage::displayTitle() const
{
    return comparePageTitle(m_leftPath, m_rightPath, QStringLiteral("文本比较"));
}

void TextComparePage::setToolBarVisible(bool visible)
{
    if (m_toolBar)
        m_toolBar->setVisible(visible);
}

void TextComparePage::setStatusBarVisible(bool visible)
{
    if (m_statusBar)
        m_statusBar->setVisible(visible);
}

void TextComparePage::setToolBarIconSize(int size)
{
    if (m_toolBar && size > 0)
        m_toolBar->setIconSize(QSize(size, size));
}

void TextComparePage::updateEditorPlaceholders()
{
    if (m_leftEditor) {
        m_leftEditor->setPlaceholderText(
            m_leftFile.ok ? QString()
                          : (m_leftFile.error.isEmpty() ? QStringLiteral("选择文件后显示内容…")
                                                        : m_leftFile.error));
    }
    if (m_rightEditor) {
        m_rightEditor->setPlaceholderText(
            m_rightFile.ok ? QString()
                           : (m_rightFile.error.isEmpty() ? QStringLiteral("选择文件后显示内容…")
                                                          : m_rightFile.error));
    }
}

void TextComparePage::updateReadOnlyState()
{
    const auto countLines = [](const QString &text) {
        int count = 1;
        for (int i = 0; i < text.size(); ++i) {
            if (text.at(i) == QLatin1Char('\n'))
                ++count;
        }
        return count;
    };

    QString reason = m_leftFile.readOnlyReason;
    if (reason.isEmpty())
        reason = m_rightFile.readOnlyReason;
    // 二进制文件可以比较内容，但不能按文本编辑保存（否则会把字节写坏）。
    if (m_leftFile.ok && m_leftFile.binary)
        reason = QStringLiteral("二进制文件");
    else if (m_rightFile.ok && m_rightFile.binary)
        reason = QStringLiteral("二进制文件");

    if (reason.isEmpty() && m_leftFile.ok && countLines(m_leftText) > 2000000)
        reason = QStringLiteral("行数超过 200 万行");
    if (reason.isEmpty() && m_rightFile.ok && countLines(m_rightText) > 2000000)
        reason = QStringLiteral("行数超过 200 万行");

    m_readOnlyMode = !reason.isEmpty();
    m_readOnlyReason = reason;

    if (m_readOnlyMode && m_editing) {
        m_editing = false;
        if (m_editAction)
            m_editAction->setChecked(false);
        if (m_leftEditor)
            m_leftEditor->setReadOnly(true);
        if (m_rightEditor)
            m_rightEditor->setReadOnly(true);
    }

    if (m_readOnlyLabel) {
        m_readOnlyLabel->setVisible(m_readOnlyMode);
        m_readOnlyLabel->setText(m_readOnlyMode
                                     ? QStringLiteral("只读：%1").arg(m_readOnlyReason)
                                     : QString());
        m_readOnlyLabel->setToolTip(
            m_readOnlyMode
                ? QStringLiteral("文件为 %1，已自动进入只读模式；查找与差异导航仍可使用。")
                      .arg(m_readOnlyReason)
                : QString());
    }
    updateViewActions();
}

void TextComparePage::updateSyntaxHighlighters()
{
    if (!m_leftHighlighter || !m_rightHighlighter)
        return;

    if (!m_syntaxEnabled) {
        m_leftHighlighter->setLanguage(SyntaxHighlighter::Language::Plain);
        m_rightHighlighter->setLanguage(SyntaxHighlighter::Language::Plain);
        return;
    }
    m_leftHighlighter->setLanguage(SyntaxHighlighter::languageForFile(m_leftPath));
    m_rightHighlighter->setLanguage(SyntaxHighlighter::languageForFile(m_rightPath));
}

void TextComparePage::updateDisplayOptions()
{
    for (CodeEditor *editor : {m_leftEditor, m_rightEditor}) {
        if (!editor)
            continue;
        editor->setLineNumbersVisible(m_lineNumbersVisible);
        editor->setLineWrapMode(m_wordWrapEnabled ? QPlainTextEdit::WidgetWidth
                                                 : QPlainTextEdit::NoWrap);
        editor->setShowWhitespace(m_showWhitespace);
    }

    if (m_lineNumbersAction) {
        const QSignalBlocker blocker(m_lineNumbersAction);
        m_lineNumbersAction->setChecked(m_lineNumbersVisible);
    }
    if (m_wordWrapAction) {
        const QSignalBlocker blocker(m_wordWrapAction);
        m_wordWrapAction->setChecked(m_wordWrapEnabled);
    }
    if (m_whitespaceAction) {
        const QSignalBlocker blocker(m_whitespaceAction);
        m_whitespaceAction->setChecked(m_showWhitespace);
    }
    if (m_syntaxAction) {
        const QSignalBlocker blocker(m_syntaxAction);
        m_syntaxAction->setChecked(m_syntaxEnabled);
    }
}

void TextComparePage::setSyntaxHighlightEnabled(bool enabled)
{
    m_syntaxEnabled = enabled;
    updateSyntaxHighlighters();
    updateDisplayOptions();
    emit stateChanged();
}

void TextComparePage::setEditorFontSize(int pointSize)
{
    if (pointSize <= 0)
        return;
    m_editorFontSize = pointSize;
    for (CodeEditor *editor : {m_leftEditor, m_rightEditor}) {
        QFont font = editor->font();
        font.setPointSize(pointSize);
        editor->setFont(font);
        editor->setTabStopDistance(QFontMetricsF(font).horizontalAdvance(QLatin1Char(' ')) * 4.0);
    }
    emit stateChanged();
}

void TextComparePage::setDefaultEncoding(const QString &encoding)
{
    const QString clean =
        encoding == QLatin1String("自动") ? QString() : encoding.trimmed();
    if (clean == m_defaultEncoding)
        return;
    m_defaultEncoding = clean;
    if (!m_leftEncodingOverride.isEmpty() || !m_rightEncodingOverride.isEmpty())
        return;
    loadFiles(false);
}

void TextComparePage::browseLeft()
{
    const QString start = m_leftPath.isEmpty() ? QDir::homePath()
                                               : QFileInfo(m_leftPath).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择左侧文件"), start);
    if (path.isEmpty())
        return;
    m_leftPath = QDir::fromNativeSeparators(path);
    m_leftPathBar->setPath(m_leftPath);
    loadFiles(false);
}

void TextComparePage::browseRight()
{
    const QString start = m_rightPath.isEmpty() ? QDir::homePath()
                                                : QFileInfo(m_rightPath).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择右侧文件"), start);
    if (path.isEmpty())
        return;
    m_rightPath = QDir::fromNativeSeparators(path);
    m_rightPathBar->setPath(m_rightPath);
    loadFiles(false);
}

void TextComparePage::swapSides()
{
    const QString left = m_leftPath;
    const QString right = m_rightPath;
    std::swap(m_leftEncodingOverride, m_rightEncodingOverride);
    setPaths(right, left);
}

void TextComparePage::refreshCompare()
{
    loadFiles(false);
}

void TextComparePage::copySelection()
{
    CodeEditor *editor = m_leftActive ? m_leftEditor : m_rightEditor;
    if (!editor)
        return;
    const QString text = editor->textCursor().selectedText();
    if (!text.isEmpty())
        QApplication::clipboard()->setText(text);
}
