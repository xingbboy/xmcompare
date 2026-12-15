#include "textcomparepage.h"

#include "codeeditor.h"
#include "icons.h"
#include "pathbar.h"
#include "syntaxhighlighter.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <exception>

#include <algorithm>

namespace {

QString displayTitleForPaths(const QString &leftPath, const QString &rightPath)
{
    QString left = QFileInfo(leftPath).fileName();
    QString right = QFileInfo(rightPath).fileName();
    if (left.isEmpty())
        left = leftPath;
    if (right.isEmpty())
        right = rightPath;
    if (left.isEmpty() && right.isEmpty())
        return QStringLiteral("文本比较");
    if (left.isEmpty())
        return right;
    if (right.isEmpty())
        return left;
    if (left.compare(right, Qt::CaseInsensitive) == 0)
        return left;
    return QStringLiteral("%1 <-> %2").arg(left, right);
}

QVector<CodeEditor::InlineSpan> toInlineSpans(const QVector<DiffSpan> &spans)
{
    QVector<CodeEditor::InlineSpan> result;
    result.reserve(spans.size());
    for (const DiffSpan &span : spans) {
        CodeEditor::InlineSpan converted;
        converted.start = span.start;
        converted.length = span.length;
        result.append(converted);
    }
    return result;
}

QString alignModeKey(LineAlignMode mode)
{
    if (mode == LineAlignMode::ByLine)
        return QStringLiteral("byline");
    if (mode == LineAlignMode::NoPair)
        return QStringLiteral("nopair");
    return QStringLiteral("auto");
}

LineAlignMode alignModeFromKey(const QString &key)
{
    if (key == QLatin1String("byline"))
        return LineAlignMode::ByLine;
    if (key == QLatin1String("nopair"))
        return LineAlignMode::NoPair;
    return LineAlignMode::Auto;
}

QToolBar *createTextToolBar(QWidget *parent)
{
    auto *toolbar = new QToolBar(parent);
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setIconSize(QSize(24, 24));
    toolbar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    toolbar->setFixedHeight(50);
    toolbar->setObjectName(QStringLiteral("textToolBar"));
    QFont toolbarFont = toolbar->font();
    toolbarFont.setPointSizeF(8.0);
    toolbar->setFont(toolbarFont);
    toolbar->setStyleSheet(QStringLiteral(
        "QToolBar { spacing: 0px; padding: 2px 4px; }"
        "QToolButton { padding: 1px 4px; min-width: 24px; }"));
    return toolbar;
}

} // namespace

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
    m_toolBar = createTextToolBar(this);

    auto makeAction = [this](IconKind icon, const QString &text, const QString &tip) {
        auto *action = new QAction(makeIcon(icon), text, this);
        action->setToolTip(tip.isEmpty() ? text : tip);
        m_toolBar->addAction(action);
        return action;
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

// 右键菜单：动作持久存在，既供菜单展示/触发，也承担页面内快捷键。
void TextComparePage::createContextActions()
{
    auto newAction = [this](const QIcon &icon, const QString &text) {
        auto *action = new QAction(text, this);
        action->setIcon(icon);
        return action;
    };
    auto registerShortcut = [this](QAction *action, const QString &sequence) {
        action->setShortcut(QKeySequence(sequence));
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        addAction(action);
    };

    m_ctxAlignAction = newAction(QIcon(), QStringLiteral("对齐方式(&W)..."));
    registerShortcut(m_ctxAlignAction, QStringLiteral("F7"));
    connect(m_ctxAlignAction, &QAction::triggered, this, &TextComparePage::showAlignDialog);

    m_ctxIsolateAction = newAction(QIcon(), QStringLiteral("隔离(&S)"));
    m_ctxIsolateAction->setCheckable(true);
    connect(m_ctxIsolateAction, &QAction::toggled, this, [this](bool checked) {
        if (checked) {
            if (m_currentSection < 0)
                m_currentSection = activeSection();
            if (m_currentSection < 0 && !m_diff.sections.isEmpty())
                m_currentSection = 0;
            applyViewMode(ViewMode::Isolated);
        } else if (m_viewMode == ViewMode::Isolated) {
            applyViewMode(ViewMode::All);
        }
    });

    m_ctxReplaceAction = newAction(QIcon(), QStringLiteral("替换内容(&M)..."));
    connect(m_ctxReplaceAction, &QAction::triggered, this,
            &TextComparePage::showReplaceDialog);

    m_ctxCopySideAction = newAction(makeIcon(IconKind::CopySide),
                                    QStringLiteral("复制到右边(&Y)"));
    registerShortcut(m_ctxCopySideAction, QStringLiteral("Ctrl+R"));
    connect(m_ctxCopySideAction, &QAction::triggered, this,
            [this]() { copyRowsToOtherSide(false); });

    m_ctxCopyLineAction = newAction(makeIcon(IconKind::CopyLineSide),
                                    QStringLiteral("复制行到右边(&Y)"));
    registerShortcut(m_ctxCopyLineAction, QStringLiteral("Ctrl+Shift+R"));
    connect(m_ctxCopyLineAction, &QAction::triggered, this,
            [this]() { copyRowsToOtherSide(true); });

    m_ctxIndentAction = newAction(QIcon(), QStringLiteral("增加缩进(&N)"));
    registerShortcut(m_ctxIndentAction, QStringLiteral("Ctrl+Shift+I"));
    connect(m_ctxIndentAction, &QAction::triggered, this,
            [this]() { indentActiveLines(true); });

    m_ctxUnindentAction = newAction(QIcon(), QStringLiteral("减少缩进(&E)"));
    registerShortcut(m_ctxUnindentAction, QStringLiteral("Ctrl+Shift+U"));
    connect(m_ctxUnindentAction, &QAction::triggered, this,
            [this]() { indentActiveLines(false); });

    // 剪切/复制/粘贴/删除 只随菜单展示快捷键；编辑器自身已处理这些按键，
    // 这里不注册页面级快捷键，避免与 QPlainTextEdit 内置行为冲突。
    m_ctxCutAction = newAction(makeIcon(IconKind::Scissors), QStringLiteral("剪切(&T)"));
    m_ctxCutAction->setShortcut(QKeySequence::Cut);
    connect(m_ctxCutAction, &QAction::triggered, this, [this]() {
        if (CodeEditor *editor = activeEditor())
            editor->cut();
    });

    m_ctxCopyAction = newAction(makeIcon(IconKind::CopyPages), QStringLiteral("复制(&C)"));
    m_ctxCopyAction->setShortcut(QKeySequence::Copy);
    connect(m_ctxCopyAction, &QAction::triggered, this, [this]() {
        if (CodeEditor *editor = activeEditor())
            editor->copy();
    });

    m_ctxPasteAction = newAction(makeIcon(IconKind::Paste), QStringLiteral("粘贴(&P)"));
    m_ctxPasteAction->setShortcut(QKeySequence::Paste);
    connect(m_ctxPasteAction, &QAction::triggered, this, [this]() {
        if (CodeEditor *editor = activeEditor())
            editor->paste();
    });

    m_ctxDeleteAction = newAction(makeIcon(IconKind::Remove), QStringLiteral("删除(&D)"));
    connect(m_ctxDeleteAction, &QAction::triggered, this, [this]() {
        if (CodeEditor *editor = activeEditor())
            editor->textCursor().removeSelectedText();
    });

    m_ctxSelectAction = newAction(QIcon(), QStringLiteral("选择选择内容(&O)"));
    registerShortcut(m_ctxSelectAction, QStringLiteral("Ctrl+D"));
    connect(m_ctxSelectAction, &QAction::triggered, this,
            &TextComparePage::selectSectionContent);

    m_ctxCompareClipboardAction = newAction(
        QIcon(), QStringLiteral("把选择内容和剪贴板比较(&L)"));
    connect(m_ctxCompareClipboardAction, &QAction::triggered, this,
            &TextComparePage::compareSelectionWithClipboard);

    m_ctxFullEditAction = newAction(makeIcon(IconKind::Edit), QStringLiteral("完整编辑(&F)"));
    m_ctxFullEditAction->setCheckable(true);
    registerShortcut(m_ctxFullEditAction, QStringLiteral("F2"));
    connect(m_ctxFullEditAction, &QAction::toggled, this,
            [this](bool checked) { toggleEditing(checked); });

    m_ctxIgnoredAction = newAction(QIcon(), QStringLiteral("已忽略(&G)"));
    m_ctxIgnoredAction->setCheckable(true);
    connect(m_ctxIgnoredAction, &QAction::toggled, this,
            [this](bool checked) { Q_UNUSED(checked) toggleIgnoredSection(); });

    m_ctxOpenFileAction = newAction(makeIcon(IconKind::Folder),
                                    QStringLiteral("打开文件(&O)..."));
    registerShortcut(m_ctxOpenFileAction, QStringLiteral("Ctrl+O"));
    connect(m_ctxOpenFileAction, &QAction::triggered, this,
            &TextComparePage::openFileFromMenu);

    m_ctxOpenClipboardAction = newAction(QIcon(), QStringLiteral("打开剪贴板(&C)..."));
    registerShortcut(m_ctxOpenClipboardAction, QStringLiteral("Ctrl+Shift+V"));
    connect(m_ctxOpenClipboardAction, &QAction::triggered, this,
            &TextComparePage::openClipboardAsFile);

    m_ctxOpenWithMenu = new QMenu(this);
    m_ctxOpenWithMenu->addAction(QStringLiteral("内置文本编辑器"), this, [this]() {
        if (CodeEditor *editor = activeEditor()) {
            editor->setFocus();
            editor->ensureCursorVisible();
        }
    });
    m_ctxOpenWithMenu->addAction(QStringLiteral("系统默认程序"), this,
                                 &TextComparePage::openActiveWithSystemProgram);
    m_ctxOpenWithAction = newAction(QIcon(), QStringLiteral("打开方式(&W)"));
    m_ctxOpenWithAction->setMenu(m_ctxOpenWithMenu);

    m_ctxSaveAction = newAction(makeIcon(IconKind::Save), QStringLiteral("保存文件(&S)"));
    m_ctxSaveAction->setShortcut(QKeySequence::Save);
    connect(m_ctxSaveAction, &QAction::triggered, this, &TextComparePage::saveEditedFiles);

    m_ctxSaveAsAction = newAction(QIcon(), QStringLiteral("保存文件为(&A)..."));
    registerShortcut(m_ctxSaveAsAction, QStringLiteral("F12"));
    connect(m_ctxSaveAsAction, &QAction::triggered, this,
            &TextComparePage::saveActiveSideAs);

    m_ctxExplorerMenu = new QMenu(this);
    m_ctxExplorerMenu->addAction(QStringLiteral("打开所在文件夹"), this,
                                 &TextComparePage::revealActiveInExplorer);
    m_ctxExplorerMenu->addAction(QStringLiteral("复制完整路径"), this,
                                 &TextComparePage::copyActivePathToClipboard);
    m_ctxExplorerAction = newAction(QIcon(), QStringLiteral("资源管理器(&X)"));
    m_ctxExplorerAction->setMenu(m_ctxExplorerMenu);

    m_contextMenu = new QMenu(this);
}

void TextComparePage::showEditorContextMenu(bool leftSide, const QPoint &globalPos)
{
    CodeEditor *editor = leftSide ? m_leftEditor : m_rightEditor;
    if (!editor)
        return;

    setActiveSide(leftSide);
    editor->setFocus(Qt::MouseFocusReason);

    // 右键点在选区之外时把光标移到点击处；点在选区内保留原选区。
    const QPoint local = editor->mapFromGlobal(globalPos);
    const QTextCursor clicked = editor->cursorForPosition(local);
    const QTextCursor current = editor->textCursor();
    const bool insideSelection = current.hasSelection()
        && clicked.position() >= current.selectionStart()
        && clicked.position() <= current.selectionEnd();
    if (!insideSelection)
        editor->setTextCursor(clicked);

    const int section = activeSection();
    if (section >= 0)
        m_currentSection = section;

    updateContextActions();
    populateContextMenu(m_contextMenu);
    m_contextMenu->exec(globalPos);
}

void TextComparePage::populateContextMenu(QMenu *menu)
{
    if (!menu)
        return;
    menu->clear();

    menu->addAction(m_ctxAlignAction);
    menu->addAction(m_ctxIsolateAction);
    menu->addSeparator();
    menu->addAction(m_ctxReplaceAction);
    menu->addSeparator();
    menu->addAction(m_ctxCopySideAction);
    menu->addAction(m_ctxCopyLineAction);
    menu->addAction(m_ctxIndentAction);
    menu->addAction(m_ctxUnindentAction);
    menu->addSeparator();
    menu->addAction(m_ctxCutAction);
    menu->addAction(m_ctxCopyAction);
    menu->addAction(m_ctxPasteAction);
    menu->addAction(m_ctxDeleteAction);
    menu->addSeparator();
    menu->addAction(m_ctxSelectAction);
    menu->addAction(m_ctxCompareClipboardAction);
    menu->addSeparator();
    menu->addAction(m_ctxFullEditAction);
    menu->addAction(m_ctxIgnoredAction);
    menu->addSeparator();
    menu->addAction(m_ctxOpenFileAction);
    menu->addAction(m_ctxOpenClipboardAction);
    menu->addAction(m_ctxOpenWithAction);
    menu->addSeparator();
    menu->addAction(m_ctxSaveAction);
    menu->addAction(m_ctxSaveAsAction);
    menu->addAction(m_ctxExplorerAction);
}

void TextComparePage::updateContextActions()
{
    if (!m_ctxAlignAction)
        return;

    const bool bothOk = m_leftFile.ok && m_rightFile.ok;
    const bool anyOk = m_leftFile.ok || m_rightFile.ok;
    const bool activeSideOk = m_leftActive ? m_leftFile.ok : m_rightFile.ok;
    const bool readOnly = m_readOnlyMode;
    const bool editing = m_editing;
    const bool hasSelection = activeHasSelection();
    const int section = activeSection();
    const bool hasSection = section >= 0;
    const bool clipboardHasText = !QApplication::clipboard()->text().isEmpty();
    const int activeLine = activeLineNumber();

    bool activeLineInRow = false;
    for (const DiffRow &row : m_diff.rows) {
        const int line = m_leftActive ? row.leftLine : row.rightLine;
        if (activeLine > 0 && line == activeLine) {
            activeLineInRow = true;
            break;
        }
    }

    m_ctxAlignAction->setEnabled(bothOk);
    m_ctxIsolateAction->setEnabled(!m_diff.sections.isEmpty());
    {
        const QSignalBlocker blocker(m_ctxIsolateAction);
        m_ctxIsolateAction->setChecked(m_viewMode == ViewMode::Isolated);
    }
    m_ctxReplaceAction->setEnabled(anyOk && !readOnly && (hasSelection || hasSection));

    if (m_leftActive) {
        m_ctxCopySideAction->setText(QStringLiteral("复制到右边(&Y)"));
        m_ctxCopySideAction->setIcon(makeIcon(IconKind::CopySide));
        m_ctxCopyLineAction->setText(QStringLiteral("复制行到右边(&Y)"));
        m_ctxCopyLineAction->setIcon(makeIcon(IconKind::CopyLineSide));
    } else {
        m_ctxCopySideAction->setText(QStringLiteral("复制到左边(&Y)"));
        m_ctxCopySideAction->setIcon(makeIcon(IconKind::CopySideLeft));
        m_ctxCopyLineAction->setText(QStringLiteral("复制行到左边(&Y)"));
        m_ctxCopyLineAction->setIcon(makeIcon(IconKind::CopyLineSideLeft));
    }
    m_ctxCopySideAction->setEnabled(bothOk && hasSection && !readOnly);
    m_ctxCopyLineAction->setEnabled(bothOk && hasSection && !readOnly && activeLineInRow);

    m_ctxIndentAction->setEnabled(activeSideOk && !readOnly);
    m_ctxUnindentAction->setEnabled(activeSideOk && !readOnly);

    m_ctxCutAction->setEnabled(editing && hasSelection);
    m_ctxCopyAction->setEnabled(hasSelection);
    m_ctxPasteAction->setEnabled(editing && clipboardHasText && !readOnly);
    m_ctxDeleteAction->setEnabled(editing && hasSelection);
    m_ctxSelectAction->setEnabled(hasSection);
    m_ctxCompareClipboardAction->setEnabled(hasSelection && clipboardHasText);

    {
        const QSignalBlocker blocker(m_ctxFullEditAction);
        m_ctxFullEditAction->setChecked(editing);
    }
    m_ctxFullEditAction->setEnabled(!readOnly);

    m_ctxIgnoredAction->setEnabled(hasSection);
    {
        const QSignalBlocker blocker(m_ctxIgnoredAction);
        m_ctxIgnoredAction->setChecked(hasSection && sectionIgnored(section));
    }

    m_ctxOpenFileAction->setEnabled(true);
    m_ctxOpenClipboardAction->setEnabled(clipboardHasText);
    m_ctxOpenWithAction->setEnabled(activeSideOk);
    m_ctxSaveAction->setEnabled(editing && (m_leftDirty || m_rightDirty));
    m_ctxSaveAsAction->setEnabled(activeSideOk);
    m_ctxExplorerAction->setEnabled(activeSideOk);
}

int TextComparePage::activeLineNumber() const
{
    CodeEditor *editor = activeEditor();
    if (!editor)
        return -1;
    const int block = editor->textCursor().blockNumber();
    const int line = editor->lineNumberForBlock(block);
    return line > 0 ? line : -1;
}

int TextComparePage::sectionIndexAtLine(int lineNumber) const
{
    if (lineNumber <= 0)
        return -1;
    for (int i = 0; i < m_diff.sections.size(); ++i) {
        const DiffSection &section = m_diff.sections.at(i);
        for (int row = section.firstRow; row <= section.lastRow && row < m_diff.rows.size(); ++row) {
            const DiffRow &diffRow = m_diff.rows.at(row);
            const int line = m_leftActive ? diffRow.leftLine : diffRow.rightLine;
            if (line == lineNumber)
                return i;
        }
    }
    return -1;
}

int TextComparePage::activeSection() const
{
    return sectionIndexAtLine(activeLineNumber());
}

bool TextComparePage::activeHasSelection() const
{
    CodeEditor *editor = activeEditor();
    return editor && editor->textCursor().hasSelection();
}

void TextComparePage::ensureEditing()
{
    if (m_readOnlyMode || m_editing)
        return;
    toggleEditing(true);
}

void TextComparePage::replaceSideText(bool leftSide, const QString &text)
{
    CodeEditor *editor = leftSide ? m_leftEditor : m_rightEditor;
    if (!editor)
        return;

    m_loading = true;
    editor->setPlainText(text);
    m_loading = false;
    if (leftSide) {
        m_leftText = text;
        m_leftDirty = true;
    } else {
        m_rightText = text;
        m_rightDirty = true;
    }

    const int leftScroll = m_leftEditor ? m_leftEditor->verticalScrollBar()->value() : 0;
    const int rightScroll = m_rightEditor ? m_rightEditor->verticalScrollBar()->value() : 0;
    recomputeDiff();
    applyViewMode(ViewMode::All);
    m_syncingScroll = true;
    if (m_leftEditor)
        m_leftEditor->verticalScrollBar()->setValue(
            qMin(leftScroll, m_leftEditor->verticalScrollBar()->maximum()));
    if (m_rightEditor)
        m_rightEditor->verticalScrollBar()->setValue(
            qMin(rightScroll, m_rightEditor->verticalScrollBar()->maximum()));
    m_syncingScroll = false;
    updateInfoLabels();
    updateStatusBar();
    updateContextActions();
    emit stateChanged();
}

void TextComparePage::copyRowsToOtherSide(bool lineOnly)
{
    if (!m_leftFile.ok || !m_rightFile.ok)
        return;

    const bool sourceLeft = m_leftActive;
    const bool targetLeft = !sourceLeft;
    const int sectionIndex = activeSection();
    if (sectionIndex < 0)
        return;

    int firstRow = 0;
    int lastRow = 0;
    if (lineOnly) {
        const int line = activeLineNumber();
        firstRow = -1;
        for (int i = 0; i < m_diff.rows.size(); ++i) {
            const int rowLine = sourceLeft ? m_diff.rows.at(i).leftLine : m_diff.rows.at(i).rightLine;
            if (rowLine > 0 && rowLine == line) {
                firstRow = i;
                lastRow = i;
                break;
            }
        }
        if (firstRow < 0)
            return;
    } else {
        const DiffSection &section = m_diff.sections.at(sectionIndex);
        firstRow = section.firstRow;
        lastRow = section.lastRow;
    }

    const QStringList sourceLines = TextCompareEngine::splitLines(currentText(sourceLeft));
    QStringList targetLines = TextCompareEngine::splitLines(currentText(targetLeft));
    const bool trailingNewline = currentText(targetLeft).endsWith(QLatin1Char('\n'));

    QVector<int> sourceLineNumbers;
    QVector<int> targetLineNumbers;
    for (int row = firstRow; row <= lastRow && row < m_diff.rows.size(); ++row) {
        const DiffRow &diffRow = m_diff.rows.at(row);
        const int sourceLine = sourceLeft ? diffRow.leftLine : diffRow.rightLine;
        const int targetLine = sourceLeft ? diffRow.rightLine : diffRow.leftLine;
        if (sourceLine > 0)
            sourceLineNumbers.append(sourceLine);
        if (targetLine > 0)
            targetLineNumbers.append(targetLine);
    }
    if (sourceLineNumbers.isEmpty())
        return;

    QStringList slice;
    for (int line : sourceLineNumbers) {
        if (line >= 1 && line <= sourceLines.size())
            slice.append(sourceLines.at(line - 1));
    }

    int from = 0;
    int removeCount = 0;
    if (!targetLineNumbers.isEmpty()) {
        from = qBound(0, targetLineNumbers.first() - 1, targetLines.size());
        removeCount = targetLineNumbers.last() - targetLineNumbers.first() + 1;
        removeCount = qBound(0, removeCount, targetLines.size() - from);
    } else {
        int insertAfter = 0;
        for (int row = firstRow - 1; row >= 0; --row) {
            const int line = sourceLeft ? m_diff.rows.at(row).rightLine
                                        : m_diff.rows.at(row).leftLine;
            if (line > 0) {
                insertAfter = line;
                break;
            }
        }
        from = qBound(0, insertAfter, targetLines.size());
    }
    targetLines = targetLines.mid(0, from) + slice + targetLines.mid(from + removeCount);

    QString newText = targetLines.join(QLatin1Char('\n'));
    if (trailingNewline)
        newText.append(QLatin1Char('\n'));

    ensureEditing();
    replaceSideText(targetLeft, newText);
    setActiveSide(sourceLeft);
    if (CodeEditor *source = activeEditor())
        source->setFocus();
    emit stateChanged();
}

void TextComparePage::replaceActiveRange(const QString &text, bool sectionRangeOnly)
{
    Q_UNUSED(sectionRangeOnly)
    CodeEditor *editor = activeEditor();
    if (!editor || m_readOnlyMode)
        return;

    // 先记录选区与区段：切换视图会重建编辑器内容，之后按行号重新定位。
    const QTextDocument *documentBefore = editor->document();
    const QTextCursor cursorBefore = editor->textCursor();
    const bool hadSelection = cursorBefore.hasSelection();
    int startLine = 0;
    int endLine = 0;
    int startColumn = 0;
    int endColumn = 0;
    if (hadSelection) {
        const QTextBlock startBlock = documentBefore->findBlock(cursorBefore.selectionStart());
        const QTextBlock endBlock = documentBefore->findBlock(cursorBefore.selectionEnd());
        startLine = editor->lineNumberForBlock(startBlock.blockNumber());
        endLine = editor->lineNumberForBlock(endBlock.blockNumber());
        startColumn = cursorBefore.selectionStart() - startBlock.position();
        endColumn = cursorBefore.selectionEnd() - endBlock.position();
    }
    const int capturedSection = activeSection();
    const int capturedLine = activeLineNumber();
    const bool activeWasLeft = m_leftActive;

    ensureEditing();
    setActiveSide(activeWasLeft);
    editor = activeEditor();
    if (!editor)
        return;

    QTextDocument *document = editor->document();
    QTextCursor target(document);

    if (hadSelection && startLine > 0 && endLine > 0) {
        const int startBlock = editor->blockForLineNumber(startLine);
        const int endBlock = editor->blockForLineNumber(endLine);
        if (startBlock < 0 || endBlock < 0)
            return;
        target.setPosition(document->findBlockByNumber(startBlock).position() + startColumn);
        target.setPosition(document->findBlockByNumber(endBlock).position() + endColumn,
                           QTextCursor::KeepAnchor);
    } else {
        QVector<int> lines;
        if (capturedSection >= 0 && capturedSection < m_diff.sections.size()) {
            const DiffSection &section = m_diff.sections.at(capturedSection);
            for (int row = section.firstRow; row <= section.lastRow && row < m_diff.rows.size();
                 ++row) {
                const DiffRow &diffRow = m_diff.rows.at(row);
                const int line = activeWasLeft ? diffRow.leftLine : diffRow.rightLine;
                if (line > 0)
                    lines.append(line);
            }
        }
        if (lines.isEmpty() && capturedLine > 0)
            lines.append(capturedLine);
        if (lines.isEmpty())
            return;

        const int firstBlock = editor->blockForLineNumber(lines.first());
        const int lastBlock = editor->blockForLineNumber(lines.last());
        if (firstBlock < 0 || lastBlock < 0)
            return;

        target.setPosition(document->findBlockByNumber(firstBlock).position());
        const QTextBlock last = document->findBlockByNumber(lastBlock);
        int end = last.position() + last.length();
        if (end > document->characterCount() - 1)
            end = document->characterCount() - 1;
        target.setPosition(end, QTextCursor::KeepAnchor);
    }

    target.insertText(text);
    editor->setTextCursor(target);
    editor->setFocus();

    if (m_editTimer)
        m_editTimer->stop();
    recomputeDiff();
    applyAllHighlights();
    updateStatusBar();
    updateContextActions();
    emit stateChanged();
}

void TextComparePage::showAlignDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("对齐方式"));
    dialog.setMinimumWidth(380);

    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral("差异区段内左右行的配对方式："), &dialog);
    layout->addWidget(hint);

    auto *autoRadio = new QRadioButton(QStringLiteral("自动对齐（按内容匹配，默认）"), &dialog);
    auto *byLineRadio = new QRadioButton(QStringLiteral("逐行对齐（从首个差异起按行号配对）"),
                                         &dialog);
    auto *noPairRadio = new QRadioButton(QStringLiteral("不对齐孤立行（只标记删除 / 插入）"),
                                         &dialog);
    layout->addWidget(autoRadio);
    layout->addWidget(byLineRadio);
    layout->addWidget(noPairRadio);

    if (m_options.align == LineAlignMode::ByLine)
        byLineRadio->setChecked(true);
    else if (m_options.align == LineAlignMode::NoPair)
        noPairRadio->setChecked(true);
    else
        autoRadio->setChecked(true);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    if (byLineRadio->isChecked())
        m_options.align = LineAlignMode::ByLine;
    else if (noPairRadio->isChecked())
        m_options.align = LineAlignMode::NoPair;
    else
        m_options.align = LineAlignMode::Auto;

    recomputeDiff();
    applyViewMode(m_viewMode);
    updateViewActions();
    updateContextActions();
    emit stateChanged();
}

