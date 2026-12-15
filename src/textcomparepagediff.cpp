#include "textcomparepage.h"

#include "codeeditor.h"

#include <QAction>
#include <QActionGroup>
#include <QDir>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextCursor>
#include <QTimer>

// 文本比较页：差异计算、全部/差异/相同/冲突视图与折叠渲染。

namespace {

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

} // namespace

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
