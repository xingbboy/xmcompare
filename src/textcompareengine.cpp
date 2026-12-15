#include "textcompareengine.h"

#include "common.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPair>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QStringConverter>
#else
#include <QTextCodec>
#endif

#include <algorithm>
#include <vector>

namespace {

QString normalizedLine(const QString &line, const TextCompareOptions &options)
{
    QString value = line;
    if (options.ignoreWhitespace)
        value = value.simplified();
    if (options.ignoreCase)
        value = value.toCaseFolded();
    return value;
}

bool linesEqual(const QString &left, const QString &right, const TextCompareOptions &options,
                bool *minor)
{
    if (left == right) {
        *minor = false;
        return true;
    }
    if (!options.ignoreCase && !options.ignoreWhitespace)
        return false;

    const bool equal = normalizedLine(left, options) == normalizedLine(right, options);
    *minor = equal;
    return equal;
}

QString detectEol(const QByteArray &raw)
{
    int crlf = 0;
    int lf = 0;
    int cr = 0;
    for (int i = 0; i < raw.size(); ++i) {
        const char c = raw.at(i);
        if (c == '\r') {
            if (i + 1 < raw.size() && raw.at(i + 1) == '\n') {
                ++crlf;
                ++i;
            } else {
                ++cr;
            }
        } else if (c == '\n') {
            ++lf;
        }
    }

    if (crlf == 0 && lf == 0 && cr == 0)
        return QStringLiteral("无换行");
    if (crlf > 0 && lf == 0 && cr == 0)
        return QStringLiteral("PC");
    if (lf > 0 && crlf == 0 && cr == 0)
        return QStringLiteral("Unix");
    if (cr > 0 && crlf == 0 && lf == 0)
        return QStringLiteral("Mac");
    return QStringLiteral("混合");
}

// Qt 6 使用 QStringConverter，Qt 5 使用 QTextCodec；这里统一成“解码是否成功”。
QString decodeWithCodec(const QByteArray &data, const QByteArray &codecName, bool *ok)
{
    *ok = false;
    QString text;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QStringDecoder decoder(codecName.constData());
    if (!decoder.isValid())
        return QString();
    text = decoder.decode(data);
    if (decoder.hasError())
        return QString();
#else
    QTextCodec *codec = QTextCodec::codecForName(codecName);
    if (!codec)
        return QString();
    QTextCodec::ConverterState state;
    text = codec->toUnicode(data.constData(), data.size(), &state);
    if (state.invalidChars > 0)
        return QString();
#endif
    if (!text.isEmpty() && text.at(0) == QChar(0xfeff))
        text.remove(0, 1);
    *ok = true;
    return text;
}

QString decodeBytes(const QByteArray &raw, const QString &encodingOverride, QString *encodingName)
{
    const QString overrideName = encodingOverride.trimmed();
    const bool useOverride = !overrideName.isEmpty() && overrideName != QStringLiteral("自动");

    if (useOverride) {
        bool ok = false;
        if (overrideName == QLatin1String("UTF-8")) {
            QByteArray data = raw;
            if (data.startsWith("\xEF\xBB\xBF"))
                data.remove(0, 3);
            const QString text = decodeWithCodec(data, QByteArrayLiteral("UTF-8"), &ok);
            if (ok) {
                *encodingName = QStringLiteral("UTF-8");
                return text;
            }
        } else if (overrideName == QLatin1String("UTF-16")
                   || overrideName == QLatin1String("UTF-16 LE")
                   || overrideName == QLatin1String("UTF-16 BE")) {
            bool bigEndian = overrideName.endsWith(QLatin1String("BE"));
            if (overrideName == QLatin1String("UTF-16"))
                bigEndian = raw.startsWith("\xFE\xFF");
            QByteArray data = raw;
            if (data.startsWith("\xFF\xFE") || data.startsWith("\xFE\xFF"))
                data.remove(0, 2);
            const QString text = decodeWithCodec(
                data, bigEndian ? QByteArrayLiteral("UTF-16BE") : QByteArrayLiteral("UTF-16LE"),
                &ok);
            if (ok) {
                *encodingName = overrideName;
                return text;
            }
        } else if (overrideName == QLatin1String("Latin-1")) {
            *encodingName = QStringLiteral("Latin-1");
            return QString::fromLatin1(raw);
        } else {
            const QString text = decodeWithCodec(raw, overrideName.toUtf8(), &ok);
            if (ok) {
                *encodingName = overrideName;
                return text;
            }
        }
    }

    if (raw.startsWith("\xEF\xBB\xBF")) {
        bool ok = false;
        const QString text = decodeWithCodec(raw.mid(3), QByteArrayLiteral("UTF-8"), &ok);
        if (ok) {
            *encodingName = QStringLiteral("UTF-8");
            return text;
        }
    }

    if (raw.startsWith("\xFF\xFE") || raw.startsWith("\xFE\xFF")) {
        const bool littleEndian = raw.startsWith("\xFF\xFE");
        bool ok = false;
        const QString text = decodeWithCodec(
            raw.mid(2),
            littleEndian ? QByteArrayLiteral("UTF-16LE") : QByteArrayLiteral("UTF-16BE"), &ok);
        if (ok) {
            *encodingName = littleEndian ? QStringLiteral("UTF-16 LE") : QStringLiteral("UTF-16 BE");
            return text;
        }
    }

    {
        bool ok = false;
        const QString text = decodeWithCodec(raw, QByteArrayLiteral("UTF-8"), &ok);
        if (ok) {
            *encodingName = QStringLiteral("UTF-8");
            return text;
        }
    }

    {
        bool ok = false;
        const QString text = decodeWithCodec(raw, QByteArrayLiteral("GB18030"), &ok);
        if (ok) {
            *encodingName = QStringLiteral("GB18030");
            return text;
        }
    }

    *encodingName = QStringLiteral("Latin-1");
    return QString::fromLatin1(raw);
}

void appendEqualRow(QVector<DiffRow> *rows, int leftLine, int rightLine, bool minor)
{
    DiffRow row;
    row.type = DiffRowType::Equal;
    row.leftLine = leftLine;
    row.rightLine = rightLine;
    row.minor = minor;
    rows->append(row);
}

void appendSpan(QVector<DiffSpan> *spans, int start, int length)
{
    if (length <= 0)
        return;
    if (!spans->isEmpty()) {
        DiffSpan &last = (*spans)[spans->size() - 1];
        if (last.start + last.length == start) {
            last.length += length;
            return;
        }
    }
    DiffSpan span;
    span.start = start;
    span.length = length;
    spans->append(span);
}

// 计算一行内部的字符级差异片段，供界面做行内高亮。
void computeInlineSpans(const QString &left, const QString &right, QVector<DiffSpan> *leftSpans,
                        QVector<DiffSpan> *rightSpans)
{
    const int leftSize = left.size();
    const int rightSize = right.size();
    if (leftSize == 0 && rightSize == 0)
        return;
    if (leftSize == 0 || rightSize == 0) {
        appendSpan(leftSpans, 0, leftSize);
        appendSpan(rightSpans, 0, rightSize);
        return;
    }

    int prefix = 0;
    while (prefix < leftSize && prefix < rightSize && left.at(prefix) == right.at(prefix))
        ++prefix;

    int suffix = 0;
    while (suffix < leftSize - prefix && suffix < rightSize - prefix
           && left.at(leftSize - 1 - suffix) == right.at(rightSize - 1 - suffix)) {
        ++suffix;
    }

    const int leftMiddle = leftSize - prefix - suffix;
    const int rightMiddle = rightSize - prefix - suffix;
    if (leftMiddle <= 0 && rightMiddle <= 0)
        return;
    if (leftMiddle <= 0) {
        appendSpan(rightSpans, prefix, rightMiddle);
        return;
    }
    if (rightMiddle <= 0) {
        appendSpan(leftSpans, prefix, leftMiddle);
        return;
    }

    constexpr qint64 kMaxCells = 250000;
    if (static_cast<qint64>(leftMiddle) * rightMiddle > kMaxCells) {
        appendSpan(leftSpans, prefix, leftMiddle);
        appendSpan(rightSpans, prefix, rightMiddle);
        return;
    }

    const int cols = rightMiddle + 1;
    std::vector<int> table(static_cast<size_t>(leftMiddle + 1) * cols, 0);
    auto at = [cols](int i, int j) { return static_cast<size_t>(i) * cols + j; };

    for (int i = leftMiddle - 1; i >= 0; --i) {
        for (int j = rightMiddle - 1; j >= 0; --j) {
            if (left.at(prefix + i) == right.at(prefix + j))
                table[at(i, j)] = table[at(i + 1, j + 1)] + 1;
            else
                table[at(i, j)] = qMax(table[at(i + 1, j)], table[at(i, j + 1)]);
        }
    }

    int i = 0;
    int j = 0;
    while (i < leftMiddle || j < rightMiddle) {
        if (i < leftMiddle && j < rightMiddle
            && left.at(prefix + i) == right.at(prefix + j)) {
            ++i;
            ++j;
        } else if (j < rightMiddle
                   && (i >= leftMiddle || table[at(i, j + 1)] >= table[at(i + 1, j)])) {
            appendSpan(rightSpans, prefix + j, 1);
            ++j;
        } else {
            appendSpan(leftSpans, prefix + i, 1);
            ++i;
        }
    }
}

void appendChangeRun(QVector<DiffRow> *rows, const QVector<int> &deleted,
                     const QVector<int> &inserted, bool pairChanges)
{
    const int paired = pairChanges ? qMin(deleted.size(), inserted.size()) : 0;
    for (int i = 0; i < paired; ++i) {
        DiffRow row;
        row.type = DiffRowType::Change;
        row.leftLine = deleted.at(i);
        row.rightLine = inserted.at(i);
        rows->append(row);
    }
    for (int i = paired; i < deleted.size(); ++i) {
        DiffRow row;
        row.type = DiffRowType::LeftOnly;
        row.leftLine = deleted.at(i);
        rows->append(row);
    }
    for (int i = paired; i < inserted.size(); ++i) {
        DiffRow row;
        row.type = DiffRowType::RightOnly;
        row.rightLine = inserted.at(i);
        rows->append(row);
    }
}

int snapshotValue(const std::vector<int> &snapshot, int distance, int diagonal)
{
    const int index = diagonal + distance;
    if (index < 0 || index >= static_cast<int>(snapshot.size()))
        return 0;
    return snapshot.at(index);
}

// 对较大的中间片段使用 Myers 差异算法（O((N+M)·D)），避免动态规划在小改动大文件上退化为全量改动。
// 返回左右匹配行（相对中间片段的下标）；距离超过上限时返回 false。
bool computeMyersMatches(const QStringList &leftLines, const QStringList &rightLines, int leftStart,
                         int leftCount, int rightStart, int rightCount, int maxDistance,
                         const TextCompareOptions &options, QVector<QPair<int, int>> *matches)
{
    const int leftSize = leftCount;
    const int rightSize = rightCount;

    auto equalAt = [&](int i, int j) {
        bool minor = false;
        return linesEqual(leftLines.at(leftStart + i), rightLines.at(rightStart + j), options,
                          &minor);
    };

    const int limit = qMin(maxDistance, leftSize + rightSize);
    std::vector<int> front(static_cast<size_t>(2 * limit + 3), 0);
    const int offset = limit + 1;
    std::vector<std::vector<int>> snapshots;
    snapshots.reserve(static_cast<size_t>(limit + 1));

    int foundDistance = -1;
    for (int distance = 0; distance <= limit; ++distance) {
        for (int diagonal = -distance; diagonal <= distance; diagonal += 2) {
            int x = 0;
            if (diagonal == -distance
                || (diagonal != distance
                    && front[offset + diagonal - 1] < front[offset + diagonal + 1])) {
                x = front[offset + diagonal + 1];
            } else {
                x = front[offset + diagonal - 1] + 1;
            }
            int y = x - diagonal;
            while (x < leftSize && y < rightSize && equalAt(x, y)) {
                ++x;
                ++y;
            }
            front[offset + diagonal] = x;
            if (x >= leftSize && y >= rightSize) {
                foundDistance = distance;
                break;
            }
        }

        std::vector<int> snapshot(static_cast<size_t>(2 * distance + 1), 0);
        for (int diagonal = -distance; diagonal <= distance; ++diagonal)
            snapshot[diagonal + distance] = front[offset + diagonal];
        snapshots.push_back(std::move(snapshot));

        if (foundDistance >= 0)
            break;
    }

    if (foundDistance < 0)
        return false;

    QVector<QPair<int, int>> reversed;
    int x = leftSize;
    int y = rightSize;
    for (int distance = foundDistance; distance > 0; --distance) {
        const std::vector<int> &previous = snapshots[static_cast<size_t>(distance - 1)];
        const int diagonal = x - y;
        int previousDiagonal = 0;
        if (diagonal == -distance
            || (diagonal != distance
                && snapshotValue(previous, distance - 1, diagonal - 1)
                    < snapshotValue(previous, distance - 1, diagonal + 1))) {
            previousDiagonal = diagonal + 1;
        } else {
            previousDiagonal = diagonal - 1;
        }
        const int previousX = snapshotValue(previous, distance - 1, previousDiagonal);
        const int previousY = previousX - previousDiagonal;
        while (x > previousX && y > previousY) {
            reversed.append(qMakePair(x - 1, y - 1));
            --x;
            --y;
        }
        x = previousX;
        y = previousY;
    }
    while (x > 0 && y > 0) {
        reversed.append(qMakePair(x - 1, y - 1));
        --x;
        --y;
    }

    std::reverse(reversed.begin(), reversed.end());
    matches->reserve(reversed.size());
    for (const QPair<int, int> &pair : reversed)
        matches->append(pair);
    return true;
}

} // namespace