void TextComparePage::showReplaceDialog()
{
    CodeEditor *editor = activeEditor();
    if (!editor)
        return;

    QString initial;
    QTextCursor cursor = editor->textCursor();
    if (cursor.hasSelection()) {
        initial = cursor.selectedText();
        initial.replace(QChar(0x2029), QLatin1Char('\n'));
    } else {
        const int sectionIndex = activeSection();
        const QStringList lines = TextCompareEngine::splitLines(currentText(m_leftActive));
        if (sectionIndex >= 0) {
            const DiffSection &section = m_diff.sections.at(sectionIndex);
            QStringList slice;
            for (int row = section.firstRow; row <= section.lastRow && row < m_diff.rows.size();
                 ++row) {
                const DiffRow &diffRow = m_diff.rows.at(row);
                const int line = m_leftActive ? diffRow.leftLine : diffRow.rightLine;
                if (line >= 1 && line <= lines.size())
                    slice.append(lines.at(line - 1));
            }
            initial = slice.join(QLatin1Char('\n'));
        }
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("替换内容"));
    dialog.setMinimumSize(520, 360);

    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(
        QStringLiteral("替换当前选区；没有选区时替换当前差异区段在活动侧的内容。"),
        &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *edit = new QPlainTextEdit(&dialog);
    edit->setPlainText(initial);
    edit->selectAll();
    layout->addWidget(edit, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const QString replacement = edit->toPlainText();
    replaceActiveRange(replacement, false);
}

void TextComparePage::compareSelectionWithClipboard()
{
    CodeEditor *editor = activeEditor();
    if (!editor)
        return;
    QString selection = editor->textCursor().selectedText();
    selection.replace(QChar(0x2029), QLatin1Char('\n'));
    const QString clipboardText = QApplication::clipboard()->text();
    if (selection.isEmpty() || clipboardText.isEmpty())
        return;

    TextFileData selectionFile;
    selectionFile.ok = true;
    selectionFile.text = selection;
    TextFileData clipboardFile;
    clipboardFile.ok = true;
    clipboardFile.text = clipboardText;

    const DiffResult result = m_engine.compare(selectionFile, clipboardFile, m_options);

    auto shorten = [](const QString &line) {
        return line.size() > 100 ? line.left(97) + QStringLiteral("...") : line;
    };
    const QStringList selectionLines = TextCompareEngine::splitLines(selection);
    const QStringList clipboardLines = TextCompareEngine::splitLines(clipboardText);
    QStringList report;
    for (int i = 0; i < result.rows.size() && report.size() < 200; ++i) {
        const DiffRow &row = result.rows.at(i);
        const QString left = row.leftLine > 0 && row.leftLine <= selectionLines.size()
            ? shorten(selectionLines.at(row.leftLine - 1))
            : QString();
        const QString right = row.rightLine > 0 && row.rightLine <= clipboardLines.size()
            ? shorten(clipboardLines.at(row.rightLine - 1))
            : QString();
        if (row.type == DiffRowType::Change)
            report.append(QStringLiteral("行 %1 ↔ %2\n  - %3\n  + %4")
                              .arg(row.leftLine)
                              .arg(row.rightLine)
                              .arg(left, right));
        else if (row.type == DiffRowType::LeftOnly)
            report.append(QStringLiteral("行 %1 仅在选择内容中：%2").arg(row.leftLine).arg(left));
        else if (row.type == DiffRowType::RightOnly)
            report.append(QStringLiteral("行 %1 仅在剪贴板中：%2").arg(row.rightLine).arg(right));
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("把选择内容和剪贴板比较"));
    dialog.setMinimumSize(640, 460);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel(
        QStringLiteral("选择内容 %1 行，剪贴板 %2 行；相同 %3 行，差异 %4 行，"
                       "仅选择内容 %5 行，仅剪贴板 %6 行。")
            .arg(TextCompareEngine::splitLines(selection).size())
            .arg(TextCompareEngine::splitLines(clipboardText).size())
            .arg(result.equalLines)
            .arg(result.changedLines)
            .arg(result.deletedLines)
            .arg(result.insertedLines),
        &dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    auto *view = new QPlainTextEdit(&dialog);
    view->setReadOnly(true);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::TypeWriter);
    view->setFont(mono);
    view->setPlainText(report.isEmpty() ? QStringLiteral("（两侧内容完全相同）")
                                        : report.join(QLatin1Char('\n')));
    layout->addWidget(view, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    dialog.exec();
}

void TextComparePage::indentActiveLines(bool increase)
{
    CodeEditor *editor = activeEditor();
    if (!editor || m_readOnlyMode)
        return;

    // 先按行号记录作用范围：切换视图会重建编辑器内容。
    QTextDocument *documentBefore = editor->document();
    const QTextCursor cursorBefore = editor->textCursor();
    int firstLine = 0;
    int lastLine = 0;
    if (cursorBefore.hasSelection()) {
        const QTextBlock startBlock = documentBefore->findBlock(cursorBefore.selectionStart());
        const QTextBlock endBlock = documentBefore->findBlock(cursorBefore.selectionEnd());
        firstLine = editor->lineNumberForBlock(startBlock.blockNumber());
        lastLine = editor->lineNumberForBlock(endBlock.blockNumber());
        if (endBlock.position() == cursorBefore.selectionEnd() && lastLine > firstLine)
            --lastLine;
    } else {
        firstLine = editor->lineNumberForBlock(cursorBefore.blockNumber());
        lastLine = firstLine;
    }
    const bool activeWasLeft = m_leftActive;

    ensureEditing();
    setActiveSide(activeWasLeft);
    editor = activeEditor();
    if (!editor || firstLine <= 0 || lastLine <= 0)
        return;

    QTextDocument *document = editor->document();
    const int firstBlock = editor->blockForLineNumber(firstLine);
    const int lastBlock = editor->blockForLineNumber(lastLine);
    if (firstBlock < 0 || lastBlock < 0)
        return;

    QTextCursor group(document);
    group.beginEditBlock();
    for (int blockNumber = firstBlock; blockNumber <= lastBlock; ++blockNumber) {
        const QTextBlock block = document->findBlockByNumber(blockNumber);
        if (!block.isValid())
            continue;
        QTextCursor blockCursor(block);
        if (increase) {
            blockCursor.insertText(QStringLiteral("    "));
        } else {
            const QString text = block.text();
            int remove = 0;
            if (text.startsWith(QLatin1Char('\t'))) {
                remove = 1;
            } else {
                while (remove < 4 && remove < text.size()
                       && text.at(remove) == QLatin1Char(' ')) {
                    ++remove;
                }
            }
            if (remove > 0) {
                blockCursor.setPosition(block.position() + remove, QTextCursor::KeepAnchor);
                blockCursor.removeSelectedText();
            }
        }
    }
    group.endEditBlock();

    if (m_editTimer)
        m_editTimer->stop();
    recomputeDiff();
    applyAllHighlights();
    updateStatusBar();
    updateContextActions();
    emit stateChanged();
}

void TextComparePage::selectSectionContent()
{
    CodeEditor *editor = activeEditor();
    const int sectionIndex = activeSection();
    if (!editor || sectionIndex < 0)
        return;

    const DiffSection &section = m_diff.sections.at(sectionIndex);
    int firstLine = -1;
    int lastLine = -1;
    for (int row = section.firstRow; row <= section.lastRow && row < m_diff.rows.size(); ++row) {
        const DiffRow &diffRow = m_diff.rows.at(row);
        const int line = m_leftActive ? diffRow.leftLine : diffRow.rightLine;
        if (line > 0) {
            if (firstLine < 0)
                firstLine = line;
            lastLine = line;
        }
    }
    if (firstLine < 0)
        return;

    const int firstBlock = editor->blockForLineNumber(firstLine);
    const int lastBlock = editor->blockForLineNumber(lastLine);
    if (firstBlock < 0 || lastBlock < 0)
        return;

    QTextDocument *document = editor->document();
    QTextCursor cursor(document);
    cursor.setPosition(document->findBlockByNumber(firstBlock).position());
    const QTextBlock last = document->findBlockByNumber(lastBlock);
    const int end = last.position() + last.length() - 1;
    cursor.setPosition(qMax(cursor.position(), end), QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->setFocus();
    editor->ensureCursorVisible();
    updateContextActions();
}

void TextComparePage::toggleIgnoredSection()
{
    const int sectionIndex = activeSection();
    if (sectionIndex < 0)
        return;

    const DiffSection &section = m_diff.sections.at(sectionIndex);
    const int restoreLine = m_leftActive ? section.firstLeftLine : section.firstRightLine;
    const QString key = sectionKey(section);
    if (m_ignoredSectionKeys.contains(key))
        m_ignoredSectionKeys.remove(key);
    else
        m_ignoredSectionKeys.insert(key);

    applyIgnoreState();
    if (m_viewMode == ViewMode::All) {
        // 全部视图只需重画高亮；保持光标位置，勾选态随当前区段继续可读。
        applyAllHighlights();
        if (restoreLine > 0)
            scrollEditorToLine(activeEditor(), restoreLine);
    } else {
        applyViewMode(m_viewMode);
    }
    updateViewActions();
    updateContextActions();
    updateStatusBar();
    emit stateChanged();
}

bool TextComparePage::sectionIgnored(int index) const
{
    if (index < 0 || index >= m_diff.sections.size())
        return false;
    return m_ignoredSectionKeys.contains(sectionKey(m_diff.sections.at(index)));
}

QString TextComparePage::sectionKey(const DiffSection &section) const
{
    return QStringLiteral("%1:%2:%3:%4")
        .arg(section.firstLeftLine)
        .arg(section.lastLeftLine)
        .arg(section.firstRightLine)
        .arg(section.lastRightLine);
}

void TextComparePage::applyIgnoreState()
{
    m_ignoredRowIndexes.clear();
    for (int index = 0; index < m_diff.sections.size(); ++index) {
        const DiffSection &section = m_diff.sections.at(index);
        if (!m_ignoredSectionKeys.contains(sectionKey(section)))
            continue;
        for (int row = section.firstRow; row <= section.lastRow; ++row)
            m_ignoredRowIndexes.insert(row);
    }

    int equalLines = 0;
    int changedLines = 0;
    int insertedLines = 0;
    int deletedLines = 0;
    int minorLines = 0;
    bool hasDifferences = false;
    for (int index = 0; index < m_diff.rows.size(); ++index) {
        const DiffRow &row = m_diff.rows.at(index);
        if (row.minor && m_options.showMinor)
            ++minorLines;
        if (row.type == DiffRowType::Equal || m_ignoredRowIndexes.contains(index)) {
            ++equalLines;
            continue;
        }
        hasDifferences = true;
        if (row.type == DiffRowType::Change)
            ++changedLines;
        else if (row.type == DiffRowType::LeftOnly)
            ++deletedLines;
        else if (row.type == DiffRowType::RightOnly)
            ++insertedLines;
    }
    m_diff.equalLines = equalLines;
    m_diff.changedLines = changedLines;
    m_diff.insertedLines = insertedLines;
    m_diff.deletedLines = deletedLines;
    m_diff.minorLines = minorLines;
    m_diff.hasDifferences = hasDifferences;
}

QVector<int> TextComparePage::navigableSectionIndexes() const
{
    QVector<int> result;
    for (int index = 0; index < m_diff.sections.size(); ++index) {
        if (!sectionIgnored(index))
            result.append(index);
    }
    return result;
}

void TextComparePage::openFileFromMenu()
{
    if (m_leftActive)
        browseLeft();
    else
        browseRight();
}

void TextComparePage::openClipboardAsFile()
{
    const QString text = QApplication::clipboard()->text();
    if (text.isEmpty())
        return;

    const QString path =
        QDir(QDir::tempPath()).filePath(QStringLiteral("xmcompare-clipboard.txt"));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        showErrorDialog(this, QStringLiteral("打开剪贴板"), file.errorString());
        return;
    }
    file.write(text.toUtf8());
    if (!file.commit()) {
        showErrorDialog(this, QStringLiteral("打开剪贴板"), file.errorString());
        return;
    }

    if (m_leftActive) {
        m_leftPath = path;
        if (m_leftPathBar)
            m_leftPathBar->setPath(path);
    } else {
        m_rightPath = path;
        if (m_rightPathBar)
            m_rightPathBar->setPath(path);
    }
    loadFiles(false);
}

void TextComparePage::openActiveWithSystemProgram()
{
    const QString path = m_leftActive ? m_leftPath : m_rightPath;
    if (path.isEmpty())
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void TextComparePage::saveActiveSideAs()
{
    const QString path = m_leftActive ? m_leftPath : m_rightPath;
    if (path.isEmpty())
        return;

    const QString target = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存文件为"), path);
    if (target.isEmpty())
        return;

    const TextFileData &data = m_leftActive ? m_leftFile : m_rightFile;
    QByteArray bom;
    if (data.raw.startsWith("\xEF\xBB\xBF"))
        bom = QByteArray("\xEF\xBB\xBF");
    else if (data.raw.startsWith("\xFF\xFE"))
        bom = QByteArray("\xFF\xFE");
    else if (data.raw.startsWith("\xFE\xFF"))
        bom = QByteArray("\xFE\xFF");

    QString error;
    if (!writeTextToPath(target, currentText(m_leftActive), data.encoding, data.eol, bom,
                         &error)) {
        showErrorDialog(this, QStringLiteral("保存文件为"), error);
        return;
    }

    if (m_leftActive) {
        m_leftPath = QDir::fromNativeSeparators(target);
        if (m_leftPathBar)
            m_leftPathBar->setPath(m_leftPath);
    } else {
        m_rightPath = QDir::fromNativeSeparators(target);
        if (m_rightPathBar)
            m_rightPathBar->setPath(m_rightPath);
    }
    reloadPreservingView();
}

void TextComparePage::revealActiveInExplorer()
{
    const QString path = m_leftActive ? m_leftPath : m_rightPath;
    if (path.isEmpty())
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}

void TextComparePage::copyActivePathToClipboard()
{
    const QString path = m_leftActive ? m_leftPath : m_rightPath;
    if (path.isEmpty())
        return;
    QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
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
    return displayTitleForPaths(m_leftPath, m_rightPath);
}

void TextComparePage::loadFiles(bool initialLoad)
{
    Q_UNUSED(initialLoad)

    QElapsedTimer timer;
    timer.start();

    m_editing = false;
    if (m_editAction)
        m_editAction->setChecked(false);
    if (m_leftEditor) {
        m_leftEditor->setReadOnly(true);
        m_rightEditor->setReadOnly(true);
    }

    QString error;
    const QString leftOverride =
        m_leftEncodingOverride.isEmpty() ? m_defaultEncoding : m_leftEncodingOverride;
    const QString rightOverride =
        m_rightEncodingOverride.isEmpty() ? m_defaultEncoding : m_rightEncodingOverride;
    try {
        m_engine.loadFile(m_leftPath, leftOverride, &m_leftFile, &error);
        m_engine.loadFile(m_rightPath, rightOverride, &m_rightFile, &error);

        m_leftText = m_leftFile.ok ? m_leftFile.text : QString();
        m_rightText = m_rightFile.ok ? m_rightFile.text : QString();
        m_leftDirty = false;
        m_rightDirty = false;
        m_currentSection = -1;

        m_loading = true;
        cancelChunkedFill();
        m_pendingScrollLeft = -1;
        m_pendingScrollRight = -1;
        m_leftEditor->clear();
        m_rightEditor->clear();
        m_loading = false;

        updateEditorPlaceholders();
        recomputeDiff();
        applyViewMode(m_viewMode);
        updateReadOnlyState();
        updateSyntaxHighlighters();
        updateDisplayOptions();
        updateInfoLabels();
    } catch (const std::exception &exception) {
        m_loading = false;
        m_leftFile.ok = false;
        m_rightFile.ok = false;
        m_leftText.clear();
        m_rightText.clear();
        showErrorDialog(this, QStringLiteral("文本比较"),
                        QString::fromUtf8(exception.what()));
    } catch (...) {
        m_loading = false;
        showErrorDialog(this, QStringLiteral("文本比较"), QStringLiteral("加载文件时发生未知错误"));
    }

    m_lastLoadMs = static_cast<int>(timer.elapsed());
    updateStatusBar();

    emit pathsChanged(m_leftPath, m_rightPath);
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

void TextComparePage::recomputeDiff()
{
    m_diff = m_engine.compare(currentFile(true), currentFile(false), m_options);
    applyIgnoreState();
    m_currentSection = -1;
}

TextFileData TextComparePage::currentFile(bool leftSide) const
{
    TextFileData data = leftSide ? m_leftFile : m_rightFile;
    if (!data.ok)
        return data;
    data.text = currentText(leftSide);
    return data;
}

QString TextComparePage::currentText(bool leftSide) const
{
    return leftSide ? m_leftText : m_rightText;
}

void TextComparePage::applyViewMode(ViewMode mode, bool preserveScroll)
{
    Q_UNUSED(preserveScroll)

    if (mode != ViewMode::All && m_editing) {
        m_editing = false;
        m_editAction->setChecked(false);
        m_leftEditor->setReadOnly(true);
        m_rightEditor->setReadOnly(true);
    }

    m_viewMode = mode;
    if (mode == ViewMode::All && !m_foldingEnabled)
        buildAllView();
    else if (mode == ViewMode::All)
        buildFoldedView();
    else
        buildFilteredView();

    updateBookmarkMarkers();
    updateViewActions();
    updateContextActions();
    updateStatusBar();
}

void TextComparePage::buildAllView()
{
    cancelChunkedFill();

    m_foldMarkerRow.clear();
    m_foldMarkerCount.clear();

    m_loading = true;
    m_leftEditor->setLineNumberMap({});
    m_rightEditor->setLineNumberMap({});
    m_sectionBlockLeft.clear();
    m_sectionBlockRight.clear();

    const QStringList leftLines = TextCompareEngine::splitLines(m_leftText);
    const QStringList rightLines = TextCompareEngine::splitLines(m_rightText);

    constexpr int kChunkThresholdLines = 3000;
    const int totalLines = qMax(leftLines.size(), rightLines.size());
    if (totalLines <= kChunkThresholdLines) {
        m_leftEditor->setPlainText(m_leftText);
        m_rightEditor->setPlainText(m_rightText);
        m_loading = false;
        applyAllHighlights();
    } else {
        m_leftEditor->clear();
        m_rightEditor->clear();
        m_fillLeftLines = leftLines;
        m_fillRightLines = rightLines;
        m_fillIndex = 0;
        m_leftEditor->setUpdatesEnabled(false);
        m_rightEditor->setUpdatesEnabled(false);
        startChunkedFill();
    }

    m_leftEditor->verticalScrollBar()->setValue(0);
    m_rightEditor->verticalScrollBar()->setValue(0);
}

void TextComparePage::startChunkedFill()
{
    if (!m_fillTimer) {
        m_fillTimer = new QTimer(this);
        m_fillTimer->setInterval(0);
        connect(m_fillTimer, &QTimer::timeout, this, &TextComparePage::fillChunk);
    }
    m_fillTimer->start();
}

void TextComparePage::fillChunk()
{
    constexpr int kChunkLines = 1500;
    const int total = qMax(m_fillLeftLines.size(), m_fillRightLines.size());

    auto appendRange = [](CodeEditor *editor, const QStringList &lines, int from, int to) {
        if (!editor || from >= lines.size())
            return;
        const int last = qMin(to, lines.size());
        QString chunk;
        for (int i = from; i < last; ++i) {
            if (i > from)
                chunk.append(QLatin1Char('\n'));
            chunk.append(lines.at(i));
        }
        if (chunk.isEmpty())
            return;
        QTextCursor cursor(editor->document());
        cursor.movePosition(QTextCursor::End);
        if (from > 0)
            cursor.insertText(QStringLiteral("\n") + chunk);
        else
            cursor.insertText(chunk);
    };

    const int end = qMin(total, m_fillIndex + kChunkLines);
    appendRange(m_leftEditor, m_fillLeftLines, m_fillIndex, end);
    appendRange(m_rightEditor, m_fillRightLines, m_fillIndex, end);
    m_fillIndex = end;

    if (m_fillIndex < total) {
        if (m_loadTimeLabel)
            m_loadTimeLabel->setText(
                QStringLiteral("分段加载 %1 / %2 行").arg(m_fillIndex).arg(total));
        return;
    }

    m_fillTimer->stop();
    m_fillLeftLines.clear();
    m_fillRightLines.clear();
    m_leftEditor->setUpdatesEnabled(true);
    m_rightEditor->setUpdatesEnabled(true);
    m_leftEditor->moveCursor(QTextCursor::Start);
    m_rightEditor->moveCursor(QTextCursor::Start);
    m_loading = false;
    applyAllHighlights();

    if (m_pendingScrollLeft >= 0 || m_pendingScrollRight >= 0) {
        m_syncingScroll = true;
        if (m_pendingScrollLeft >= 0)
            m_leftEditor->verticalScrollBar()->setValue(m_pendingScrollLeft);
        if (m_pendingScrollRight >= 0)
            m_rightEditor->verticalScrollBar()->setValue(m_pendingScrollRight);
        m_syncingScroll = false;
        m_pendingScrollLeft = -1;
        m_pendingScrollRight = -1;
    }

    updateStatusBar();
}

void TextComparePage::cancelChunkedFill()
{
    if (m_fillTimer && m_fillTimer->isActive())
        m_fillTimer->stop();
    m_fillLeftLines.clear();
    m_fillRightLines.clear();
    m_fillIndex = 0;
    if (m_leftEditor)
        m_leftEditor->setUpdatesEnabled(true);
    if (m_rightEditor)
        m_rightEditor->setUpdatesEnabled(true);
    m_loading = false;
}

void TextComparePage::applyAllHighlights()
{
    QSet<int> changedLeft;
    QSet<int> changedRight;
    QSet<int> minorLeft;
    QSet<int> minorRight;
    QHash<int, QVector<CodeEditor::InlineSpan>> changeSpansLeft;
    QHash<int, QVector<CodeEditor::InlineSpan>> changeSpansRight;
    QHash<int, QVector<CodeEditor::InlineSpan>> minorSpansLeft;
    QHash<int, QVector<CodeEditor::InlineSpan>> minorSpansRight;

    for (int rowIndex = 0; rowIndex < m_diff.rows.size(); ++rowIndex) {
        const DiffRow &row = m_diff.rows.at(rowIndex);
        if (m_ignoredRowIndexes.contains(rowIndex))
            continue;
        const bool minorRow = row.minor && m_options.showMinor;
        if (row.type != DiffRowType::Equal) {
            if (row.leftLine > 0)
                changedLeft.insert(row.leftLine - 1);
            if (row.rightLine > 0)
                changedRight.insert(row.rightLine - 1);
        }
        if (minorRow) {
            if (row.leftLine > 0)
                minorLeft.insert(row.leftLine - 1);
            if (row.rightLine > 0)
                minorRight.insert(row.rightLine - 1);
        }

        const bool showSpans = row.type == DiffRowType::Change
            || (row.type == DiffRowType::Equal && minorRow);
        if (!showSpans)
            continue;
        if (row.leftLine > 0 && !row.leftSpans.isEmpty()) {
            auto &target = minorRow ? minorSpansLeft : changeSpansLeft;
            target.insert(row.leftLine - 1, toInlineSpans(row.leftSpans));
        }
        if (row.rightLine > 0 && !row.rightSpans.isEmpty()) {
            auto &target = minorRow ? minorSpansRight : changeSpansRight;
            target.insert(row.rightLine - 1, toInlineSpans(row.rightSpans));
        }
    }

    m_leftEditor->setDiffHighlights(changedLeft, minorLeft, changeSpansLeft, minorSpansLeft);
    m_rightEditor->setDiffHighlights(changedRight, minorRight, changeSpansRight,
                                     minorSpansRight);
}

void TextComparePage::buildFilteredView()
{
    cancelChunkedFill();

    const QStringList leftLines = TextCompareEngine::splitLines(m_leftText);
    const QStringList rightLines = TextCompareEngine::splitLines(m_rightText);

    QVector<int> rowSection(m_diff.rows.size(), -1);
    for (int i = 0; i < m_diff.sections.size(); ++i) {
        const DiffSection &section = m_diff.sections.at(i);
        for (int row = section.firstRow; row <= section.lastRow; ++row) {
            if (row >= 0 && row < rowSection.size())
                rowSection[row] = i;
        }
    }

    QVector<int> selectedRows;
    if (m_viewMode == ViewMode::Isolated) {
        // 隔离：只显示当前差异区段。
        if (m_currentSection >= 0 && m_currentSection < m_diff.sections.size()) {
            const DiffSection &section = m_diff.sections.at(m_currentSection);
            for (int i = section.firstRow; i <= section.lastRow && i < m_diff.rows.size(); ++i)
                selectedRows.append(i);
        }
    } else {
        for (int i = 0; i < m_diff.rows.size(); ++i) {
            const DiffRow &row = m_diff.rows.at(i);
            const bool ignoredRow = m_ignoredRowIndexes.contains(i);
            if (m_viewMode == ViewMode::Differences) {
                // 已忽略的差异不再作为差异显示。
                if (ignoredRow)
                    continue;
                if (row.type != DiffRowType::Equal || (row.minor && m_options.showMinor))
                    selectedRows.append(i);
            } else if (m_viewMode == ViewMode::Conflicts) {
                if (ignoredRow)
                    continue;
                const int section = rowSection.value(i, -1);
                if (section >= 0 && sectionIsConflict(m_diff.sections.at(section)))
                    selectedRows.append(i);
            } else {
                // 已忽略的区段按相同行处理。
                if ((row.type == DiffRowType::Equal || ignoredRow)
                    && !(row.minor && m_options.showMinor))
                    selectedRows.append(i);
            }
        }
    }

    m_sectionBlockLeft = QVector<int>(m_diff.sections.size(), -1);
    m_sectionBlockRight = QVector<int>(m_diff.sections.size(), -1);

    QStringList outLeft;
    QStringList outRight;
    QVector<int> mapLeft;
    QVector<int> mapRight;
    QSet<int> changedLeft;
    QSet<int> changedRight;
    QSet<int> minorLeft;
    QSet<int> minorRight;
    QHash<int, QVector<CodeEditor::InlineSpan>> changeSpansLeft;
    QHash<int, QVector<CodeEditor::InlineSpan>> changeSpansRight;
    QHash<int, QVector<CodeEditor::InlineSpan>> minorSpansLeft;
    QHash<int, QVector<CodeEditor::InlineSpan>> minorSpansRight;

    int previousRow = -2;
    for (int rowIndex : selectedRows) {
        if (previousRow >= 0 && rowIndex > previousRow + 1) {
            const QString separator = QStringLiteral("··········  跳过 %1 行  ··········")
                                          .arg(rowIndex - previousRow - 1);
            outLeft.append(separator);
            outRight.append(separator);
            mapLeft.append(0);
            mapRight.append(0);
        }

        const DiffRow &row = m_diff.rows.at(rowIndex);
        QString leftText;
        QString rightText;
        if (row.leftLine > 0 && row.leftLine <= leftLines.size())
            leftText = leftLines.at(row.leftLine - 1);
        if (row.rightLine > 0 && row.rightLine <= rightLines.size())
            rightText = rightLines.at(row.rightLine - 1);

        outLeft.append(leftText);
        outRight.append(rightText);
        mapLeft.append(row.leftLine > 0 ? row.leftLine : 0);
        mapRight.append(row.rightLine > 0 ? row.rightLine : 0);

        const int block = outLeft.size() - 1;
        const int sectionIndex = rowSection.value(rowIndex, -1);
        const bool ignoredRow = m_ignoredRowIndexes.contains(rowIndex);

        if (!ignoredRow && row.type != DiffRowType::Equal) {
            if (row.leftLine > 0) {
                changedLeft.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockLeft.value(sectionIndex) < 0)
                    m_sectionBlockLeft[sectionIndex] = block;
            }
            if (row.rightLine > 0) {
                changedRight.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockRight.value(sectionIndex) < 0)
                    m_sectionBlockRight[sectionIndex] = block;
            }
        }
        if (!ignoredRow && row.minor && m_options.showMinor) {
            if (row.leftLine > 0) {
                minorLeft.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockLeft.value(sectionIndex) < 0)
                    m_sectionBlockLeft[sectionIndex] = block;
            }
            if (row.rightLine > 0) {
                minorRight.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockRight.value(sectionIndex) < 0)
                    m_sectionBlockRight[sectionIndex] = block;
            }
        }

        const bool minorRow = !ignoredRow && row.minor && m_options.showMinor;
        const bool showSpans = row.type == DiffRowType::Change
            || (row.type == DiffRowType::Equal && minorRow);
        if (showSpans && row.leftLine > 0 && !row.leftSpans.isEmpty()) {
            auto &target = minorRow ? minorSpansLeft : changeSpansLeft;
            target.insert(block, toInlineSpans(row.leftSpans));
        }
        if (showSpans && row.rightLine > 0 && !row.rightSpans.isEmpty()) {
            auto &target = minorRow ? minorSpansRight : changeSpansRight;
            target.insert(block, toInlineSpans(row.rightSpans));
        }

        previousRow = rowIndex;
    }

    if (outLeft.isEmpty()) {
        QString message = QStringLiteral("（没有相同行）");
        if (m_viewMode == ViewMode::Differences)
            message = QStringLiteral("（没有差异）");
        else if (m_viewMode == ViewMode::Conflicts)
            message = QStringLiteral("（没有冲突区段）");
        else if (m_viewMode == ViewMode::Isolated)
            message = QStringLiteral("（没有可隔离的差异区段）");
        outLeft.append(message);
        outRight.append(message);
        mapLeft.append(0);
        mapRight.append(0);
    }

    m_loading = true;
    m_leftEditor->setPlainText(outLeft.join(QLatin1Char('\n')));
    m_rightEditor->setPlainText(outRight.join(QLatin1Char('\n')));
    m_loading = false;

    m_leftEditor->setLineNumberMap(mapLeft);
    m_rightEditor->setLineNumberMap(mapRight);
    m_leftEditor->setDiffHighlights(changedLeft, minorLeft, changeSpansLeft, minorSpansLeft);
    m_rightEditor->setDiffHighlights(changedRight, minorRight, changeSpansRight,
                                     minorSpansRight);

    updateBookmarkMarkers();
    m_leftEditor->verticalScrollBar()->setValue(0);
    m_rightEditor->verticalScrollBar()->setValue(0);
}

int TextComparePage::visibleRowCount() const
{
    return m_leftEditor ? m_leftEditor->blockCount() : 0;
}

bool TextComparePage::sectionIsConflict(const DiffSection &section) const
{
    for (int row = section.firstRow; row <= section.lastRow; ++row) {
        if (row < 0 || row >= m_diff.rows.size())
            continue;
        if (m_diff.rows.at(row).type == DiffRowType::Change)
            return true;
    }
    return false;
}

int TextComparePage::conflictCount() const
{
    int count = 0;
    for (const DiffSection &section : m_diff.sections) {
        if (sectionIsConflict(section))
            ++count;
    }
    return count;
}

void TextComparePage::buildFoldedView()
{
    cancelChunkedFill();

    const QStringList leftLines = TextCompareEngine::splitLines(m_leftText);
    const QStringList rightLines = TextCompareEngine::splitLines(m_rightText);

    QVector<int> rowSection(m_diff.rows.size(), -1);
    for (int i = 0; i < m_diff.sections.size(); ++i) {
        const DiffSection &section = m_diff.sections.at(i);
        for (int row = section.firstRow; row <= section.lastRow; ++row) {
            if (row >= 0 && row < rowSection.size())
                rowSection[row] = i;
        }
    }

    m_sectionBlockLeft = QVector<int>(m_diff.sections.size(), -1);
    m_sectionBlockRight = QVector<int>(m_diff.sections.size(), -1);
    m_foldMarkerRow.clear();
    m_foldMarkerCount.clear();

    QStringList outLeft;
    QStringList outRight;
    QVector<int> mapLeft;
    QVector<int> mapRight;
    QSet<int> changedLeft;
    QSet<int> changedRight;
    QSet<int> minorLeft;
    QSet<int> minorRight;
    QHash<int, QVector<CodeEditor::InlineSpan>> changeSpansLeft;
    QHash<int, QVector<CodeEditor::InlineSpan>> changeSpansRight;
    QHash<int, QVector<CodeEditor::InlineSpan>> minorSpansLeft;
    QHash<int, QVector<CodeEditor::InlineSpan>> minorSpansRight;

    const auto rowIsFoldableEqual = [this](const DiffRow &row) {
        return row.type == DiffRowType::Equal && !(row.minor && m_options.showMinor);
    };

    const auto appendRow = [&](int rowIndex) {
        const DiffRow &row = m_diff.rows.at(rowIndex);
        QString leftText;
        QString rightText;
        if (row.leftLine > 0 && row.leftLine <= leftLines.size())
            leftText = leftLines.at(row.leftLine - 1);
        if (row.rightLine > 0 && row.rightLine <= rightLines.size())
            rightText = rightLines.at(row.rightLine - 1);

        outLeft.append(leftText);
        outRight.append(rightText);
        mapLeft.append(row.leftLine > 0 ? row.leftLine : 0);
        mapRight.append(row.rightLine > 0 ? row.rightLine : 0);

        const int block = outLeft.size() - 1;
        const int sectionIndex = rowSection.value(rowIndex, -1);
        const bool ignoredRow = m_ignoredRowIndexes.contains(rowIndex);
        const bool minorRow = !ignoredRow && row.minor && m_options.showMinor;

        if (!ignoredRow && row.type != DiffRowType::Equal) {
            if (row.leftLine > 0) {
                changedLeft.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockLeft.value(sectionIndex) < 0)
                    m_sectionBlockLeft[sectionIndex] = block;
            }
            if (row.rightLine > 0) {
                changedRight.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockRight.value(sectionIndex) < 0)
                    m_sectionBlockRight[sectionIndex] = block;
            }
        }
        if (minorRow) {
            if (row.leftLine > 0) {
                minorLeft.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockLeft.value(sectionIndex) < 0)
                    m_sectionBlockLeft[sectionIndex] = block;
            }
            if (row.rightLine > 0) {
                minorRight.insert(block);
                if (sectionIndex >= 0 && m_sectionBlockRight.value(sectionIndex) < 0)
                    m_sectionBlockRight[sectionIndex] = block;
            }
        }

        const bool showSpans = row.type == DiffRowType::Change
            || (row.type == DiffRowType::Equal && minorRow);
        if (showSpans && row.leftLine > 0 && !row.leftSpans.isEmpty()) {
            auto &target = minorRow ? minorSpansLeft : changeSpansLeft;
            target.insert(block, toInlineSpans(row.leftSpans));
        }
        if (showSpans && row.rightLine > 0 && !row.rightSpans.isEmpty()) {
            auto &target = minorRow ? minorSpansRight : changeSpansRight;
            target.insert(block, toInlineSpans(row.rightSpans));
        }
    };

    constexpr int kFoldThreshold = 6;
    int index = 0;
    while (index < m_diff.rows.size()) {
        if (!rowIsFoldableEqual(m_diff.rows.at(index))) {
            appendRow(index);
            ++index;
            continue;
        }

        int end = index;
        while (end + 1 < m_diff.rows.size() && rowIsFoldableEqual(m_diff.rows.at(end + 1)))
            ++end;

        const int runLength = end - index + 1;
        if (runLength < kFoldThreshold || m_expandedFoldStarts.contains(index)) {
            for (int row = index; row <= end; ++row)
                appendRow(row);
        } else {
            const QString marker =
                QStringLiteral("⋯ 相同 %1 行（双击展开）⋯").arg(runLength);
            const int block = outLeft.size();
            outLeft.append(marker);
            outRight.append(marker);
            mapLeft.append(0);
            mapRight.append(0);
            m_foldMarkerRow.insert(block, index);
            m_foldMarkerCount.insert(block, runLength);
        }
        index = end + 1;
    }

    if (outLeft.isEmpty()) {
        outLeft.append(QStringLiteral("（没有内容）"));
        outRight.append(QStringLiteral("（没有内容）"));
        mapLeft.append(0);
        mapRight.append(0);
    }

    m_loading = true;
    QString leftDisplay = outLeft.join(QLatin1Char('\n'));
    QString rightDisplay = outRight.join(QLatin1Char('\n'));
    // 与普通视图一致，保留原文末尾换行对应的空行。
    if (m_leftText.endsWith(QLatin1Char('\n')))
        leftDisplay.append(QLatin1Char('\n'));
    if (m_rightText.endsWith(QLatin1Char('\n')))
        rightDisplay.append(QLatin1Char('\n'));
    m_leftEditor->setPlainText(leftDisplay);
    m_rightEditor->setPlainText(rightDisplay);
    m_loading = false;

    m_leftEditor->setLineNumberMap(mapLeft);
    m_rightEditor->setLineNumberMap(mapRight);
    m_leftEditor->setDiffHighlights(changedLeft, minorLeft, changeSpansLeft, minorSpansLeft);
    m_rightEditor->setDiffHighlights(changedRight, minorRight, changeSpansRight,
                                     minorSpansRight);

    updateBookmarkMarkers();
    m_leftEditor->verticalScrollBar()->setValue(0);
    m_rightEditor->verticalScrollBar()->setValue(0);
}

