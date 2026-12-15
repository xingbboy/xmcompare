#include "pathbar.h"
#include "textcomparepage.h"

#include "codeeditor.h"
#include "icons.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

// 文本比较页：右键菜单、编辑、区段复制与打开/定位类操作。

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