QByteArray TextCompareEngine::encodeText(const QString &text, const QString &encodingName,
                                         QString *errorMessage)
{
    QString name = encodingName.trimmed();
    if (name.isEmpty() || name == QStringLiteral("自动"))
        name = QStringLiteral("UTF-8");

    const auto isAnyOf = [&name](const QStringList &aliases) {
        for (const QString &alias : aliases) {
            if (name.compare(alias, Qt::CaseInsensitive) == 0)
                return true;
        }
        return false;
    };

    QByteArray result;
    bool ok = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    bool supported = true;
    if (isAnyOf({QStringLiteral("UTF-8"), QStringLiteral("UTF8")})) {
        encoding = QStringConverter::Utf8;
    } else if (isAnyOf({QStringLiteral("UTF-16"), QStringLiteral("UTF-16 LE"),
                        QStringLiteral("UTF-16LE")})) {
        encoding = QStringConverter::Utf16LE;
    } else if (isAnyOf({QStringLiteral("UTF-16 BE"), QStringLiteral("UTF-16BE")})) {
        encoding = QStringConverter::Utf16BE;
    } else if (isAnyOf({QStringLiteral("Latin-1"), QStringLiteral("ISO-8859-1")})) {
        encoding = QStringConverter::Latin1;
    } else {
        supported = false;
    }

    if (supported) {
        QStringEncoder encoder(encoding);
        result = encoder.encode(text);
        ok = !encoder.hasError();
    }
#else
    QTextCodec *codec = QTextCodec::codecForName(name.toUtf8());
    if (codec) {
        result = codec->fromUnicode(text);
        ok = true;
    }
#endif

    if (!ok) {
        result = text.toUtf8();
        if (errorMessage)
            *errorMessage = QStringLiteral("编码 %1 不可用，已改用 UTF-8 保存。").arg(name);
    }
    return result;
}

