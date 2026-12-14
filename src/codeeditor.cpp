#include "codeeditor.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextEdit>
#include <QTextOption>

#include <algorithm>

class LineNumberArea : public QWidget {
public:
    explicit LineNumberArea(CodeEditor *editor)
        : QWidget(editor)
        , m_editor(editor)
    {
        setCursor(Qt::ArrowCursor);
    }

    QSize sizeHint() const override
    {
        return QSize(m_editor->lineNumberAreaWidth(), 0);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        m_editor->lineNumberAreaPaintEvent(event);
    }

private:
    CodeEditor *m_editor;
};

namespace {

QString preferredMonoFamily()
{
    QFontDatabase database;
    const QStringList families = database.families();
    const QStringList candidates = {
        QStringLiteral("Consolas"),
        QStringLiteral("Cascadia Mono"),
        QStringLiteral("DejaVu Sans Mono"),
        QStringLiteral("Liberation Mono"),
        QStringLiteral("Noto Sans Mono"),
        QStringLiteral("Courier New")
    };
    for (const QString &candidate : candidates) {
        if (families.contains(candidate, Qt::CaseInsensitive))
            return candidate;
    }
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

} // namespace

CodeEditor::CodeEditor(QWidget *parent)
    : QPlainTextEdit(parent)
    , m_fontFamily(preferredMonoFamily())
{
    m_lineNumberArea = new LineNumberArea(this);

    QFont font(m_fontFamily);
    font.setPointSize(10);
    font.setStyleHint(QFont::Monospace);
    font.setFixedPitch(true);
    setFont(font);
    setTabStopDistance(QFontMetricsF(font).horizontalAdvance(QLatin1Char(' ')) * 4.0);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setReadOnly(true);
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    document()->setDocumentMargin(3);

    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditor::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this]() {
        m_lineNumberArea->update();
    });

    updateLineNumberAreaWidth();
}

int CodeEditor::lineNumberAreaWidth() const
{
    int maxNumber = blockCount();
    for (int number : m_lineNumbers) {
        if (number > maxNumber)
            maxNumber = number;
    }
    int digits = 1;
    while (maxNumber >= 10) {
        maxNumber /= 10;
        ++digits;
    }
    const int space = 10 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
    return qMax(28, space);
}

void CodeEditor::lineNumberAreaPaintEvent(QPaintEvent *event)
{
    QPainter painter(m_lineNumberArea);
    painter.fillRect(event->rect(), QColor(0xf0, 0xf2, 0xf4));
    painter.setPen(QColor(0xdc, 0xdf, 0xe3));
    painter.drawLine(m_lineNumberArea->width() - 1, event->rect().top(),
                     m_lineNumberArea->width() - 1, event->rect().bottom());

    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());

    painter.setFont(font());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const int lineNumber = lineNumberForBlock(blockNumber);
            if (lineNumber > 0) {
                painter.setPen(QColor(0x8a, 0x91, 0x99));
                painter.drawText(0, top, m_lineNumberArea->width() - 5,
                                 fontMetrics().height(), Qt::AlignRight, QString::number(lineNumber));
            }
            if (m_bookmarkBlocks.contains(blockNumber)) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(0x15, 0x65, 0xc0));
                painter.drawEllipse(QPoint(4, top + fontMetrics().height() / 2), 3, 3);
            }
        }

        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++blockNumber;
    }
}

void CodeEditor::setLineNumberMap(const QVector<int> &lineNumbers)
{
    m_lineNumbers = lineNumbers;
    updateLineNumberAreaWidth();
    m_lineNumberArea->update();
}

int CodeEditor::lineNumberForBlock(int blockNumber) const
{
    if (blockNumber < 0)
        return 0;
    if (m_lineNumbers.isEmpty())
        return blockNumber + 1;
    if (blockNumber >= m_lineNumbers.size())
        return 0;
    return m_lineNumbers.at(blockNumber);
}

int CodeEditor::blockForLineNumber(int lineNumber) const
{
    if (lineNumber <= 0)
        return 0;
    if (m_lineNumbers.isEmpty())
        return qBound(0, lineNumber - 1, qMax(0, blockCount() - 1));
    for (int i = 0; i < m_lineNumbers.size(); ++i) {
        if (m_lineNumbers.at(i) == lineNumber)
            return i;
    }
    return 0;
}

