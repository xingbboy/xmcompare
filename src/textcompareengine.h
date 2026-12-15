#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

// 差异区段内左右行的配对方式；默认按内容匹配（自动）。
enum class LineAlignMode {
    Auto,   // 按内容自动匹配，尽量找出真正相等的行
    ByLine, // 逐行对齐：从首个差异起按行号一一配对
    NoPair  // 不对齐：左右独有行不配对（只产生删除/插入）
};

struct TextCompareOptions {
    bool ignoreCase = false;
    bool ignoreWhitespace = false;
    bool showMinor = true;
    LineAlignMode align = LineAlignMode::Auto;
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
    // 无 BOM 且含 NUL 字节的文件按二进制处理：仍可比较，但不允许按文本编辑保存。
    bool binary = false;
    // 非空表示文件进入了只读模式（超大文件），内容仍可比较、查找与导航。
    QString readOnlyReason;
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
    // 按指定行尾与编码生成写回磁盘的字节，必要时补 BOM。
    static QByteArray encodeForWrite(const QString &text, const QString &encodingName,
                                     const QString &eol,
                                     const QByteArray &bom = QByteArray());
};