void TextComparePage::setFoldingEnabled(bool enabled)
{
    if (m_foldingEnabled == enabled) {
        updateViewActions();
        return;
    }
    if (enabled && m_editing)
        toggleEditing(false);

    m_foldingEnabled = enabled;
    if (enabled) {
        // 先折叠全部可折叠区块，便于快速浏览；可逐段双击展开。
        m_expandedFoldStarts.clear();
        if (m_viewMode != ViewMode::All)
            applyViewMode(ViewMode::All);
        else
            buildFoldedView();
    } else {
        m_expandedFoldStarts.clear();
        applyViewMode(m_viewMode);
    }
    updateViewActions();
    emit stateChanged();
}

void TextComparePage::expandAllFolds()
{
    if (!m_foldingEnabled) {
        setFoldingEnabled(true);
        return;
    }
    // 每段相同区块都以“首个相同行下标”为键。
    int index = 0;
    while (index < m_diff.rows.size()) {
        const DiffRow &row = m_diff.rows.at(index);
        if (row.type != DiffRowType::Equal || (row.minor && m_options.showMinor)) {
            ++index;
            continue;
        }
        int end = index;
        while (end + 1 < m_diff.rows.size() && m_diff.rows.at(end + 1).type == DiffRowType::Equal
               && !(m_diff.rows.at(end + 1).minor && m_options.showMinor)) {
            ++end;
        }
        if (end - index + 1 >= 6)
            m_expandedFoldStarts.insert(index);
        index = end + 1;
    }
    buildFoldedView();
    emit stateChanged();
}

