#include "foldercompareengine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QStringConverter>
#else
#include <QTextCodec>
#endif

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <algorithm>

namespace {

#ifdef Q_OS_WIN
constexpr int kMaxPathLength = 259;
#else
constexpr int kMaxPathLength = 4095;
#endif

constexpr int kMaxIssues = 500;
constexpr qint64 kMaxDecodedCompareSize = 32 * 1024 * 1024;

FolderEntry makeEntry(const QFileInfo &info)
{
    FolderEntry entry;
    if (!info.exists())
        return entry;

    entry.exists = true;
    entry.name = info.fileName();
    entry.path = info.absoluteFilePath();
    entry.isDir = info.isDir();
    entry.isSymLink = info.isSymbolicLink();
    entry.size = info.isDir() ? 0 : info.size();
    entry.modified = info.lastModified();
    entry.cloudPlaceholder = !info.isDir()
        && FolderCompareEngine::isCloudPlaceholderFile(entry.path);
    return entry;
}

QString entryKey(const QString &name)
{
    return name.toCaseFolded();
}

bool sameFileContent(const QString &leftPath, const QString &rightPath)
{
    QFile left(leftPath);
    QFile right(rightPath);
    if (!left.open(QIODevice::ReadOnly) || !right.open(QIODevice::ReadOnly))
        return false;

    constexpr qint64 chunk = 64 * 1024;
    QByteArray leftBuffer;
    QByteArray rightBuffer;
    while (true) {
        leftBuffer = left.read(chunk);
        rightBuffer = right.read(chunk);
        if (leftBuffer != rightBuffer)
            return false;
        if (leftBuffer.isEmpty())
            break;
    }
    return true;
}

// 逐字节比较，并给出第一个不同字节的偏移，供结果对话框显示定位信息。
bool sameFileContentWithOffset(const QString &leftPath, const QString &rightPath, qint64 *differAt,
                               QString *error)
{
    if (differAt)
        *differAt = -1;
    QFile leftFile(leftPath);
    QFile rightFile(rightPath);
    if (!leftFile.open(QIODevice::ReadOnly) || !rightFile.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("无法读取文件：%1")
                         .arg(QDir::toNativeSeparators(leftFile.isOpen() ? rightPath : leftPath));
        }
        return false;
    }

    constexpr qint64 kChunk = 64 * 1024;
    QByteArray leftBuffer;
    QByteArray rightBuffer;
    qint64 offset = 0;
    while (true) {
        leftBuffer = leftFile.read(kChunk);
        rightBuffer = rightFile.read(kChunk);
        const qint64 chunk = qMin(leftBuffer.size(), rightBuffer.size());
        for (qint64 i = 0; i < chunk; ++i) {
            if (leftBuffer.at(int(i)) != rightBuffer.at(int(i))) {
                if (differAt)
                    *differAt = offset + i;
                return false;
            }
        }
        offset += chunk;
        if (leftBuffer.size() != rightBuffer.size()) {
            if (differAt)
                *differAt = offset;
            return false;
        }
        if (leftBuffer.isEmpty())
            return true;
    }
}

// 流式 CRC32（与 zlib 相同的多项式与初值），用于“CRC 比较”。
quint32 crc32Update(quint32 crc, const QByteArray &chunk)
{
    static quint32 table[256];
    static bool tableReady = false;
    if (!tableReady) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = (value & 1u) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
            table[i] = value;
        }
        tableReady = true;
    }
    for (const char byte : chunk) {
        crc = table[(crc ^ static_cast<quint8>(byte)) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}

bool sameFileCrc32(const QString &leftPath, const QString &rightPath, QString *error)
{
    QFile left(leftPath);
    QFile right(rightPath);
    if (!left.open(QIODevice::ReadOnly) || !right.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("无法读取文件：%1")
                         .arg(QDir::toNativeSeparators(left.isOpen() ? rightPath : leftPath));
        }
        return false;
    }

    constexpr qint64 kChunk = 256 * 1024;
    quint32 leftCrc = 0xFFFFFFFFu;
    quint32 rightCrc = 0xFFFFFFFFu;
    while (true) {
        const QByteArray leftBuffer = left.read(kChunk);
        const QByteArray rightBuffer = right.read(kChunk);
        leftCrc = crc32Update(leftCrc, leftBuffer);
        rightCrc = crc32Update(rightCrc, rightBuffer);
        if (leftBuffer.isEmpty() && rightBuffer.isEmpty())
            break;
    }
    return (leftCrc ^ 0xFFFFFFFFu) == (rightCrc ^ 0xFFFFFFFFu);
}

