#pragma once

#include <QPlainTextEdit>
#include <QSet>
#include <QVector>

class LineNumberArea;

class CodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit CodeEditor(QWidget *parent = nullptr);

    int lineNumberAreaWidth() const;
    void lineNumberAreaPaintEvent(QPaintEvent *event);

    void setLineNumberMap(const QVector<int> &lineNumbers);
    int lineNumberForBlock(int blockNumber) const;
    int blockForLineNumber(int lineNumber) const;

    void setDiffHighlights(const QSet<int> &changedBlocks, const QSet<int> &minorBlocks);
    void clearDiffHighlights();

    void setMonoFontFamily(const QString &family);
    QString monoFontFamily() const;

protected:
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect &rect, int dy);

private:
    LineNumberArea *m_lineNumberArea = nullptr;
    QVector<int> m_lineNumbers;
    QSet<int> m_changedBlocks;
    QSet<int> m_minorBlocks;
    QString m_fontFamily;
};