void TextComparePage::collapseAllFolds()
{
    if (!m_foldingEnabled) {
        setFoldingEnabled(true);
        return;
    }
    m_expandedFoldStarts.clear();
    buildFoldedView();
    emit stateChanged();
}

void TextComparePage::updateInfoLabels()
{
    auto makeInfo = [](const TextFileData &data) {
        if (!data.ok)
            return data.error.isEmpty() ? QStringLiteral("未选择文件") : data.error;
        return QStringLiteral("%1    %2字节    %3    %4    %5")
            .arg(formatDateTime(data.modified), formatBytesExact(data.size), data.typeName,
                 displayEncodingName(data.encoding), data.eol);
    };

    if (m_leftInfoLabel) {
        m_leftInfoLabel->setText(makeInfo(m_leftFile));
        m_leftInfoLabel->setToolTip(m_leftPath.isEmpty()
                                        ? QString()
                                        : QDir::toNativeSeparators(m_leftPath));
        m_leftInfoLabel->setStyleSheet(m_leftFile.ok ? QStringLiteral("color: #444;")
                                                     : QStringLiteral("color: #b00020;"));
    }
    if (m_rightInfoLabel) {
        m_rightInfoLabel->setText(makeInfo(m_rightFile));
        m_rightInfoLabel->setToolTip(m_rightPath.isEmpty()
                                         ? QString()
                                         : QDir::toNativeSeparators(m_rightPath));
        m_rightInfoLabel->setStyleSheet(m_rightFile.ok ? QStringLiteral("color: #444;")
                                                      : QStringLiteral("color: #b00020;"));
    }
}