bool decodeWithCodec(const QByteArray &data, const QByteArray &codecName, QString *out)
{
    QString text;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QStringDecoder decoder(codecName.constData());
    if (!decoder.isValid())
        return false;
    text = decoder.decode(data);
    if (decoder.hasError())
        return false;
#else
    QTextCodec *codec = QTextCodec::codecForName(codecName);
    if (!codec)
        return false;
    QTextCodec::ConverterState state;
    text = codec->toUnicode(data.constData(), data.size(), &state);
    if (state.invalidChars > 0)
        return false;
#endif
    if (!text.isEmpty() && text.at(0) == QChar(0xfeff))
        text.remove(0, 1);
    *out = text;
    return true;
}

// 编码无关比较：按 BOM 或最常见的编码解码成文本后比较，再做行尾归一化。
QString decodeForCompare(const QByteArray &raw, bool *decoded)
{
    *decoded = false;
    QString text;
    if (raw.startsWith("\xEF\xBB\xBF")) {
        if (decodeWithCodec(raw.mid(3), QByteArrayLiteral("UTF-8"), &text)) {
            *decoded = true;
            return text;
        }
    }
    if (raw.startsWith("\xFF\xFE")) {
        if (decodeWithCodec(raw.mid(2), QByteArrayLiteral("UTF-16LE"), &text)) {
            *decoded = true;
            return text;
        }
    }
    if (raw.startsWith("\xFE\xFF")) {
        if (decodeWithCodec(raw.mid(2), QByteArrayLiteral("UTF-16BE"), &text)) {
            *decoded = true;
            return text;
        }
    }
    if (decodeWithCodec(raw, QByteArrayLiteral("UTF-8"), &text)) {
        *decoded = true;
        return text;
    }
    if (decodeWithCodec(raw, QByteArrayLiteral("GB18030"), &text)) {
        *decoded = true;
        return text;
    }
    *decoded = true;
    return QString::fromLatin1(raw);
}

QString normalizeLineEndings(const QString &text)
{
    QString value = text;
    value.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    value.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return value;
}

bool sameFileTextContent(const QString &leftPath, const QString &rightPath)
{
    QFile leftFile(leftPath);
    QFile rightFile(rightPath);
    if (!leftFile.open(QIODevice::ReadOnly) || !rightFile.open(QIODevice::ReadOnly))
        return false;
    if (leftFile.size() > kMaxDecodedCompareSize || rightFile.size() > kMaxDecodedCompareSize)
        return sameFileContent(leftPath, rightPath);

    const QByteArray leftRaw = leftFile.readAll();
    const QByteArray rightRaw = rightFile.readAll();
    // UTF-16 文本天然含 NUL 字节，只有“无 BOM 且含 NUL”才按二进制处理。
    const auto hasBom = [](const QByteArray &raw) {
        return raw.startsWith("\xEF\xBB\xBF") || raw.startsWith("\xFF\xFE")
            || raw.startsWith("\xFE\xFF");
    };
    if ((!hasBom(leftRaw) && leftRaw.indexOf('\0') >= 0)
        || (!hasBom(rightRaw) && rightRaw.indexOf('\0') >= 0)) {
        return sameFileContent(leftPath, rightPath);
    }

    bool leftDecoded = false;
    bool rightDecoded = false;
    const QString leftText = decodeForCompare(leftRaw, &leftDecoded);
    const QString rightText = decodeForCompare(rightRaw, &rightDecoded);
    if (!leftDecoded || !rightDecoded)
        return sameFileContent(leftPath, rightPath);
    return normalizeLineEndings(leftText) == normalizeLineEndings(rightText);
}

