#include "textcomparepage.h"

#include "codeeditor.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QScrollBar>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>

// 文本比较页：查找栏、查找高亮与书签跳转。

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

void TextComparePage::setActiveSide(bool leftSide)
{
    m_leftActive = leftSide;
}

CodeEditor *TextComparePage::activeEditor() const
{
    return m_leftActive ? m_leftEditor : m_rightEditor;
}
