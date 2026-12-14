#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QPlainTextEdit>
#include <QSet>
#include <QTextEdit>
#include <QVector>

class LineNumberArea;

class CodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    struct InlineSpan {
        int start = 0;
        int length = 0;
    };

    explicit CodeEditor(QWidget *parent = nullptr);

    int lineNumberAreaWidth() const;
    void lineNumberAreaPaintEvent(QPaintEvent *event);

    void setLineNumberMap(const QVector<int> &lineNumbers);
    int lineNumberForBlock(int blockNumber) const;
    int blockForLineNumber(int lineNumber) const;

    void setDiffHighlights(const QSet<int> &changedBlocks, const QSet<int> &minorBlocks,
                           const QHash<int, QVector<InlineSpan>> &changedSpans = {},
                           const QHash<int, QVector<InlineSpan>> &minorSpans = {});
    void setFindRanges(const QVector<QPair<int, int>> &ranges);
    void clearDiffHighlights();

    void setLineNumbersVisible(bool visible);
    bool lineNumbersVisible() const { return m_lineNumbersVisible; }
    void setShowWhitespace(bool enabled);
    bool showWhitespace() const { return m_showWhitespace; }
    void setBookmarks(const QSet<int> &blocks);
    QSet<int> bookmarks() const { return m_bookmarkBlocks; }

    void setMonoFontFamily(const QString &family);
    QString monoFontFamily() const;

signals:
    void blockDoubleClicked(int blockNumber);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private slots:
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect &rect, int dy);

private:
    void applyExtraSelections();

    LineNumberArea *m_lineNumberArea = nullptr;
    QVector<int> m_lineNumbers;
    QSet<int> m_changedBlocks;
    QSet<int> m_minorBlocks;
    QSet<int> m_bookmarkBlocks;
    QList<QTextEdit::ExtraSelection> m_diffSelections;
    QList<QTextEdit::ExtraSelection> m_findSelections;
    QString m_fontFamily;
    bool m_lineNumbersVisible = true;
    bool m_showWhitespace = false;
};