QStringList splitPatterns(const QStringList &patterns)
{
    QStringList result;
    for (const QString &pattern : patterns) {
        const QStringList parts = pattern.split(QRegularExpression(QStringLiteral("[;|]")),
                                                Qt::SkipEmptyParts);
        for (const QString &part : parts) {
            const QString clean = part.trimmed();
            if (!clean.isEmpty())
                result.append(clean);
        }
    }
    return result;
}

} // namespace

FolderCompareEngine::FolderCompareEngine() = default;

void FolderCompareEngine::setOptions(const FolderCompareOptions &options)
{
    m_options = options;
}

FolderCompareOptions FolderCompareEngine::options() const
{
    return m_options;
}

QString contentCompareModeKey(ContentCompareMode mode)
{
    switch (mode) {
    case ContentCompareMode::Binary:
        return QStringLiteral("binary");
    case ContentCompareMode::Rules:
        return QStringLiteral("rules");
    case ContentCompareMode::Crc:
    default:
        return QStringLiteral("crc");
    }
}

ContentCompareMode contentCompareModeFromKey(const QString &key, ContentCompareMode fallback)
{
    if (key == QLatin1String("crc"))
        return ContentCompareMode::Crc;
    if (key == QLatin1String("binary"))
        return ContentCompareMode::Binary;
    if (key == QLatin1String("rules"))
        return ContentCompareMode::Rules;
    return fallback;
}

QString differenceReasonName(DifferenceReason reason)
{
    switch (reason) {
    case DifferenceReason::LeftOnly:
        return QStringLiteral("仅左侧存在");
    case DifferenceReason::RightOnly:
        return QStringLiteral("仅右侧存在");
    case DifferenceReason::TypeMismatch:
        return QStringLiteral("一侧是文件夹、一侧是文件");
    case DifferenceReason::SizeDifferent:
        return QStringLiteral("大小不同");
    case DifferenceReason::TimestampDifferent:
        return QStringLiteral("修改时间不同");
    case DifferenceReason::ContentDifferent:
        return QStringLiteral("内容不同");
    case DifferenceReason::ContentUnreadable:
        return QStringLiteral("内容无法读取");
    case DifferenceReason::ChildDifferent:
        return QStringLiteral("子项存在差异");
    case DifferenceReason::None:
    default:
        return QStringLiteral("无差异");
    }
}

bool FolderCompareEngine::filesEqual(const QString &leftPath, const QString &rightPath,
                                     ContentCompareMode mode, qint64 *differAt, QString *error)
{
    if (differAt)
        *differAt = -1;
    switch (mode) {
    case ContentCompareMode::Crc:
        return sameFileCrc32(leftPath, rightPath, error);
    case ContentCompareMode::Rules:
        return sameFileTextContent(leftPath, rightPath);
    case ContentCompareMode::Binary:
    default:
        return sameFileContentWithOffset(leftPath, rightPath, differAt, error);
    }
}

void FolderCompareEngine::clearCache()
{
    m_cache.clear();
    m_cacheHits = 0;
    m_cacheMisses = 0;
}

bool FolderCompareEngine::isCloudPlaceholderFile(const QString &path)
{
#ifdef Q_OS_WIN
    const QString native = QDir::toNativeSeparators(path);
    const DWORD attributes = GetFileAttributesW(
        reinterpret_cast<const wchar_t *>(native.utf16()));
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return false;
    constexpr DWORD kRecallOnDataAccess = 0x00400000;
    constexpr DWORD kRecallOnOpen = 0x00040000;
    constexpr DWORD kOffline = 0x00001000;
    return (attributes & (kRecallOnDataAccess | kRecallOnOpen | kOffline)) != 0;
#else
    Q_UNUSED(path)
    return false;
#endif
}

QString FolderCompareEngine::normalizedPattern(const QString &pattern)
{
    QString value = pattern.trimmed();
    if (value.isEmpty() || value == QLatin1String("*") || value == QLatin1String("*.*"))
        return QString();
    if (!value.contains(QLatin1Char('*')) && !value.contains(QLatin1Char('?')))
        value = QLatin1Char('*') + value + QLatin1Char('*');
    return value;
}