QByteArray TextCompareEngine::encodeForWrite(const QString &text, const QString &encodingName,
                                             const QString &eol, const QByteArray &bom)
{
    QString output = text;
    output.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    output.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    if (eol == QLatin1String("PC")) {
        output.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
    } else if (eol == QLatin1String("Mac")) {
        output.replace(QStringLiteral("\n"), QStringLiteral("\r"));
    }

    QByteArray bytes = encodeText(output, encodingName);
    if (!bom.isEmpty() && !bytes.startsWith(bom))
        bytes.prepend(bom);
    return bytes;
}

QStringList TextCompareEngine::splitLines(const QString &text)
{
    QString value = text;
    value.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    value.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList lines = value.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();
    return lines;
}

bool TextCompareEngine::loadFile(const QString &path, const QString &encodingOverride,
                                 TextFileData *data, QString *errorMessage) const
{
    *data = TextFileData();
    data->path = path;

    if (path.trimmed().isEmpty()) {
        data->error = QStringLiteral("未选择文件");
        if (errorMessage)
            *errorMessage = data->error;
        return false;
    }

    const QFileInfo info(path);
    if (!info.exists()) {
        data->error = QStringLiteral("文件不存在：%1").arg(QDir::toNativeSeparators(path));
        if (errorMessage)
            *errorMessage = data->error;
        return false;
    }
    if (!info.isFile()) {
        data->error = QStringLiteral("不是文件：%1").arg(QDir::toNativeSeparators(path));
        if (errorMessage)
            *errorMessage = data->error;
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        data->error = QStringLiteral("无法读取文件：%1").arg(file.errorString());
        if (errorMessage)
            *errorMessage = data->error;
        return false;
    }

    data->raw = file.readAll();
    file.close();

    data->size = data->raw.size();
    data->modified = info.lastModified();
    data->typeName = fileTypeName(path);
    data->eol = detectEol(data->raw);
    if (data->size > 100 * 1024 * 1024)
        data->readOnlyReason = QStringLiteral("文件超过 100 MB");

    // 无 BOM 且含 NUL 的按二进制处理（UTF-16 有 BOM 时不算）；
    // 二进制文件仍显示文本差异，但禁止进入编辑模式，避免保存时把字节写坏。
    const QByteArray head = data->raw.left(8192);
    const bool hasBom = data->raw.startsWith("\xEF\xBB\xBF") || data->raw.startsWith("\xFF\xFE")
        || data->raw.startsWith("\xFE\xFF");
    data->binary = !hasBom && head.contains('\0');

    QString encoding;
    data->text = decodeBytes(data->raw, encodingOverride, &encoding);
    data->encoding = encoding;
    data->text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    data->text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    data->ok = true;
    return true;
}