void TextComparePage::updateStatusBar()
{
    if (!m_binaryLabel)
        return;

    if (m_leftFile.ok && m_rightFile.ok) {
        const bool same = m_leftFile.raw == m_rightFile.raw;
        m_binaryLabel->setText(same ? QStringLiteral("≡ 二进制相同")
                                    : QStringLiteral("≠ 二进制不同"));
        m_binaryLabel->setStyleSheet(same ? QStringLiteral("color: #333;")
                                          : QStringLiteral("color: #c62828;"));
    } else {
        m_binaryLabel->setText(QStringLiteral("· 二进制无法比较"));
        m_binaryLabel->setStyleSheet(QStringLiteral("color: #666;"));
    }

    m_sameLabel->setText(QStringLiteral("相同 %1").arg(m_diff.equalLines));
    m_changedLabel->setText(QStringLiteral("差异 %1").arg(m_diff.changedLines));
    m_insertedLabel->setText(QStringLiteral("插入 %1").arg(m_diff.insertedLines));
    m_deletedLabel->setText(QStringLiteral("删除 %1").arg(m_diff.deletedLines));
    m_minorLabel->setText(QStringLiteral("次要 %1").arg(m_diff.minorLines));
    if (m_ignoredLabel)
        m_ignoredLabel->setText(QStringLiteral("忽略 %1").arg(m_ignoredRowIndexes.size()));

    if (m_eolLabel) {
        auto eolName = [](const QString &eol) {
            if (eol == QLatin1String("PC"))
                return QStringLiteral("CRLF");
            if (eol == QLatin1String("Unix"))
                return QStringLiteral("LF");
            if (eol == QLatin1String("Mac"))
                return QStringLiteral("CR");
            return eol.isEmpty() ? QStringLiteral("—") : eol;
        };
        const QString leftEol = m_leftFile.ok ? eolName(m_leftFile.eol) : QStringLiteral("—");
        const QString rightEol = m_rightFile.ok ? eolName(m_rightFile.eol) : QStringLiteral("—");
        m_eolLabel->setText(QStringLiteral("行尾 %1 / %2").arg(leftEol, rightEol));

        const bool differs = m_leftFile.ok && m_rightFile.ok
            && m_leftFile.eol != m_rightFile.eol;
        if (differs) {
            m_eolLabel->setStyleSheet(QStringLiteral("color: #c62828;"));
            m_eolLabel->setToolTip(QStringLiteral("两侧行尾不一致：左侧 %1，右侧 %2。"
                                                  "文本内容按行比较，行尾差异单独提示。")
                                       .arg(leftEol, rightEol));
        } else {
            m_eolLabel->setStyleSheet(QStringLiteral("color: #333;"));
            m_eolLabel->setToolTip(QStringLiteral("两侧行尾一致：%1").arg(leftEol));
        }
    }

    if (m_leftDirty || m_rightDirty) {
        m_loadTimeLabel->setText(QStringLiteral("已修改（未保存）"));
        m_loadTimeLabel->setStyleSheet(QStringLiteral("color: #ef6c00;"));
    } else {
        m_loadTimeLabel->setText(QStringLiteral("加载时间: %1 秒")
                                     .arg(m_lastLoadMs / 1000.0, 0, 'f', 2));
        m_loadTimeLabel->setStyleSheet(QStringLiteral("color: #333;"));
    }

    updateCursorPosition();
    emit stateChanged();
}