void CodeEditor::setDiffHighlights(const QSet<int> &changedBlocks, const QSet<int> &minorBlocks,
                                   const QHash<int, QVector<InlineSpan>> &changedSpans,
                                   const QHash<int, QVector<InlineSpan>> &minorSpans)
{
    m_changedBlocks = changedBlocks;
    m_minorBlocks = minorBlocks;

    QList<QTextEdit::ExtraSelection> selections;
    selections.reserve(changedBlocks.size() + minorBlocks.size());

    auto makeSelection = [this](int blockNumber, const QColor &color) {
        QTextEdit::ExtraSelection selection;
        QTextCursor cursor(document()->findBlockByNumber(blockNumber));
        selection.cursor = cursor;
        selection.format.setBackground(color);
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        return selection;
    };

    for (int blockNumber : changedBlocks) {
        if (blockNumber >= 0 && blockNumber < blockCount())
            selections.append(makeSelection(blockNumber, QColor(0xdd, 0xeb, 0xf9)));
    }
    for (int blockNumber : minorBlocks) {
        if (blockNumber >= 0 && blockNumber < blockCount())
            selections.append(makeSelection(blockNumber, QColor(0xff, 0xf1, 0xc8)));
    }

    // 行内字符级片段：在大致相同的底色上加更深的标记，避免整行一片同色。
    constexpr int kMaxInlineSelections = 4000;
    int inlineCount = 0;
    auto appendSpans = [&](const QHash<int, QVector<InlineSpan>> &spans, const QColor &color) {
        if (spans.isEmpty())
            return;
        QList<int> blocks = spans.keys();
        std::sort(blocks.begin(), blocks.end());
        for (int blockNumber : blocks) {
            if (inlineCount >= kMaxInlineSelections)
                return;
            const QTextBlock block = document()->findBlockByNumber(blockNumber);
            if (!block.isValid())
                continue;
            const int blockLength = qMax(0, block.length() - 1);
            for (const InlineSpan &span : spans.value(blockNumber)) {
                if (inlineCount >= kMaxInlineSelections)
                    return;
                const int start = qBound(0, span.start, blockLength);
                const int end = qBound(start, span.start + span.length, blockLength);
                if (end <= start)
                    continue;
                QTextEdit::ExtraSelection selection;
                QTextCursor cursor(block);
                cursor.setPosition(block.position() + start);
                cursor.setPosition(block.position() + end, QTextCursor::KeepAnchor);
                selection.cursor = cursor;
                selection.format.setBackground(color);
                selections.append(selection);
                ++inlineCount;
            }
        }
    };
    appendSpans(changedSpans, QColor(0xa9, 0xcd, 0xef));
    appendSpans(minorSpans, QColor(0xff, 0xdc, 0x8a));

    m_diffSelections = selections;
    applyExtraSelections();
    m_lineNumberArea->update();
}

void CodeEditor::setFindRanges(const QVector<QPair<int, int>> &ranges)
{
    m_findSelections.clear();
    const int limit = qMax(0, document()->characterCount() - 1);
    for (const QPair<int, int> &range : ranges) {
        const int start = qBound(0, range.first, limit);
        const int end = qBound(start, range.second, limit);
        if (end <= start)
            continue;
        QTextEdit::ExtraSelection selection;
        QTextCursor cursor(document());
        cursor.setPosition(start);
        cursor.setPosition(end, QTextCursor::KeepAnchor);
        selection.cursor = cursor;
        selection.format.setBackground(QColor(0xff, 0xe4, 0x8a));
        selection.format.setForeground(QColor(0x2b, 0x2b, 0x2b));
        m_findSelections.append(selection);
    }
    applyExtraSelections();
}

void CodeEditor::applyExtraSelections()
{
    setExtraSelections(m_diffSelections + m_findSelections);
}

void CodeEditor::clearDiffHighlights()
{
    m_changedBlocks.clear();
    m_minorBlocks.clear();
    m_diffSelections.clear();
    applyExtraSelections();
    m_lineNumberArea->update();
}

void CodeEditor::setLineNumbersVisible(bool visible)
{
    if (m_lineNumbersVisible == visible)
        return;
    m_lineNumbersVisible = visible;
    m_lineNumberArea->setVisible(visible);
    updateLineNumberAreaWidth();
}

void CodeEditor::setShowWhitespace(bool enabled)
{
    if (m_showWhitespace == enabled)
        return;
    m_showWhitespace = enabled;

    QTextOption option = document()->defaultTextOption();
    QTextOption::Flags flags = option.flags();
    if (enabled)
        flags |= QTextOption::ShowTabsAndSpaces;
    else
        flags &= ~QTextOption::ShowTabsAndSpaces;
    option.setFlags(flags);
    document()->setDefaultTextOption(option);
    viewport()->update();
}

void CodeEditor::setBookmarks(const QSet<int> &blocks)
{
    m_bookmarkBlocks = blocks;
    m_lineNumberArea->update();
}

void CodeEditor::setMonoFontFamily(const QString &family)
{
    if (family.isEmpty() || family == m_fontFamily)
        return;
    m_fontFamily = family;
    QFont newFont(family);
    newFont.setPointSize(font().pointSize());
    newFont.setStyleHint(QFont::Monospace);
    newFont.setFixedPitch(true);
    setFont(newFont);
    setTabStopDistance(QFontMetricsF(newFont).horizontalAdvance(QLatin1Char(' ')) * 4.0);
    updateLineNumberAreaWidth();
}

QString CodeEditor::monoFontFamily() const
{
    return m_fontFamily;
}

void CodeEditor::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    const QRect cr = contentsRect();
    m_lineNumberArea->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void CodeEditor::mouseDoubleClickEvent(QMouseEvent *event)
{
    const int blockNumber = cursorForPosition(event->pos()).blockNumber();
    QPlainTextEdit::mouseDoubleClickEvent(event);
    emit blockDoubleClicked(blockNumber);
}

void CodeEditor::updateLineNumberAreaWidth()
{
    setViewportMargins(m_lineNumbersVisible ? lineNumberAreaWidth() : 0, 0, 0, 0);
}

void CodeEditor::updateLineNumberArea(const QRect &rect, int dy)
{
    if (dy)
        m_lineNumberArea->scroll(0, dy);
    else
        m_lineNumberArea->update(0, rect.y(), m_lineNumberArea->width(), rect.height());

    if (rect.contains(viewport()->rect()))
        updateLineNumberAreaWidth();
}