DiffResult TextCompareEngine::compare(const TextFileData &left, const TextFileData &right,
                                      const TextCompareOptions &options) const
{
    DiffResult result;
    result.binarySame = left.ok && right.ok && left.raw == right.raw;

    if (!left.ok || !right.ok)
        return result;

    const QStringList leftLines = splitLines(left.text);
    const QStringList rightLines = splitLines(right.text);

    const int leftCount = leftLines.size();
    const int rightCount = rightLines.size();

    int prefix = 0;
    while (prefix < leftCount && prefix < rightCount) {
        bool minor = false;
        if (!linesEqual(leftLines.at(prefix), rightLines.at(prefix), options, &minor))
            break;
        appendEqualRow(&result.rows, prefix + 1, prefix + 1, minor && options.showMinor);
        if (minor && options.showMinor)
            ++result.minorLines;
        ++prefix;
    }

    int suffix = 0;
    while (suffix < leftCount - prefix && suffix < rightCount - prefix) {
        const int leftIndex = leftCount - 1 - suffix;
        const int rightIndex = rightCount - 1 - suffix;
        bool minor = false;
        if (!linesEqual(leftLines.at(leftIndex), rightLines.at(rightIndex), options, &minor))
            break;
        ++suffix;
    }

    const int leftMiddleCount = leftCount - prefix - suffix;
    const int rightMiddleCount = rightCount - prefix - suffix;

    QVector<int> deleted;
    QVector<int> inserted;
    const bool pairChanges = options.align != LineAlignMode::NoPair;
    auto flushRun = [&]() {
        if (!deleted.isEmpty() || !inserted.isEmpty()) {
            appendChangeRun(&result.rows, deleted, inserted, pairChanges);
            deleted.clear();
            inserted.clear();
        }
    };

    if (leftMiddleCount > 0 || rightMiddleCount > 0) {
        const qint64 cells = static_cast<qint64>(leftMiddleCount + 1) * (rightMiddleCount + 1);
        constexpr qint64 maxCells = 8000000;

        if (options.align == LineAlignMode::ByLine) {
            // 逐行对齐：跳过内容匹配，整个中间片段按行号配对。
            for (int index = 0; index < leftMiddleCount; ++index)
                deleted.append(prefix + index + 1);
            for (int index = 0; index < rightMiddleCount; ++index)
                inserted.append(prefix + index + 1);
            flushRun();
        } else if (cells <= maxCells) {
            const int cols = rightMiddleCount + 1;
            std::vector<int> dp(static_cast<size_t>(cells), 0);
            auto at = [cols](int i, int j) { return static_cast<size_t>(i) * cols + j; };

            for (int i = leftMiddleCount - 1; i >= 0; --i) {
                for (int j = rightMiddleCount - 1; j >= 0; --j) {
                    bool minor = false;
                    if (linesEqual(leftLines.at(prefix + i), rightLines.at(prefix + j), options,
                                   &minor)) {
                        dp[at(i, j)] = dp[at(i + 1, j + 1)] + 1;
                    } else {
                        dp[at(i, j)] = qMax(dp[at(i + 1, j)], dp[at(i, j + 1)]);
                    }
                }
            }

            int i = 0;
            int j = 0;
            while (i < leftMiddleCount || j < rightMiddleCount) {
                bool minor = false;
                if (i < leftMiddleCount && j < rightMiddleCount
                    && linesEqual(leftLines.at(prefix + i), rightLines.at(prefix + j), options,
                                  &minor)) {
                    flushRun();
                    appendEqualRow(&result.rows, prefix + i + 1, prefix + j + 1,
                                   minor && options.showMinor);
                    if (minor && options.showMinor)
                        ++result.minorLines;
                    ++i;
                    ++j;
                } else if (j < rightMiddleCount
                           && (i >= leftMiddleCount || dp[at(i, j + 1)] >= dp[at(i + 1, j)])) {
                    inserted.append(prefix + j + 1);
                    ++j;
                } else {
                    deleted.append(prefix + i + 1);
                    ++i;
                }
            }
            flushRun();
        } else {
            QVector<QPair<int, int>> matches;
            const bool matched = computeMyersMatches(leftLines, rightLines, prefix,
                                                     leftMiddleCount, prefix, rightMiddleCount,
                                                     2000, options, &matches);
            if (matched) {
                QVector<int> deletedRun;
                QVector<int> insertedRun;
                auto flushMiddle = [&]() {
                    if (deletedRun.isEmpty() && insertedRun.isEmpty())
                        return;
                    appendChangeRun(&result.rows, deletedRun, insertedRun, pairChanges);
                    deletedRun.clear();
                    insertedRun.clear();
                };

                int leftIndex = 0;
                int rightIndex = 0;
                for (const QPair<int, int> &match : matches) {
                    while (leftIndex < match.first) {
                        deletedRun.append(prefix + leftIndex + 1);
                        ++leftIndex;
                    }
                    while (rightIndex < match.second) {
                        insertedRun.append(prefix + rightIndex + 1);
                        ++rightIndex;
                    }
                    flushMiddle();

                    bool minor = false;
                    linesEqual(leftLines.at(prefix + leftIndex), rightLines.at(prefix + rightIndex),
                               options, &minor);
                    appendEqualRow(&result.rows, prefix + leftIndex + 1, prefix + rightIndex + 1,
                                   minor && options.showMinor);
                    if (minor && options.showMinor)
                        ++result.minorLines;
                    ++leftIndex;
                    ++rightIndex;
                }
                while (leftIndex < leftMiddleCount) {
                    deletedRun.append(prefix + leftIndex + 1);
                    ++leftIndex;
                }
                while (rightIndex < rightMiddleCount) {
                    insertedRun.append(prefix + rightIndex + 1);
                    ++rightIndex;
                }
                flushMiddle();
            } else {
                const int paired = pairChanges ? qMin(leftMiddleCount, rightMiddleCount) : 0;
                for (int index = 0; index < paired; ++index) {
                    DiffRow row;
                    row.type = DiffRowType::Change;
                    row.leftLine = prefix + index + 1;
                    row.rightLine = prefix + index + 1;
                    result.rows.append(row);
                }
                for (int index = paired; index < leftMiddleCount; ++index) {
                    DiffRow row;
                    row.type = DiffRowType::LeftOnly;
                    row.leftLine = prefix + index + 1;
                    result.rows.append(row);
                }
                for (int index = paired; index < rightMiddleCount; ++index) {
                    DiffRow row;
                    row.type = DiffRowType::RightOnly;
                    row.rightLine = prefix + index + 1;
                    result.rows.append(row);
                }
            }
        }
    }

    for (int index = 0; index < suffix; ++index) {
        const int leftIndex = leftCount - suffix + index;
        const int rightIndex = rightCount - suffix + index;
        bool minor = false;
        linesEqual(leftLines.at(leftIndex), rightLines.at(rightIndex), options, &minor);
        appendEqualRow(&result.rows, leftIndex + 1, rightIndex + 1, minor && options.showMinor);
        if (minor && options.showMinor)
            ++result.minorLines;
    }

    for (int i = 0; i < result.rows.size(); ++i) {
        DiffRow &row = result.rows[i];
        if (row.type == DiffRowType::Change && row.leftLine > 0 && row.rightLine > 0) {
            const QString &leftLine = leftLines.at(row.leftLine - 1);
            const QString &rightLine = rightLines.at(row.rightLine - 1);
            if (leftLine != rightLine) {
                TextCompareOptions minorOptions;
                minorOptions.ignoreCase = true;
                minorOptions.ignoreWhitespace = true;
                if (normalizedLine(leftLine, minorOptions) == normalizedLine(rightLine, minorOptions))
                    row.minor = true;
            }
        }
    }

    for (DiffRow &row : result.rows) {
        const bool interesting = row.type == DiffRowType::Change
            || (row.type == DiffRowType::Equal && row.minor && options.showMinor);
        if (!interesting || row.leftLine <= 0 || row.rightLine <= 0)
            continue;
        if (row.leftLine > leftLines.size() || row.rightLine > rightLines.size())
            continue;
        computeInlineSpans(leftLines.at(row.leftLine - 1), rightLines.at(row.rightLine - 1),
                           &row.leftSpans, &row.rightSpans);
    }

    result.minorLines = 0;
    for (int i = 0; i < result.rows.size(); ++i) {
        const DiffRow &row = result.rows.at(i);
        if (row.minor && options.showMinor)
            ++result.minorLines;
        if (row.type == DiffRowType::Equal) {
            ++result.equalLines;
            continue;
        }

        result.hasDifferences = true;
        if (row.type == DiffRowType::Change)
            ++result.changedLines;
        else if (row.type == DiffRowType::LeftOnly)
            ++result.deletedLines;
        else if (row.type == DiffRowType::RightOnly)
            ++result.insertedLines;
    }

    int sectionStart = -1;
    for (int i = 0; i <= result.rows.size(); ++i) {
        const bool isChange = i < result.rows.size()
            && (result.rows.at(i).type != DiffRowType::Equal || result.rows.at(i).minor);
        if (isChange && sectionStart < 0) {
            sectionStart = i;
        } else if (!isChange && sectionStart >= 0) {
            DiffSection section;
            section.firstRow = sectionStart;
            section.lastRow = i - 1;
            section.firstLeftLine = 1;
            section.firstRightLine = 1;
            section.lastLeftLine = 1;
            section.lastRightLine = 1;
            bool leftSet = false;
            bool rightSet = false;
            for (int row = sectionStart; row <= section.lastRow; ++row) {
                const DiffRow &diffRow = result.rows.at(row);
                if (diffRow.leftLine > 0) {
                    if (!leftSet) {
                        section.firstLeftLine = diffRow.leftLine;
                        leftSet = true;
                    }
                    section.lastLeftLine = diffRow.leftLine;
                }
                if (diffRow.rightLine > 0) {
                    if (!rightSet) {
                        section.firstRightLine = diffRow.rightLine;
                        rightSet = true;
                    }
                    section.lastRightLine = diffRow.rightLine;
                }
            }
            result.sections.append(section);
            sectionStart = -1;
        }
    }

    return result;
}