void TextComparePage::updateCursorPosition()
{
    if (!m_positionLabel || !m_leftEditor || !m_rightEditor)
        return;
    CodeEditor *editor = m_leftActive ? m_leftEditor : m_rightEditor;
    const QTextCursor cursor = editor->textCursor();
    const int line = editor->lineNumberForBlock(cursor.blockNumber());
    const int column = cursor.positionInBlock() + 1;
    m_positionLabel->setText(line > 0 ? QStringLiteral("%1:%2").arg(line).arg(column)
                                      : QStringLiteral("-:%1").arg(column));
}

void TextComparePage::updateViewActions()
{
    if (!m_allAction)
        return;

    const QSignalBlocker blockerAll(m_allAction);
    const QSignalBlocker blockerDiff(m_diffAction);
    const QSignalBlocker blockerSame(m_sameAction);
    const QSignalBlocker blockerConflict(m_conflictAction);
    const QSignalBlocker blockerMinor(m_minorAction);
    const QSignalBlocker blockerUpDown(m_upDownAction);
    const QSignalBlocker blockerEdit(m_editAction);
    const QSignalBlocker blockerFold(m_foldAction);

    m_allAction->setChecked(m_viewMode == ViewMode::All);
    m_diffAction->setChecked(m_viewMode == ViewMode::Differences);
    m_sameAction->setChecked(m_viewMode == ViewMode::Same);
    m_conflictAction->setChecked(m_viewMode == ViewMode::Conflicts);
    m_minorAction->setChecked(m_options.showMinor);
    m_upDownAction->setChecked(m_syncScroll);
    m_editAction->setChecked(m_editing);
    m_editAction->setEnabled(m_viewMode == ViewMode::All && !m_readOnlyMode);
    if (m_foldAction)
        m_foldAction->setChecked(m_foldingEnabled);
    if (m_expandAllFoldsAction)
        m_expandAllFoldsAction->setEnabled(m_foldingEnabled);
    if (m_collapseAllFoldsAction)
        m_collapseAllFoldsAction->setEnabled(m_foldingEnabled);

    const bool hasSections =
        m_viewMode != ViewMode::Same && !navigableSectionIndexes().isEmpty();
    m_prevSectionAction->setEnabled(hasSections);
    m_nextSectionAction->setEnabled(hasSections);
    m_partialAction->setEnabled(hasSections);

    const bool canCopySections = hasSections && m_leftFile.ok && m_rightFile.ok;
    if (m_copyToLeftAction)
        m_copyToLeftAction->setEnabled(canCopySections);
    if (m_copyToRightAction)
        m_copyToRightAction->setEnabled(canCopySections);
    if (m_copyAllAction)
        m_copyAllAction->setEnabled(canCopySections);
    if (m_mergeAction)
        m_mergeAction->setEnabled(canCopySections);
    if (m_saveAction)
        m_saveAction->setEnabled(m_editing && (m_leftDirty || m_rightDirty));
    if (m_toggleBookmarkAction)
        m_toggleBookmarkAction->setEnabled(m_leftFile.ok || m_rightFile.ok);
    if (m_nextBookmarkAction)
        m_nextBookmarkAction->setEnabled(!m_bookmarkLines.isEmpty());
    if (m_prevBookmarkAction)
        m_prevBookmarkAction->setEnabled(!m_bookmarkLines.isEmpty());
    if (m_readOnlyLabel && m_readOnlyMode)
        m_readOnlyLabel->setText(QStringLiteral("只读：%1").arg(m_readOnlyReason));
    updateContextActions();
}

void TextComparePage::updateEncodingActions()
{
    auto updateGroup = [](QActionGroup *group, const QString &overrideName) {
        if (!group)
            return;
        const QString active = overrideName.isEmpty() ? QStringLiteral("自动") : overrideName;
        for (QAction *action : group->actions())
            action->setChecked(action->data().toString() == active);
    };
    updateGroup(m_leftEncodingGroup, m_leftEncodingOverride);
    updateGroup(m_rightEncodingGroup, m_rightEncodingOverride);
}

QString TextComparePage::viewModeKey(ViewMode mode)
{
    switch (mode) {
    case ViewMode::Differences:
        return QStringLiteral("differences");
    case ViewMode::Same:
        return QStringLiteral("same");
    case ViewMode::Conflicts:
        return QStringLiteral("conflicts");
    case ViewMode::Isolated:
        return QStringLiteral("isolated");
    case ViewMode::All:
    default:
        return QStringLiteral("all");
    }
}

TextComparePage::ViewMode TextComparePage::viewModeFromKey(const QString &key, ViewMode fallback)
{
    if (key == QLatin1String("differences"))
        return ViewMode::Differences;
    if (key == QLatin1String("same"))
        return ViewMode::Same;
    if (key == QLatin1String("conflicts"))
        return ViewMode::Conflicts;
    if (key == QLatin1String("isolated"))
        return ViewMode::Isolated;
    if (key == QLatin1String("all"))
        return ViewMode::All;
    return fallback;
}

QJsonObject TextComparePage::sessionOptions() const
{
    QJsonObject options;
    options.insert(QStringLiteral("ignoreCase"), m_options.ignoreCase);
    options.insert(QStringLiteral("ignoreWhitespace"), m_options.ignoreWhitespace);
    options.insert(QStringLiteral("showMinor"), m_options.showMinor);
    options.insert(QStringLiteral("alignMode"), alignModeKey(m_options.align));
    options.insert(QStringLiteral("leftEncoding"), m_leftEncodingOverride);
    options.insert(QStringLiteral("rightEncoding"), m_rightEncodingOverride);
    options.insert(QStringLiteral("viewMode"), viewModeKey(m_viewMode));
    options.insert(QStringLiteral("syncScroll"), m_syncScroll);
    options.insert(QStringLiteral("fontSize"), m_editorFontSize);
    options.insert(QStringLiteral("syntaxHighlight"), m_syntaxEnabled);
    options.insert(QStringLiteral("folding"), m_foldingEnabled);
    options.insert(QStringLiteral("lineNumbers"), m_lineNumbersVisible);
    options.insert(QStringLiteral("wordWrap"), m_wordWrapEnabled);
    options.insert(QStringLiteral("showWhitespace"), m_showWhitespace);
    return options;
}

void TextComparePage::applySessionOptions(const QJsonObject &options)
{
    if (options.isEmpty())
        return;

    const QJsonObject before = sessionOptions();

    m_options.ignoreCase = options.value(QStringLiteral("ignoreCase")).toBool(m_options.ignoreCase);
    m_options.ignoreWhitespace =
        options.value(QStringLiteral("ignoreWhitespace")).toBool(m_options.ignoreWhitespace);
    m_options.showMinor = options.value(QStringLiteral("showMinor")).toBool(m_options.showMinor);
    m_options.align =
        alignModeFromKey(options.value(QStringLiteral("alignMode")).toString());
    m_leftEncodingOverride = options.value(QStringLiteral("leftEncoding")).toString();
    m_rightEncodingOverride = options.value(QStringLiteral("rightEncoding")).toString();
    m_syncScroll = options.value(QStringLiteral("syncScroll")).toBool(m_syncScroll);
    m_syntaxEnabled = options.value(QStringLiteral("syntaxHighlight")).toBool(m_syntaxEnabled);
    m_foldingEnabled = options.value(QStringLiteral("folding")).toBool(m_foldingEnabled);
    m_lineNumbersVisible =
        options.value(QStringLiteral("lineNumbers")).toBool(m_lineNumbersVisible);
    m_wordWrapEnabled = options.value(QStringLiteral("wordWrap")).toBool(m_wordWrapEnabled);
    m_showWhitespace =
        options.value(QStringLiteral("showWhitespace")).toBool(m_showWhitespace);

    const int fontSize = options.value(QStringLiteral("fontSize")).toInt(m_editorFontSize);
    if (fontSize > 0 && fontSize != m_editorFontSize)
        setEditorFontSize(fontSize);

    const ViewMode mode =
        viewModeFromKey(options.value(QStringLiteral("viewMode")).toString(), ViewMode::All);

    // 恢复会话时页面已加载过一次文件：只有影响读取/差异结果的选项变化才需要重读，
    // 纯显示类选项（视图模式、字号、着色、折叠、行号等）不必重复读盘。
    const QJsonObject after = sessionOptions();
    const bool encodingChanged =
        before.value(QStringLiteral("leftEncoding")) != after.value(QStringLiteral("leftEncoding"))
        || before.value(QStringLiteral("rightEncoding"))
            != after.value(QStringLiteral("rightEncoding"));
    const bool diffOptionsChanged =
        before.value(QStringLiteral("ignoreCase")) != after.value(QStringLiteral("ignoreCase"))
        || before.value(QStringLiteral("ignoreWhitespace"))
            != after.value(QStringLiteral("ignoreWhitespace"))
        || before.value(QStringLiteral("showMinor")) != after.value(QStringLiteral("showMinor"))
        || before.value(QStringLiteral("alignMode")) != after.value(QStringLiteral("alignMode"));

    if (encodingChanged)
        loadFiles(false);
    else if (diffOptionsChanged) {
        recomputeDiff();
        applyAllHighlights();
    }
    applyViewMode(mode);
    updateDisplayOptions();
    updateSyntaxHighlighters();
    updateViewActions();
    updateEncodingActions();
}

QJsonObject TextComparePage::viewState() const
{
    QJsonObject state;
    state.insert(QStringLiteral("currentSection"), m_currentSection);
    state.insert(QStringLiteral("leftScroll"),
                 m_leftEditor ? m_leftEditor->verticalScrollBar()->value() : 0);
    state.insert(QStringLiteral("rightScroll"),
                 m_rightEditor ? m_rightEditor->verticalScrollBar()->value() : 0);

    QList<int> bookmarkLines = m_bookmarkLines.values();
    std::sort(bookmarkLines.begin(), bookmarkLines.end());
    QJsonArray bookmarks;
    for (int line : bookmarkLines)
        bookmarks.append(line);
    state.insert(QStringLiteral("bookmarks"), bookmarks);

    QStringList ignoredKeys = m_ignoredSectionKeys.values();
    std::sort(ignoredKeys.begin(), ignoredKeys.end());
    QJsonArray ignored;
    for (const QString &key : ignoredKeys)
        ignored.append(key);
    state.insert(QStringLiteral("ignoredSections"), ignored);
    return state;
}

void TextComparePage::applyViewState(const QJsonObject &state)
{
    if (state.isEmpty() || !m_leftEditor || !m_rightEditor)
        return;

    m_currentSection = state.value(QStringLiteral("currentSection")).toInt(-1);

    m_bookmarkLines.clear();
    const QJsonArray bookmarks = state.value(QStringLiteral("bookmarks")).toArray();
    for (const QJsonValue &value : bookmarks) {
        const int line = value.toInt();
        if (line > 0)
            m_bookmarkLines.insert(line);
    }
    updateBookmarkMarkers();

    m_ignoredSectionKeys.clear();
    const QJsonArray ignored = state.value(QStringLiteral("ignoredSections")).toArray();
    for (const QJsonValue &value : ignored) {
        const QString key = value.toString();
        if (!key.isEmpty())
            m_ignoredSectionKeys.insert(key);
    }
    applyIgnoreState();
    updateContextActions();
    // 隔离视图只显示当前区段：区段号恢复后要重新生成视图，否则会得到空内容。
    if (m_viewMode == ViewMode::Isolated)
        applyViewMode(ViewMode::Isolated);

    const int leftValue = state.value(QStringLiteral("leftScroll")).toInt(0);
    const int rightValue = state.value(QStringLiteral("rightScroll")).toInt(0);
    m_pendingScrollLeft = leftValue;
    m_pendingScrollRight = rightValue;
    m_syncingScroll = true;
    m_leftEditor->verticalScrollBar()->setValue(leftValue);
    m_rightEditor->verticalScrollBar()->setValue(rightValue);
    m_syncingScroll = false;
}

void TextComparePage::syncScroll(int value, bool fromLeft)
{
    if (!m_syncScroll || m_syncingScroll)
        return;

    CodeEditor *source = fromLeft ? m_leftEditor : m_rightEditor;
    CodeEditor *other = fromLeft ? m_rightEditor : m_leftEditor;
    if (!source || !other)
        return;

    m_syncingScroll = true;
    QSignalBlocker blocker(other->verticalScrollBar());
    if (m_viewMode == ViewMode::All) {
        const int sourceMax = source->verticalScrollBar()->maximum();
        const int otherMax = other->verticalScrollBar()->maximum();
        if (sourceMax > 0 && otherMax > 0)
            other->verticalScrollBar()->setValue(qRound(value * 1.0 / sourceMax * otherMax));
        else
            other->verticalScrollBar()->setValue(0);
    } else {
        other->verticalScrollBar()->setValue(qMin(value, other->verticalScrollBar()->maximum()));
    }
    m_syncingScroll = false;
}

