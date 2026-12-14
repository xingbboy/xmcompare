#pragma once

#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QVector>

// 轻量语法着色：覆盖 C/C++、Lua、XML/JSON 与纯文本。
// 通过扩展名选择语言，视图菜单可整体关闭。
class SyntaxHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    enum class Language {
        Plain,
        Cpp,
        Lua,
        Xml,
        Json
    };

    explicit SyntaxHighlighter(QTextDocument *document);

    void setLanguage(Language language);
    Language language() const { return m_language; }

    static Language languageForFile(const QString &path);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct Rule {
        QRegularExpression pattern;
        QTextCharFormat format;
    };

    void buildRules(Language language);
    void applyRules(const QString &text);
    void applyMultilineComment(const QString &text, const QString &startToken,
                               const QString &endToken, int startState, int endState);

    Language m_language = Language::Plain;
    QVector<Rule> m_rules;
    QTextCharFormat m_keywordFormat;
    QTextCharFormat m_numberFormat;
    QTextCharFormat m_stringFormat;
    QTextCharFormat m_commentFormat;
    QTextCharFormat m_tagFormat;
    QTextCharFormat m_attributeFormat;
    QTextCharFormat m_keyFormat;
};