bool FolderCompareEngine::nameMatchesAnyPattern(const QString &name, const QStringList &patterns)
{
    const QStringList list = splitPatterns(patterns);
    if (list.isEmpty())
        return true;

    bool hasUsable = false;
    for (const QString &pattern : list) {
        const QString normalized = normalizedPattern(pattern);
        if (normalized.isEmpty())
            continue;
        hasUsable = true;
        const QRegularExpression expression(
            QRegularExpression::wildcardToRegularExpression(normalized),
            QRegularExpression::CaseInsensitiveOption);
        if (expression.match(name).hasMatch())
            return true;
    }
    return !hasUsable;
}

bool FolderCompareEngine::typeMatchesFilter(const QString &name, const QStringList &extensions)
{
    const QStringList list = splitPatterns(extensions);
    if (list.isEmpty())
        return true;

    const QFileInfo info(name);
    const QString suffix = info.suffix().toLower();
    for (const QString &raw : list) {
        QString extension = raw.trimmed().toLower();
        if (extension.startsWith(QLatin1String("*.")))
            extension.remove(0, 2);
        else if (extension.startsWith(QLatin1Char('.')))
            extension.remove(0, 1);
        if (extension.isEmpty())
            continue;
        if (suffix == extension)
            return true;
    }
    return false;
}

void FolderCompareEngine::resetScanState()
{
    m_root = std::make_unique<FolderNode>();
    m_root->name = QStringLiteral("root");
    m_root->depth = 0;
    m_pending.clear();
    m_issues.clear();
    m_leftFileCount = 0;
    m_rightFileCount = 0;
    m_leftTotalSize = 0;
    m_rightTotalSize = 0;
    m_nodeCount = 0;
    m_scannedDirectories = 0;
    m_truncated = false;
    m_scanning = false;
    m_cancelled = false;
    m_leftError.clear();
    m_rightError.clear();
}

bool FolderCompareEngine::resolveRoot(const QString &leftDir, const QString &rightDir,
                                      QString *errorMessage)
{
    auto resolveSide = [this](const QString &path, FolderEntry *entry, QString *error) {
        if (path.trimmed().isEmpty())
            return true;

        const QFileInfo info(path);
        if (!info.exists()) {
            *error = QStringLiteral("路径不存在：%1").arg(QDir::toNativeSeparators(path));
            return false;
        }
        if (!info.isDir()) {
            *error = QStringLiteral("不是文件夹：%1").arg(QDir::toNativeSeparators(path));
            return false;
        }
        *entry = makeEntry(info);
        return true;
    };

    FolderEntry left;
    FolderEntry right;
    const bool leftValid = resolveSide(leftDir, &left, &m_leftError);
    const bool rightValid = resolveSide(rightDir, &right, &m_rightError);

    if (!leftValid && !rightValid && !leftDir.isEmpty() && !rightDir.isEmpty()) {
        if (errorMessage)
            *errorMessage = m_leftError + QLatin1Char('\n') + m_rightError;
        return false;
    }

    if (leftValid && left.exists) {
        m_root->left = left;
        m_root->left.name = left.name;
    }
    if (rightValid && right.exists) {
        m_root->right = right;
        m_root->right.name = right.name;
    }

    if (!m_root->left.exists && !m_root->right.exists)
        return !leftDir.isEmpty() || !rightDir.isEmpty();

    enqueueDirectory(m_root.get());
    return true;
}

bool FolderCompareEngine::beginCompare(const QString &leftDir, const QString &rightDir,
                                       QString *errorMessage)
{
    resetScanState();
    const bool ok = resolveRoot(leftDir, rightDir, errorMessage);
    m_scanning = ok && !m_pending.isEmpty();
    return ok;
}

bool FolderCompareEngine::compare(const QString &leftDir, const QString &rightDir,
                                  QString *errorMessage)
{
    if (!beginCompare(leftDir, rightDir, errorMessage))
        return false;
    while (stepScan(64)) {
    }
    finishCompare();
    return true;
}