void TextComparePage::scrollEditorToLine(CodeEditor *editor, int lineNumber)
{
    if (!editor)
        return;
    scrollEditorToBlock(editor, editor->blockForLineNumber(lineNumber));
}

void TextComparePage::scrollEditorToBlock(CodeEditor *editor, int blockNumber)
{
    if (!editor || blockNumber < 0)
        return;
    const QTextBlock block = editor->document()->findBlockByNumber(blockNumber);
    if (!block.isValid())
        return;

    QTextCursor cursor(block);
    editor->setTextCursor(cursor);

    // 用 cursorRect（Qt 5/Qt 6 都是公开接口）换算出精确的滚动位置，
    // 避免 centerCursor 在文档末尾或分段加载过程中定位偏移。
    const QRect rect = editor->cursorRect(cursor);
    const int delta = rect.top() - editor->viewport()->height() / 2;
    editor->verticalScrollBar()->setValue(editor->verticalScrollBar()->value() + delta);
}

void TextComparePage::goToSection(int delta)
{
    const QVector<int> sections = navigableSectionIndexes();
    if (sections.isEmpty() || m_viewMode == ViewMode::Same)
        return;

    int position = sections.indexOf(m_currentSection);
    if (position < 0)
        position = delta >= 0 ? 0 : sections.size() - 1;
    else
        position = (position + delta + sections.size()) % sections.size();
    m_currentSection = sections.at(position);

    if (m_viewMode == ViewMode::Isolated) {
        // 隔离视图只包含当前区段，切换区段后重建即可。
        buildFilteredView();
        updateViewActions();
        updateContextActions();
        updateStatusBar();
        emit stateChanged();
        return;
    }

    const DiffSection &section = m_diff.sections.at(m_currentSection);

    m_syncingScroll = true;
    if (m_viewMode == ViewMode::All) {
        scrollEditorToLine(m_leftEditor, section.firstLeftLine);
        scrollEditorToLine(m_rightEditor, section.firstRightLine);
    } else {
        const int leftBlock = m_sectionBlockLeft.value(m_currentSection, -1);
        const int rightBlock = m_sectionBlockRight.value(m_currentSection, -1);
        if (leftBlock >= 0)
            scrollEditorToBlock(m_leftEditor, leftBlock);
        if (rightBlock >= 0)
            scrollEditorToBlock(m_rightEditor, rightBlock);
    }
    m_syncingScroll = false;
    emit stateChanged();
}

void TextComparePage::showSectionList()
{
    const QVector<int> sections = navigableSectionIndexes();
    if (sections.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("部分"),
                                 QStringLiteral("当前没有可跳转的差异区段。"));
        return;
    }

    QStringList items;
    items.reserve(sections.size());
    for (int index : sections) {
        const DiffSection &section = m_diff.sections.at(index);
        items.append(QStringLiteral("区段 %1：左 %2-%3 行 / 右 %4-%5 行")
                         .arg(index + 1)
                         .arg(section.firstLeftLine)
                         .arg(section.lastLeftLine)
                         .arg(section.firstRightLine)
                         .arg(section.lastRightLine));
    }

    bool ok = false;
    const QString selected = QInputDialog::getItem(
        this, QStringLiteral("部分"), QStringLiteral("跳转到区段："), items,
        qMax(0, sections.indexOf(m_currentSection)), false, &ok);
    if (!ok)
        return;

    const int index = items.indexOf(selected);
    if (index < 0)
        return;
    m_currentSection = sections.at((index - 1 + sections.size()) % sections.size());
    goToSection(1);
}

void TextComparePage::showRulesDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("文本比较规则"));
    dialog.setMinimumWidth(320);

    auto *layout = new QVBoxLayout(&dialog);
    auto *caseBox = new QCheckBox(QStringLiteral("忽略大小写差异"), &dialog);
    caseBox->setChecked(m_options.ignoreCase);
    auto *spaceBox = new QCheckBox(QStringLiteral("忽略空白字符差异"), &dialog);
    spaceBox->setChecked(m_options.ignoreWhitespace);
    auto *minorBox = new QCheckBox(QStringLiteral("显示次要差异（空白/大小写）"), &dialog);
    minorBox->setChecked(m_options.showMinor);

    layout->addWidget(caseBox);
    layout->addWidget(spaceBox);
    layout->addWidget(minorBox);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    m_options.ignoreCase = caseBox->isChecked();
    m_options.ignoreWhitespace = spaceBox->isChecked();
    m_options.showMinor = minorBox->isChecked();
    recomputeDiff();
    applyViewMode(m_viewMode);
}

void TextComparePage::setEncodingOverride(bool leftSide, const QString &encoding)
{
    if (leftSide)
        m_leftEncodingOverride = encoding;
    else
        m_rightEncodingOverride = encoding;
    loadFiles(false);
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

void TextComparePage::toggleEditing(bool enabled)
{
    if (enabled && m_readOnlyMode) {
        QMessageBox::information(
            this, QStringLiteral("只读模式"),
            QStringLiteral("文件为%1，已自动进入只读模式；查找与差异导航仍可使用。")
                .arg(m_readOnlyReason));
        if (m_editAction) {
            const QSignalBlocker blocker(m_editAction);
            m_editAction->setChecked(false);
        }
        return;
    }
    if (enabled && m_foldingEnabled)
        setFoldingEnabled(false);

    m_editing = enabled;
    if (enabled && m_viewMode != ViewMode::All)
        applyViewMode(ViewMode::All);

    m_leftEditor->setReadOnly(!enabled);
    m_rightEditor->setReadOnly(!enabled);
    if (enabled)
        m_leftEditor->setFocus();
    m_editAction->setChecked(enabled);
    updateViewActions();
    updateStatusBar();
}

void TextComparePage::setActiveSide(bool leftSide)
{
    m_leftActive = leftSide;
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

void TextComparePage::findText()
{
    showFindBar();
}

void TextComparePage::findNextMatch()
{
    if (m_findBar && m_findBar->isVisible() && m_findEdit && !m_findEdit->text().isEmpty())
        findNext(false);
    else
        showFindBar();
}

void TextComparePage::showFindBar()
{
    if (!m_findBar)
        return;

    if (!m_findBar->isVisible()) {
        const QString selected = activeEditor() ? activeEditor()->textCursor().selectedText()
                                                : QString();
        if (!selected.isEmpty() && !selected.contains(QChar(0x2029)))
            m_findEdit->setText(selected);
        m_findBar->show();
    }
    m_findEdit->setFocus();
    m_findEdit->selectAll();
    updateFindHighlights();
}

void TextComparePage::hideFindBar()
{
    if (!m_findBar)
        return;
    m_findBar->hide();
    if (m_leftEditor)
        m_leftEditor->setFindRanges({});
    if (m_rightEditor)
        m_rightEditor->setFindRanges({});
    if (m_findInfoLabel)
        m_findInfoLabel->clear();
    if (m_leftEditor)
        m_leftEditor->setFocus();
}

void TextComparePage::updateFindHighlights()
{
    if (!m_findBar || !m_findBar->isVisible() || !m_leftEditor || !m_rightEditor)
        return;

    const QString text = m_findEdit->text();
    QVector<QPair<int, int>> leftRanges;
    QVector<QPair<int, int>> rightRanges;

    if (!text.isEmpty()) {
        QTextDocument::FindFlags flags;
        if (m_findCaseCheck && m_findCaseCheck->isChecked())
            flags |= QTextDocument::FindCaseSensitively;

        auto collect = [&text, flags](QTextDocument *document, QVector<QPair<int, int>> *ranges) {
            QTextCursor cursor(document);
            while (true) {
                const QTextCursor found = document->find(text, cursor, flags);
                if (found.isNull())
                    break;
                ranges->append(qMakePair(found.selectionStart(), found.selectionEnd()));
                cursor = found;
            }
        };
        collect(m_leftEditor->document(), &leftRanges);
        collect(m_rightEditor->document(), &rightRanges);
    }

    m_leftEditor->setFindRanges(leftRanges);
    m_rightEditor->setFindRanges(rightRanges);

    if (m_findInfoLabel) {
        if (text.isEmpty())
            m_findInfoLabel->clear();
        else
            m_findInfoLabel->setText(
                QStringLiteral("%1 处").arg(m_leftActive ? leftRanges.size() : rightRanges.size()));
    }
}

void TextComparePage::findNext(bool backward)
{
    if (!m_findBar)
        return;
    if (!m_findBar->isVisible())
        showFindBar();

    const QString text = m_findEdit->text();
    CodeEditor *editor = activeEditor();
    if (text.isEmpty() || !editor)
        return;

    QTextDocument::FindFlags flags;
    if (m_findCaseCheck && m_findCaseCheck->isChecked())
        flags |= QTextDocument::FindCaseSensitively;
    if (backward)
        flags |= QTextDocument::FindBackward;

    bool found = editor->find(text, flags);
    if (!found) {
        QTextCursor cursor(editor->document());
        cursor.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        editor->setTextCursor(cursor);
        found = editor->find(text, flags);
    }

    if (found) {
        editor->centerCursor();
        if (m_findInfoLabel)
            m_findInfoLabel->setText(QStringLiteral("已定位"));
    } else if (m_findInfoLabel) {
        m_findInfoLabel->setText(QStringLiteral("未找到"));
    }
}

CodeEditor *TextComparePage::activeEditor() const
{
    return m_leftActive ? m_leftEditor : m_rightEditor;
}

void TextComparePage::saveEditedFiles()
{
    if (!m_editing) {
        QMessageBox::information(this, QStringLiteral("保存"),
                                 QStringLiteral("请先点击工具栏的「编辑」进入编辑模式。"));
        return;
    }
    if (!m_leftDirty && !m_rightDirty) {
        QMessageBox::information(this, QStringLiteral("保存"),
                                 QStringLiteral("没有需要保存的修改。"));
        return;
    }

    bool savedAny = false;
    QStringList failures;
    QSettings policySettings;
    const bool autoSave =
        policySettings.value(QStringLiteral("defaults/savePolicy"), QStringLiteral("confirm"))
            .toString()
        == QLatin1String("auto");
    for (bool leftSide : {true, false}) {
        const bool dirty = leftSide ? m_leftDirty : m_rightDirty;
        const QString path = leftSide ? m_leftPath : m_rightPath;
        if (!dirty || path.isEmpty())
            continue;

        const QString sideName = leftSide ? QStringLiteral("左侧") : QStringLiteral("右侧");
        if (!autoSave
            && QMessageBox::question(
                   this, QStringLiteral("保存"),
                   QStringLiteral("保存%1的修改到：\n%2\n\n是否继续？")
                       .arg(sideName, QDir::toNativeSeparators(path)),
                   QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                != QMessageBox::Yes) {
            continue;
        }

        QString error;
        if (writeSideToDisk(leftSide, currentText(leftSide), &error)) {
            savedAny = true;
        } else {
            failures.append(error);
        }
    }

    if (!failures.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             failures.join(QLatin1Char('\n')));
    }
    if (savedAny)
        reloadPreservingView();
}

bool TextComparePage::writeSideToDisk(bool leftSide, const QString &text, QString *errorMessage)
{
    const QString path = leftSide ? m_leftPath : m_rightPath;
    const TextFileData &file = leftSide ? m_leftFile : m_rightFile;
    if (path.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("路径为空，无法保存。");
        return false;
    }

    QString encoding = file.encoding;
    const QString overrideName = leftSide ? m_leftEncodingOverride : m_rightEncodingOverride;
    if (!overrideName.isEmpty() && overrideName != QStringLiteral("自动"))
        encoding = overrideName;
    if (encoding.isEmpty())
        encoding = QStringLiteral("UTF-8");

    QString output = text;
    // 编辑器按行承载文本，末尾换行不会出现在文档里；按原文件状态补回，避免保存后丢失。
    if (file.text.endsWith(QLatin1Char('\n')) && !output.endsWith(QLatin1Char('\n')))
        output.append(QLatin1Char('\n'));

    // BOM 只在编码与 BOM 类型一致时保留：切换编码后仍写原 BOM 会让文件解码错乱。
    QByteArray bom;
    if (encoding.startsWith(QLatin1String("UTF-8"))) {
        if (file.raw.startsWith("\xEF\xBB\xBF"))
            bom = QByteArray("\xEF\xBB\xBF");
    } else if (encoding.startsWith(QLatin1String("UTF-16"))) {
        if (file.raw.startsWith("\xFF\xFE"))
            bom = QByteArray("\xFF\xFE");
        else if (file.raw.startsWith("\xFE\xFF"))
            bom = QByteArray("\xFE\xFF");
    }

    return writeTextToPath(path, output, encoding, file.eol, bom, errorMessage);
}

bool TextComparePage::writeTextToPath(const QString &path, const QString &text,
                                      const QString &encoding, const QString &eol,
                                      const QByteArray &bom, QString *errorMessage)
{
    if (path.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("路径为空，无法保存。");
        return false;
    }

    const QByteArray bytes = TextCompareEngine::encodeForWrite(text, encoding, eol, bom);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("%1：%2").arg(QDir::toNativeSeparators(path),
                                                         out.errorString());
        return false;
    }
    if (out.write(bytes) != bytes.size()) {
        out.cancelWriting();
        if (errorMessage)
            *errorMessage = QStringLiteral("%1：写入失败").arg(QDir::toNativeSeparators(path));
        return false;
    }
    if (!out.commit()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("%1：%2").arg(QDir::toNativeSeparators(path),
                                                         out.errorString());
        return false;
    }
    return true;
}

void TextComparePage::reloadPreservingView()
{
    const QJsonObject state = viewState();
    const bool wasEditing = m_editing;
    loadFiles(false);
    applyViewState(state);
    if (wasEditing)
        toggleEditing(true);
}

void TextComparePage::copySectionToSide(bool leftTarget, bool allSections)
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        QMessageBox::information(this, QStringLiteral("复制区段"),
                                 QStringLiteral("两侧文件都必须存在才能复制区段。"));
        return;
    }
    if (m_diff.sections.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("复制区段"),
                                 QStringLiteral("当前没有差异区段。"));
        return;
    }
    if (!allSections
        && (m_currentSection < 0 || m_currentSection >= m_diff.sections.size())) {
        QMessageBox::information(
            this, QStringLiteral("复制区段"),
            QStringLiteral("请先用「上一区段 / 下一区段」或「部分」定位到要复制的差异区段。"));
        return;
    }

    const QString targetPath = leftTarget ? m_leftPath : m_rightPath;
    const QString targetName = leftTarget ? QStringLiteral("左侧") : QStringLiteral("右侧");
    const QString sourceName = leftTarget ? QStringLiteral("右侧") : QStringLiteral("左侧");
    if (targetPath.isEmpty())
        return;

    const QString sourceText = currentText(!leftTarget);
    const QString targetText = currentText(leftTarget);
    const QStringList sourceLines = TextCompareEngine::splitLines(sourceText);
    QStringList targetLines = TextCompareEngine::splitLines(targetText);
    const bool targetTrailingNewline = targetText.endsWith(QLatin1Char('\n'));

    QVector<int> sectionIndexes;
    if (allSections) {
        for (int i = 0; i < m_diff.sections.size(); ++i)
            sectionIndexes.append(i);
    } else {
        sectionIndexes.append(m_currentSection);
    }

    for (int i = sectionIndexes.size() - 1; i >= 0; --i) {
        const DiffSection &section = m_diff.sections.at(sectionIndexes.at(i));
        QVector<int> sourceLineNumbers;
        QVector<int> targetLineNumbers;
        for (int row = section.firstRow; row <= section.lastRow; ++row) {
            const DiffRow &diffRow = m_diff.rows.at(row);
            const int sourceLine = leftTarget ? diffRow.rightLine : diffRow.leftLine;
            const int targetLine = leftTarget ? diffRow.leftLine : diffRow.rightLine;
            if (sourceLine > 0)
                sourceLineNumbers.append(sourceLine);
            if (targetLine > 0)
                targetLineNumbers.append(targetLine);
        }

        QStringList slice;
        for (int line : sourceLineNumbers) {
            if (line >= 1 && line <= sourceLines.size())
                slice.append(sourceLines.at(line - 1));
        }

        int from = 0;
        int removeCount = 0;
        if (!targetLineNumbers.isEmpty()) {
            from = qBound(0, targetLineNumbers.first() - 1, targetLines.size());
            removeCount = targetLineNumbers.last() - targetLineNumbers.first() + 1;
            removeCount = qBound(0, removeCount, targetLines.size() - from);
        } else {
            int insertAfter = 0;
            for (int row = section.firstRow - 1; row >= 0; --row) {
                const int line =
                    leftTarget ? m_diff.rows.at(row).leftLine : m_diff.rows.at(row).rightLine;
                if (line > 0) {
                    insertAfter = line;
                    break;
                }
            }
            from = qBound(0, insertAfter, targetLines.size());
        }
        targetLines = targetLines.mid(0, from) + slice + targetLines.mid(from + removeCount);
    }

    QString newText = targetLines.join(QLatin1Char('\n'));
    if (targetTrailingNewline)
        newText.append(QLatin1Char('\n'));

    const QString nativePath = QDir::toNativeSeparators(targetPath);
    QString question;
    if (allSections) {
        question = QStringLiteral("将把 %1 个差异区段从%2复制到%3，覆盖文件：\n%4\n\n是否继续？")
                       .arg(sectionIndexes.size())
                       .arg(sourceName, targetName, nativePath);
    } else {
        question = QStringLiteral("将用%1内容替换%2的第 %3 个差异区段，并写入：\n%4\n\n是否继续？")
                       .arg(sourceName, targetName)
                       .arg(m_currentSection + 1)
                       .arg(nativePath);
    }
    if (QMessageBox::question(this, QStringLiteral("复制区段"), question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    QString error;
    if (!writeSideToDisk(leftTarget, newText, &error)) {
        showErrorDialog(this, QStringLiteral("复制区段失败"), error);
        return;
    }
    reloadPreservingView();
}

QString TextComparePage::buildMergedText(bool preferLeft) const
{
    const QString baseText = currentText(preferLeft);
    const QString sourceText = currentText(!preferLeft);
    QStringList baseLines = TextCompareEngine::splitLines(baseText);
    const QStringList sourceLines = TextCompareEngine::splitLines(sourceText);
    const bool trailingNewline = baseText.endsWith(QLatin1Char('\n'));

    // 从后往前替换，避免前面的插入影响后面的行号。
    for (int i = m_diff.sections.size() - 1; i >= 0; --i) {
        const DiffSection &section = m_diff.sections.at(i);
        QVector<int> baseLineNumbers;
        QVector<int> sourceLineNumbers;
        for (int row = section.firstRow; row <= section.lastRow; ++row) {
            const DiffRow &diffRow = m_diff.rows.at(row);
            const int baseLine = preferLeft ? diffRow.leftLine : diffRow.rightLine;
            const int sourceLine = preferLeft ? diffRow.rightLine : diffRow.leftLine;
            if (baseLine > 0)
                baseLineNumbers.append(baseLine);
            if (sourceLine > 0)
                sourceLineNumbers.append(sourceLine);
        }

        QStringList slice;
        for (int line : sourceLineNumbers) {
            if (line >= 1 && line <= sourceLines.size())
                slice.append(sourceLines.at(line - 1));
        }

        int from = 0;
        int removeCount = 0;
        if (!baseLineNumbers.isEmpty()) {
            from = qBound(0, baseLineNumbers.first() - 1, baseLines.size());
            removeCount = baseLineNumbers.last() - baseLineNumbers.first() + 1;
            removeCount = qBound(0, removeCount, baseLines.size() - from);
        } else {
            int insertAfter = 0;
            for (int row = section.firstRow - 1; row >= 0; --row) {
                const int line = preferLeft ? m_diff.rows.at(row).leftLine
                                            : m_diff.rows.at(row).rightLine;
                if (line > 0) {
                    insertAfter = line;
                    break;
                }
            }
            from = qBound(0, insertAfter, baseLines.size());
        }
        baseLines = baseLines.mid(0, from) + slice + baseLines.mid(from + removeCount);
    }

    QString merged = baseLines.join(QLatin1Char('\n'));
    if (trailingNewline)
        merged.append(QLatin1Char('\n'));
    return merged;
}

bool TextComparePage::mergeToFile(const QString &targetPath, bool preferLeft,
                                  QString *errorMessage)
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        if (errorMessage)
            *errorMessage = QStringLiteral("两侧文件都必须存在才能合并。");
        return false;
    }
    if (targetPath.trimmed().isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("目标路径为空。");
        return false;
    }

    const TextFileData &base = preferLeft ? m_leftFile : m_rightFile;
    QString encoding = base.encoding;
    if (encoding.isEmpty())
        encoding = QStringLiteral("UTF-8");
    QByteArray bom;
    if (base.raw.startsWith("\xEF\xBB\xBF"))
        bom = QByteArray("\xEF\xBB\xBF");
    else if (base.raw.startsWith("\xFF\xFE"))
        bom = QByteArray("\xFF\xFE");
    else if (base.raw.startsWith("\xFE\xFF"))
        bom = QByteArray("\xFE\xFF");

    return writeTextToPath(targetPath, buildMergedText(preferLeft), encoding, base.eol, bom,
                           errorMessage);
}

