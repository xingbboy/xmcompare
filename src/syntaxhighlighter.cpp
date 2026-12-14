#include "syntaxhighlighter.h"

#include <QFileInfo>
#include <QTextBlock>

namespace {

constexpr int kStateCppComment = 1;
constexpr int kStateLuaComment = 2;
constexpr int kStateXmlComment = 3;

QTextCharFormat makeFormat(const QColor &color, bool italic = false)
{
    QTextCharFormat format;
    format.setForeground(color);
    if (italic)
        format.setFontItalic(true);
    return format;
}

} // namespace

SyntaxHighlighter::SyntaxHighlighter(QTextDocument *document)
    : QSyntaxHighlighter(document)
{
    m_keywordFormat = makeFormat(QColor(0x0b, 0x53, 0x94));
    m_numberFormat = makeFormat(QColor(0xb0, 0x5a, 0x00));
    m_stringFormat = makeFormat(QColor(0x2e, 0x7d, 0x32));
    m_commentFormat = makeFormat(QColor(0x8a, 0x91, 0x99), true);
    m_tagFormat = makeFormat(QColor(0x15, 0x65, 0xc0));
    m_attributeFormat = makeFormat(QColor(0x7b, 0x1f, 0xa2));
    m_keyFormat = makeFormat(QColor(0x0b, 0x53, 0x94));
    buildRules(m_language);
}

SyntaxHighlighter::Language SyntaxHighlighter::languageForFile(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("c") || suffix == QLatin1String("cc")
        || suffix == QLatin1String("cpp") || suffix == QLatin1String("cxx")
        || suffix == QLatin1String("h") || suffix == QLatin1String("hpp")
        || suffix == QLatin1String("hxx")) {
        return Language::Cpp;
    }
    if (suffix == QLatin1String("lua"))
        return Language::Lua;
    if (suffix == QLatin1String("xml") || suffix == QLatin1String("xsl")
        || suffix == QLatin1String("svg") || suffix == QLatin1String("html")
        || suffix == QLatin1String("htm")) {
        return Language::Xml;
    }
    if (suffix == QLatin1String("json"))
        return Language::Json;
    return Language::Plain;
}

void SyntaxHighlighter::setLanguage(Language language)
{
    if (m_language == language)
        return;
    m_language = language;
    buildRules(language);
    rehighlight();
}

void SyntaxHighlighter::buildRules(Language language)
{
    m_rules.clear();

    const auto addRule = [this](const QString &pattern, const QTextCharFormat &format) {
        Rule rule;
        rule.pattern = QRegularExpression(pattern);
        rule.format = format;
        m_rules.append(rule);
    };

    switch (language) {
    case Language::Cpp: {
        addRule(QStringLiteral("\\b(?:alignas|alignof|auto|bool|break|case|catch|char|class|const|"
                               "constexpr|continue|default|delete|do|double|else|enum|explicit|"
                               "extern|false|float|for|friend|if|inline|int|long|namespace|new|"
                               "noexcept|nullptr|operator|private|protected|public|return|short|"
                               "signed|sizeof|static|struct|switch|template|this|throw|true|try|"
                               "typedef|typename|union|unsigned|using|virtual|void|volatile|"
                               "while|override|final)\\b"),
                m_keywordFormat);
        addRule(QStringLiteral("^\\s*#\\s*[A-Za-z_]+"), m_tagFormat);
        addRule(QStringLiteral("\\b(?:0[xX][0-9a-fA-F]+|\\d+(?:\\.\\d+)?(?:[eE][+-]?\\d+)?[fFuUlL]*)\\b"),
                m_numberFormat);
        addRule(QStringLiteral("\"(?:\\\\.|[^\"\\\\])*\""), m_stringFormat);
        addRule(QStringLiteral("'(?:\\\\.|[^'\\\\])*'"), m_stringFormat);
        addRule(QStringLiteral("//[^\\n]*"), m_commentFormat);
        break;
    }
    case Language::Lua: {
        addRule(QStringLiteral("\\b(?:and|break|do|else|elseif|end|false|for|function|goto|if|in|"
                               "local|nil|not|or|repeat|return|then|true|until|while)\\b"),
                m_keywordFormat);
        addRule(QStringLiteral("\\b(?:0[xX][0-9a-fA-F]+|\\d+(?:\\.\\d+)?(?:[eE][+-]?\\d+)?)\\b"),
                m_numberFormat);
        addRule(QStringLiteral("\"(?:\\\\.|[^\"\\\\])*\""), m_stringFormat);
        addRule(QStringLiteral("'(?:\\\\.|[^'\\\\])*'"), m_stringFormat);
        addRule(QStringLiteral("--(?!\\[\\[)[^\\n]*"), m_commentFormat);
        break;
    }
    case Language::Xml: {
        addRule(QStringLiteral("</?[A-Za-z_][\\w:.-]*"), m_tagFormat);
        addRule(QStringLiteral("/?>"), m_tagFormat);
        addRule(QStringLiteral("[A-Za-z_][\\w:.-]*(?=\\s*=)"), m_attributeFormat);
        addRule(QStringLiteral("\"[^\"]*\""), m_stringFormat);
        addRule(QStringLiteral("'[^']*'"), m_stringFormat);
        break;
    }
    case Language::Json: {
        addRule(QStringLiteral("\"(?:\\\\.|[^\"\\\\])*\"(?=\\s*:)"), m_keyFormat);
        addRule(QStringLiteral("\"(?:\\\\.|[^\"\\\\])*\""), m_stringFormat);
        addRule(QStringLiteral("\\b(?:true|false|null)\\b"), m_keywordFormat);
        addRule(QStringLiteral("-?\\b\\d+(?:\\.\\d+)?(?:[eE][+-]?\\d+)?\\b"), m_numberFormat);
        break;
    }
    case Language::Plain:
        break;
    }
}