void FolderCompareEngine::enqueueDirectory(FolderNode *node)
{
    if (!node)
        return;
    if (m_options.maxDepth > 0 && node->depth >= m_options.maxDepth && node->parent != nullptr)
        return;
    if (node->left.exists && node->left.isSymLink)
        return;
    if (node->right.exists && node->right.isSymLink)
        return;
    if (!node->left.exists && !node->right.exists)
        return;
    m_pending.append(PendingDirectory{node});
}

bool FolderCompareEngine::listDirectory(const FolderEntry &entry, const QString &relativePath,
                                        const QString &side, QVector<FolderEntry> *entries)
{
    entries->clear();
    if (!entry.exists || !entry.isDir)
        return true;

    if (entry.path.size() > kMaxPathLength) {
        addIssue(relativePath, side, QStringLiteral("路径过长，已跳过"));
        return false;
    }

    const QFileInfo dirInfo(entry.path);
    if (!dirInfo.isReadable()) {
        addIssue(relativePath, side, QStringLiteral("无权限读取该文件夹"));
        return false;
    }

    const qint64 modifiedMs = dirInfo.lastModified().toMSecsSinceEpoch();
    const auto cached = m_cache.constFind(entry.path);
    if (cached != m_cache.constEnd() && cached.value().modifiedMs == modifiedMs) {
        // 目录本身没变：复用名字列表，只重新读取每个条目的元数据。
        ++m_cacheHits;
        const QDir dir(entry.path);
        for (const QString &name : cached.value().names) {
            const QFileInfo childInfo(dir.filePath(name));
            if (!childInfo.exists() && !childInfo.isSymbolicLink())
                continue;
            entries->append(makeEntry(childInfo));
        }
        return true;
    }

    ++m_cacheMisses;
    QDir dir(entry.path);
    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot;
    if (m_options.includeHidden)
        filters |= QDir::Hidden;
    if (m_options.includeSystem)
        filters |= QDir::System;
    dir.setFilter(filters);
    dir.setSorting(QDir::NoSort);

    const QFileInfoList infos = dir.entryInfoList();
    CachedListing listing;
    listing.modifiedMs = modifiedMs;
    listing.names.reserve(infos.size());
    for (const QFileInfo &info : infos) {
        entries->append(makeEntry(info));
        listing.names.append(info.fileName());
    }
    m_cache.insert(entry.path, listing);

    std::stable_sort(entries->begin(), entries->end(),
                     [](const FolderEntry &a, const FolderEntry &b) {
                         if (a.isDir != b.isDir)
                             return a.isDir;
                         const int folded =
                             QString::compare(a.name, b.name, Qt::CaseInsensitive);
                         if (folded != 0)
                             return folded < 0;
                         return a.name < b.name;
                     });
    return true;
}

bool FolderCompareEngine::stepScan(int maxDirectories)
{
    if (!m_scanning)
        return false;

    int processed = 0;
    while (!m_pending.isEmpty() && processed < qMax(1, maxDirectories)) {
        const PendingDirectory task = m_pending.takeFirst();
        if (!task.node)
            continue;
        scanOneDirectory(task.node);
        ++processed;
    }

    if (m_pending.isEmpty()) {
        m_scanning = false;
        return false;
    }
    return true;
}