bool TextComparePage::mergeToSide(bool leftTarget, bool preferLeft, QString *errorMessage)
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        if (errorMessage)
            *errorMessage = QStringLiteral("两侧文件都必须存在才能合并。");
        return false;
    }
    return writeSideToDisk(leftTarget, buildMergedText(preferLeft), errorMessage);
}

void TextComparePage::showMergeDialog()
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        QMessageBox::information(this, QStringLiteral("合并"),
                                 QStringLiteral("两侧文件都必须存在才能合并。"));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("合并输出"));
    dialog.setMinimumWidth(440);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto *baseGroup = new QGroupBox(QStringLiteral("合并基准"), &dialog);
    auto *baseLayout = new QVBoxLayout(baseGroup);
    auto *keepLeft = new QRadioButton(QStringLiteral("以左侧为基准（把右侧差异写入结果）"),
                                      baseGroup);
    auto *keepRight = new QRadioButton(QStringLiteral("以右侧为基准（把左侧差异写入结果）"),
                                       baseGroup);
    keepLeft->setChecked(true);
    baseLayout->addWidget(keepLeft);
    baseLayout->addWidget(keepRight);
    layout->addWidget(baseGroup);

    auto *targetGroup = new QGroupBox(QStringLiteral("输出位置"), &dialog);
    auto *targetLayout = new QVBoxLayout(targetGroup);
    auto *toNewFile = new QRadioButton(QStringLiteral("保存为新文件…"), targetGroup);
    auto *toLeft = new QRadioButton(QStringLiteral("覆盖左侧文件"), targetGroup);
    auto *toRight = new QRadioButton(QStringLiteral("覆盖右侧文件"), targetGroup);
    toNewFile->setChecked(true);
    targetLayout->addWidget(toNewFile);
    targetLayout->addWidget(toLeft);
    targetLayout->addWidget(toRight);
    layout->addWidget(targetGroup);

    auto *infoLabel = new QLabel(
        QStringLiteral("共 %1 个差异区段，其中 %2 个冲突（两侧都修改）。")
            .arg(m_diff.sections.size())
            .arg(conflictCount()),
        &dialog);
    infoLabel->setStyleSheet(QStringLiteral("color: #555;"));
    layout->addWidget(infoLabel);
    layout->addStretch(1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const bool preferLeft = keepLeft->isChecked();
    QString error;

    if (toNewFile->isChecked()) {
        const QString basePath = preferLeft ? m_leftPath : m_rightPath;
        const QFileInfo baseInfo(basePath);
        const QString suggestion =
            baseInfo.absolutePath() + QLatin1Char('/') + baseInfo.completeBaseName()
            + QStringLiteral(".merged.") + baseInfo.suffix();
        const QString targetPath = QFileDialog::getSaveFileName(
            this, QStringLiteral("保存合并结果"), suggestion);
        if (targetPath.isEmpty())
            return;
        if (!mergeToFile(targetPath, preferLeft, &error)) {
            showErrorDialog(this, QStringLiteral("合并失败"), error);
            return;
        }
        QMessageBox::information(this, QStringLiteral("合并完成"),
                                 QStringLiteral("已保存合并结果：\n%1")
                                     .arg(QDir::toNativeSeparators(targetPath)));
        return;
    }

    const bool leftTarget = toLeft->isChecked();
    if (m_readOnlyMode) {
        QMessageBox::information(this, QStringLiteral("合并"),
                                 QStringLiteral("当前处于只读模式，不能覆盖文件。"));
        return;
    }
    const QString targetPath = leftTarget ? m_leftPath : m_rightPath;
    if (QMessageBox::question(
            this, QStringLiteral("合并"),
            QStringLiteral("将用合并结果覆盖：\n%1\n\n是否继续？")
                .arg(QDir::toNativeSeparators(targetPath)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    if (!mergeToSide(leftTarget, preferLeft, &error)) {
        showErrorDialog(this, QStringLiteral("合并失败"), error);
        return;
    }
    reloadPreservingView();
}

void TextComparePage::toggleBookmark()
{
    CodeEditor *editor = activeEditor();
    if (!editor)
        return;
    const int line = editor->lineNumberForBlock(editor->textCursor().blockNumber());
    if (line <= 0)
        return;

    if (m_bookmarkLines.contains(line))
        m_bookmarkLines.remove(line);
    else
        m_bookmarkLines.insert(line);

    updateBookmarkMarkers();
    updateViewActions();
    emit stateChanged();
}

void TextComparePage::updateBookmarkMarkers()
{
    const auto blocksFor = [](CodeEditor *editor, const QSet<int> &lines) {
        QSet<int> blocks;
        if (!editor)
            return blocks;
        for (int line : lines) {
            const int block = editor->blockForLineNumber(line);
            if (block >= 0 && editor->lineNumberForBlock(block) == line)
                blocks.insert(block);
        }
        return blocks;
    };

    if (m_leftEditor)
        m_leftEditor->setBookmarks(blocksFor(m_leftEditor, m_bookmarkLines));
    if (m_rightEditor)
        m_rightEditor->setBookmarks(blocksFor(m_rightEditor, m_bookmarkLines));
}

bool TextComparePage::jumpToLine(int lineNumber)
{
    CodeEditor *editor = activeEditor();
    if (!editor || lineNumber <= 0)
        return false;
    const int block = editor->blockForLineNumber(lineNumber);
    if (block < 0 || editor->lineNumberForBlock(block) != lineNumber)
        return false;

    const int keep = editor->verticalScrollBar()->value();
    Q_UNUSED(keep)
    scrollEditorToBlock(editor, block);
    editor->setFocus();
    return true;
}

void TextComparePage::goToBookmark(bool forward)
{
    if (m_bookmarkLines.isEmpty())
        return;

    CodeEditor *editor = activeEditor();
    if (!editor)
        return;

    QList<int> lines = m_bookmarkLines.values();
    std::sort(lines.begin(), lines.end());
    const int current = editor->lineNumberForBlock(editor->textCursor().blockNumber());

    int target = -1;
    if (forward) {
        for (int line : lines) {
            if (line > current) {
                target = line;
                break;
            }
        }
        if (target < 0)
            target = lines.first();
    } else {
        for (int i = lines.size() - 1; i >= 0; --i) {
            if (lines.at(i) < current) {
                target = lines.at(i);
                break;
            }
        }
        if (target < 0)
            target = lines.last();
    }

    if (target > 0 && jumpToLine(target))
        emit stateChanged();
}
