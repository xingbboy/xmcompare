#include "textcompareengine.h"

#include "common.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringConverter>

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

QString decodeWithDecoder(QStringDecoder &decoder, const QByteArray &data, bool *ok)
{
    QString text = decoder.decode(data);
    *ok = !decoder.hasError();
    if (!text.isEmpty() && text.at(0) == QChar(0xfeff))
        text.remove(0, 1);
    return text;
}

QString decodeBytes(const QByteArray &raw, const QString &encodingOverride, QString *encodingName)
{
    const QString overrideName = encodingOverride.trimmed();
    const bool useOverride = !overrideName.isEmpty() && overrideName != QStringLiteral("自动");

    if (useOverride) {
        bool ok = true;
        if (overrideName == QLatin1String("UTF-8")) {
            QStringDecoder decoder(QStringDecoder::Utf8);
            QByteArray data = raw;
            if (data.startsWith("\xEF\xBB\xBF"))
                data.remove(0, 3);
            QString text = decodeWithDecoder(decoder, data, &ok);
            if (ok) {
                *encodingName = QStringLiteral("UTF-8");
                return text;
            }
        } else if (overrideName == QLatin1String("UTF-16 LE")
                   || overrideName == QLatin1String("UTF-16 BE")) {
            QStringDecoder decoder(overrideName.endsWith(QLatin1String("BE"))
                                       ? QStringDecoder::Utf16BE
                                       : QStringDecoder::Utf16LE);
            QByteArray data = raw;
            if (data.startsWith("\xFF\xFE") || data.startsWith("\xFE\xFF"))
                data.remove(0, 2);
            QString text = decodeWithDecoder(decoder, data, &ok);
            if (ok) {
                *encodingName = overrideName;
                return text;
            }
        } else if (overrideName == QLatin1String("Latin-1")) {
            *encodingName = QStringLiteral("Latin-1");
            return QString::fromLatin1(raw);
        } else {
            QStringDecoder decoder(overrideName.toUtf8().constData());
            if (decoder.isValid()) {
                QString text = decodeWithDecoder(decoder, raw, &ok);
                if (ok) {
                    *encodingName = overrideName;
                    return text;
                }
            }
        }
    }

    if (raw.startsWith("\xEF\xBB\xBF")) {
        QStringDecoder decoder(QStringDecoder::Utf8);
        bool ok = false;
        QString text = decodeWithDecoder(decoder, raw.mid(3), &ok);
        if (ok) {
            *encodingName = QStringLiteral("UTF-8");
            return text;
        }
    }

    if (raw.startsWith("\xFF\xFE") || raw.startsWith("\xFE\xFF")) {
        const bool littleEndian = raw.startsWith("\xFF\xFE");
        QStringDecoder decoder(littleEndian ? QStringDecoder::Utf16LE : QStringDecoder::Utf16BE);
        bool ok = false;
        QString text = decodeWithDecoder(decoder, raw.mid(2), &ok);
        if (ok) {
            *encodingName = littleEndian ? QStringLiteral("UTF-16 LE") : QStringLiteral("UTF-16 BE");
            return text;
        }
    }

    {
        QStringDecoder decoder(QStringDecoder::Utf8);
        bool ok = false;
        QString text = decodeWithDecoder(decoder, raw, &ok);
        if (ok) {
            *encodingName = QStringLiteral("UTF-8");
            return text;
        }
    }

    {
        QStringDecoder decoder("GB18030");
        if (decoder.isValid()) {
            bool ok = false;
            QString text = decodeWithDecoder(decoder, raw, &ok);
            if (ok) {
                *encodingName = QStringLiteral("GB18030");
                return text;
            }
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

void appendChangeRun(QVector<DiffRow> *rows, const QVector<int> &deleted, const QVector<int> &inserted)
{
    const int paired = qMin(deleted.size(), inserted.size());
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

} // namespace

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

    if (data->raw.size() > 100 * 1024 * 1024) {
        data->error = QStringLiteral("文件过大（超过 100 MB）");
        if (errorMessage)
            *errorMessage = data->error;
        return false;
    }

    data->size = data->raw.size();
    data->modified = info.lastModified();
    data->typeName = fileTypeName(path);
    data->eol = detectEol(data->raw);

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
    auto flushRun = [&]() {
        if (!deleted.isEmpty() || !inserted.isEmpty()) {
            appendChangeRun(&result.rows, deleted, inserted);
            deleted.clear();
            inserted.clear();
        }
    };

    if (leftMiddleCount > 0 || rightMiddleCount > 0) {
        const qint64 cells = static_cast<qint64>(leftMiddleCount + 1) * (rightMiddleCount + 1);
        constexpr qint64 maxCells = 8000000;

        if (cells <= maxCells) {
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
            const int paired = qMin(leftMiddleCount, rightMiddleCount);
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