void FolderCompareEngine::scanOneDirectory(FolderNode *node)
{
    ++m_scannedDirectories;

    const QString relative = relativePathFor(node);
    QVector<FolderEntry> leftEntries;
    QVector<FolderEntry> rightEntries;
    const bool leftOk = listDirectory(node->left, relative, QStringLiteral("左侧"), &leftEntries);
    const bool rightOk =
        listDirectory(node->right, relative, QStringLiteral("右侧"), &rightEntries);

    // 单侧缺失时仍扫描存在的一侧，便于展示“仅左侧 / 仅右侧”的完整内容。
    if (!leftOk && node->left.error.isEmpty())
        node->left.error = QStringLiteral("无法读取该文件夹");
    if (!rightOk && node->right.error.isEmpty())
        node->right.error = QStringLiteral("无法读取该文件夹");

    QMap<QString, FolderEntry> leftById;
    QMap<QString, FolderEntry> rightById;
    for (const FolderEntry &entry : leftEntries) {
        QString key = entryKey(entry.name);
        if (leftById.contains(key))
            key += QLatin1Char('\x1f') + entry.name;
        leftById.insert(key, entry);
    }
    for (const FolderEntry &entry : rightEntries) {
        QString key = entryKey(entry.name);
        if (rightById.contains(key))
            key += QLatin1Char('\x1f') + entry.name;
        rightById.insert(key, entry);
    }

    QSet<QString> keys;
    for (auto it = leftById.constBegin(); it != leftById.constEnd(); ++it)
        keys.insert(it.key());
    for (auto it = rightById.constBegin(); it != rightById.constEnd(); ++it)
        keys.insert(it.key());

    QStringList sortedKeys;
    sortedKeys.reserve(keys.size());
    for (const QString &key : keys)
        sortedKeys.append(key);
    std::sort(sortedKeys.begin(), sortedKeys.end(), [&](const QString &a, const QString &b) {
        const FolderEntry leftA = leftById.value(a);
        const FolderEntry rightA = rightById.value(a);
        const FolderEntry leftB = leftById.value(b);
        const FolderEntry rightB = rightById.value(b);
        const bool dirA = (leftA.exists && leftA.isDir) || (!leftA.exists && rightA.isDir);
        const bool dirB = (leftB.exists && leftB.isDir) || (!leftB.exists && rightB.isDir);
        if (dirA != dirB)
            return dirA;
        const QString nameA = leftA.exists ? leftA.name : rightA.name;
        const QString nameB = leftB.exists ? leftB.name : rightB.name;
        const int folded = QString::compare(nameA, nameB, Qt::CaseInsensitive);
        if (folded != 0)
            return folded < 0;
        return nameA < nameB;
    });

    for (const QString &key : sortedKeys) {
        if (m_nodeCount >= m_options.maxNodes) {
            m_truncated = true;
            break;
        }

        auto nodePtr = std::make_unique<FolderNode>();
        nodePtr->parent = node;
        nodePtr->depth = node->depth + 1;
        nodePtr->left = leftById.value(key);
        nodePtr->right = rightById.value(key);
        nodePtr->name = nodePtr->left.exists ? nodePtr->left.name : nodePtr->right.name;
        if (nodePtr->left.exists)
            nodePtr->left.name = nodePtr->name;
        if (nodePtr->right.exists)
            nodePtr->right.name = nodePtr->name;

        markEntryIssues(nodePtr.get());
        nodePtr->status = evaluateFile(nodePtr.get());

        FolderNode *raw = nodePtr.get();
        node->children.push_back(std::move(nodePtr));
        ++m_nodeCount;

        const bool leftDir = raw->left.exists && raw->left.isDir;
        const bool rightDir = raw->right.exists && raw->right.isDir;
        const bool typeMismatch = raw->left.exists && raw->right.exists
            && (raw->left.isDir != raw->right.isDir);
        if (typeMismatch)
            continue;

        if ((leftDir || rightDir) && m_options.recursive
            && (m_options.maxDepth <= 0 || raw->depth < m_options.maxDepth)) {
            enqueueDirectory(raw);
        }
    }
}

void FolderCompareEngine::markEntryIssues(FolderNode *node)
{
    const QString relative = relativePathFor(node);
    for (int sideIndex = 0; sideIndex < 2; ++sideIndex) {
        FolderEntry &entry = sideIndex == 0 ? node->left : node->right;
        const QString side = sideIndex == 0 ? QStringLiteral("左侧") : QStringLiteral("右侧");
        if (!entry.exists)
            continue;
        if (entry.isSymLink && entry.isDir) {
            entry.error = QStringLiteral("符号链接（未跟随，避免目录环）");
            addIssue(relative, side, entry.error);
        } else if (entry.isSymLink) {
            entry.error = QStringLiteral("符号链接（未跟随）");
        }
        if (entry.cloudPlaceholder) {
            entry.error = QStringLiteral("云占位文件，内容可能尚未下载");
            addIssue(relative, side, entry.error);
        }
        if (entry.path.size() > kMaxPathLength) {
            entry.error = QStringLiteral("路径过长");
            addIssue(relative, side, entry.error);
        }
    }
}

