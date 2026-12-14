#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

struct TextCompareOptions {
    bool ignoreCase = false;
    bool ignoreWhitespace = false;
    bool showMinor = true;
};

struct TextFileData {
    bool ok = false;
    QString error;
    QString path;
    QByteArray raw;
    QString text;
    QString encoding;
    QString eol;
    QString typeName;
    QDateTime modified;
    qint64 size = 0;
};

enum class DiffRowType {
    Equal,
    Change,
    LeftOnly,
    RightOnly
};

struct DiffSpan {
    int start = 0;
    int length = 0;
};

struct DiffRow {
    DiffRowType type = DiffRowType::Equal;
    int leftLine = -1;
    int rightLine = -1;
    bool minor = false;
    QVector<DiffSpan> leftSpans;
    QVector<DiffSpan> rightSpans;
};

struct DiffSection {
    int firstRow = 0;
    int lastRow = 0;
    int firstLeftLine = 1;
    int firstRightLine = 1;
    int lastLeftLine = 1;
    int lastRightLine = 1;
};

struct DiffResult {
    QVector<DiffRow> rows;
    QVector<DiffSection> sections;
    int equalLines = 0;
    int changedLines = 0;
    int insertedLines = 0;
    int deletedLines = 0;
    int minorLines = 0;
    bool binarySame = false;
    bool hasDifferences = false;
};

class TextCompareEngine {
public:
    bool loadFile(const QString &path, const QString &encodingOverride, TextFileData *data,
                  QString *errorMessage = nullptr) const;

    DiffResult compare(const TextFileData &left, const TextFileData &right,
                       const TextCompareOptions &options) const;

    static QStringList splitLines(const QString &text);
    static QByteArray encodeText(const QString &text, const QString &encodingName,
                                 QString *errorMessage = nullptr);
};