void SyntaxHighlighter::applyRules(const QString &text)
{
    for (const Rule &rule : m_rules) {
        QRegularExpressionMatchIterator iterator = rule.pattern.globalMatch(text);
        while (iterator.hasNext()) {
            const QRegularExpressionMatch match = iterator.next();
            setFormat(match.capturedStart(), match.capturedLength(), rule.format);
        }
    }
}

void SyntaxHighlighter::applyMultilineComment(const QString &text, const QString &startToken,
                                             const QString &endToken, int startState,
                                             int endState)
{
    const int startIndex = text.indexOf(startToken);
    if (startIndex < 0)
        return;

    const int endIndex = text.indexOf(endToken, startIndex + startToken.size());
    if (endIndex < 0) {
        setFormat(startIndex, text.size() - startIndex, m_commentFormat);
        setCurrentBlockState(startState);
    } else {
        setFormat(startIndex, endIndex + endToken.size() - startIndex, m_commentFormat);
    }
}

void SyntaxHighlighter::highlightBlock(const QString &text)
{
    if (m_language == Language::Plain)
        return;

    applyRules(text);

    if (m_language == Language::Cpp) {
        setCurrentBlockState(0);
        if (previousBlockState() == kStateCppComment) {
            const int endIndex = text.indexOf(QStringLiteral("*/"));
            if (endIndex < 0) {
                setFormat(0, text.size(), m_commentFormat);
                setCurrentBlockState(kStateCppComment);
            } else {
                setFormat(0, endIndex + 2, m_commentFormat);
            }
        }
        applyMultilineComment(text, QStringLiteral("/*"), QStringLiteral("*/"),
                              kStateCppComment, 0);
        return;
    }

    if (m_language == Language::Lua) {
        if (previousBlockState() == kStateLuaComment) {
            const int endIndex = text.indexOf(QStringLiteral("]]"));
            if (endIndex < 0) {
                setFormat(0, text.size(), m_commentFormat);
                setCurrentBlockState(kStateLuaComment);
                return;
            }
            setFormat(0, endIndex + 2, m_commentFormat);
        }
        const int startIndex = text.indexOf(QStringLiteral("--[["));
        if (startIndex < 0)
            return;
        const int endIndex = text.indexOf(QStringLiteral("]]"), startIndex + 4);
        if (endIndex < 0) {
            setFormat(startIndex, text.size() - startIndex, m_commentFormat);
            setCurrentBlockState(kStateLuaComment);
        } else {
            setFormat(startIndex, endIndex + 2 - startIndex, m_commentFormat);
        }
        return;
    }

    if (m_language == Language::Xml) {
        if (previousBlockState() == kStateXmlComment) {
            const int endIndex = text.indexOf(QStringLiteral("-->"));
            if (endIndex < 0) {
                setFormat(0, text.size(), m_commentFormat);
                setCurrentBlockState(kStateXmlComment);
                return;
            }
            setFormat(0, endIndex + 3, m_commentFormat);
        }
        applyMultilineComment(text, QStringLiteral("<!--"), QStringLiteral("-->"),
                              kStateXmlComment, 0);
    }
}
