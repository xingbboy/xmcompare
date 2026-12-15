#include "textcomparepage.h"

#include "codeeditor.h"

#include <QJsonArray>

#include <algorithm>
#include <QScrollBar>

// 文本比较页：会话选项与视图状态的读写和键名映射。

namespace {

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

} // namespace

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