void FolderCompareEngine::addIssue(const QString &relativePath, const QString &side,
                                   const QString &message)
{
    if (m_issues.size() >= kMaxIssues)
        return;
    FolderScanIssue issue;
    issue.relativePath = relativePath.isEmpty() ? QStringLiteral(".") : relativePath;
    issue.side = side;
    issue.message = message;
    m_issues.append(issue);
}

EntryStatus FolderCompareEngine::evaluateFile(FolderNode *node) const
{
    node->reason = DifferenceReason::None;

    if (!node->left.exists) {
        if (!node->right.exists)
            return EntryStatus::Same;
        node->reason = DifferenceReason::RightOnly;
        return EntryStatus::RightOnly;
    }
    if (!node->right.exists) {
        node->reason = DifferenceReason::LeftOnly;
        return EntryStatus::LeftOnly;
    }

    if (node->left.isDir != node->right.isDir) {
        node->reason = DifferenceReason::TypeMismatch;
        return EntryStatus::Different;
    }

    if (node->left.isDir) {
        for (const auto &child : node->children) {
            if (child->status != EntryStatus::Same) {
                node->reason = DifferenceReason::ChildDifferent;
                return EntryStatus::Different;
            }
        }
        return EntryStatus::Same;
    }

    const bool skipSize = (m_options.compareContents
                           && m_options.contentMode == ContentCompareMode::Rules)
        || m_options.sizeMode == SizeCompareMode::Ignore;
    if (!skipSize) {
        if (m_options.sizeMode == SizeCompareMode::Tolerance) {
            if (qAbs(node->left.size - node->right.size) > m_options.sizeToleranceBytes) {
                node->reason = DifferenceReason::SizeDifferent;
                return EntryStatus::Different;
            }
        } else if (node->left.size != node->right.size) {
            node->reason = DifferenceReason::SizeDifferent;
            return EntryStatus::Different;
        }
    }

    // 内容比较以内容为准：大小相同但时间戳不同、内容相同则视为相同。
    if (m_options.compareContents) {
        QString error;
        const bool same = filesEqual(node->left.path, node->right.path, m_options.contentMode,
                                     nullptr, &error);
        if (same)
            return EntryStatus::Same;
        node->reason = error.isEmpty() ? DifferenceReason::ContentDifferent
                                       : DifferenceReason::ContentUnreadable;
        return EntryStatus::Different;
    }

    if (m_options.compareTimestamps) {
        const qint64 delta = qAbs(node->left.modified.secsTo(node->right.modified));
        if (delta > m_options.timestampToleranceSeconds) {
            node->reason = DifferenceReason::TimestampDifferent;
            return EntryStatus::Different;
        }
    }

    return EntryStatus::Same;
}

EntryStatus FolderCompareEngine::evaluateTree(FolderNode *node)
{
    // 先算子项，目录的状态与原因都来自子项，保证自底向上的结果一致。
    for (auto &child : node->children)
        evaluateTree(child.get());
    return node->status = evaluateFile(node);
}

void FolderCompareEngine::finishCompare()
{
    m_scanning = false;
    m_pending.clear();
    if (!m_root)
        return;

    evaluateTree(m_root.get());
    accumulate(m_root.get());
}

void FolderCompareEngine::cancelScan()
{
    // 取消时保留已扫描部分，并按现有内容计算状态，保证结果仍然可用。
    m_cancelled = true;
    finishCompare();
}

void FolderCompareEngine::accumulate(const FolderNode *node)
{
    if (node->left.exists && !node->left.isDir) {
        ++m_leftFileCount;
        m_leftTotalSize += node->left.size;
    }
    if (node->right.exists && !node->right.isDir) {
        ++m_rightFileCount;
        m_rightTotalSize += node->right.size;
    }
    for (const auto &child : node->children)
        accumulate(child.get());
}

QString FolderCompareEngine::relativePathFor(const FolderNode *node)
{
    QStringList parts;
    const FolderNode *current = node;
    while (current && current->parent) {
        parts.prepend(current->name);
        current = current->parent;
    }
    return parts.join(QLatin1Char('/'));
}
