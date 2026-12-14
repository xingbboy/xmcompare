#include "foldercompareengine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSet>

#include <algorithm>

namespace {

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

bool FolderCompareEngine::compare(const QString &leftDir, const QString &rightDir, QString *errorMessage)
{
    m_root = std::make_unique<FolderNode>();
    m_root->name = QStringLiteral("root");
    m_leftFileCount = 0;
    m_rightFileCount = 0;
    m_leftTotalSize = 0;
    m_rightTotalSize = 0;
    m_nodeCount = 0;
    m_truncated = false;
    m_leftError.clear();
    m_rightError.clear();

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

    if (leftValid && rightValid && left.exists && right.exists) {
        scanDirectory(m_root.get(), left, right);
    } else if (leftValid && left.exists) {
        scanDirectory(m_root.get(), left, FolderEntry());
    } else if (rightValid && right.exists) {
        scanDirectory(m_root.get(), FolderEntry(), right);
    }

    m_root->status = m_root->children.empty() ? EntryStatus::Same : evaluateNode(m_root.get());
    accumulate(m_root.get());

    if (m_truncated && errorMessage) {
        *errorMessage = QStringLiteral("目录项过多，仅加载前 %1 个条目。").arg(m_options.maxNodes);
    }
    return true;
}

void FolderCompareEngine::scanDirectory(FolderNode *parent, const FolderEntry &left, const FolderEntry &right)
{
    if (m_truncated)
        return;
    if (parent->depth > 64) {
        m_truncated = true;
        return;
    }

    QMap<QString, QFileInfo> leftEntries;
    QMap<QString, QFileInfo> rightEntries;

    auto listDirectory = [this](const FolderEntry &entry, QMap<QString, QFileInfo> *entries, QString *error) {
        if (!entry.exists || !entry.isDir || entry.isSymLink)
            return;
        QDir dir(entry.path);
        QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot;
        if (m_options.includeHidden)
            filters |= QDir::Hidden;
        dir.setFilter(filters);
        dir.setSorting(QDir::NoSort);

        const QFileInfoList infos = dir.entryInfoList();
        for (const QFileInfo &info : infos) {
            QString key = entryKey(info.fileName());
            if (entries->contains(key))
                key += QLatin1Char('\x1f') + info.fileName();
            entries->insert(key, info);
        }
        if (!dir.exists() && error)
            *error = QStringLiteral("无法读取文件夹：%1").arg(QDir::toNativeSeparators(entry.path));
    };

    listDirectory(left, &leftEntries, &m_leftError);
    listDirectory(right, &rightEntries, &m_rightError);

    QSet<QString> keys;
    for (auto it = leftEntries.constBegin(); it != leftEntries.constEnd(); ++it)
        keys.insert(it.key());
    for (auto it = rightEntries.constBegin(); it != rightEntries.constEnd(); ++it)
        keys.insert(it.key());

    QStringList sortedKeys;
    sortedKeys.reserve(keys.size());
    for (const QString &key : keys)
        sortedKeys.append(key);
    std::sort(sortedKeys.begin(), sortedKeys.end(), [&](const QString &a, const QString &b) {
        const QFileInfo leftA = leftEntries.value(a);
        const QFileInfo rightA = rightEntries.value(a);
        const QFileInfo leftB = leftEntries.value(b);
        const QFileInfo rightB = rightEntries.value(b);
        const bool dirA = (leftA.exists() && leftA.isDir()) || (!leftA.exists() && rightA.isDir());
        const bool dirB = (leftB.exists() && leftB.isDir()) || (!leftB.exists() && rightB.isDir());
        if (dirA != dirB)
            return dirA;
        const QString nameA = leftA.exists() ? leftA.fileName() : rightA.fileName();
        const QString nameB = leftB.exists() ? leftB.fileName() : rightB.fileName();
        const int folded = QString::compare(nameA, nameB, Qt::CaseInsensitive);
        if (folded != 0)
            return folded < 0;
        return nameA < nameB;
    });

    for (const QString &key : sortedKeys) {
        if (m_nodeCount >= m_options.maxNodes) {
            m_truncated = true;
            return;
        }

        const QFileInfo leftInfo = leftEntries.value(key);
        const QFileInfo rightInfo = rightEntries.value(key);

        auto node = std::make_unique<FolderNode>();
        node->parent = parent;
        node->depth = parent->depth + 1;
        node->left = makeEntry(leftInfo);
        node->right = makeEntry(rightInfo);
        node->name = node->left.exists ? node->left.name : node->right.name;
        if (node->left.exists)
            node->left.name = node->name;
        if (node->right.exists)
            node->right.name = node->name;

        FolderNode *raw = node.get();
        parent->children.push_back(std::move(node));
        ++m_nodeCount;

        const bool leftDir = raw->left.exists && raw->left.isDir && !raw->left.isSymLink;
        const bool rightDir = raw->right.exists && raw->right.isDir && !raw->right.isSymLink;
        const bool typeMismatch = raw->left.exists && raw->right.exists
            && (raw->left.isDir != raw->right.isDir);

        if (!typeMismatch && (leftDir || rightDir) && !(raw->left.exists && !raw->left.isDir)
            && !(raw->right.exists && !raw->right.isDir)) {
            scanDirectory(raw, raw->left, raw->right);
        }

        raw->status = evaluateNode(raw);
    }
}

EntryStatus FolderCompareEngine::evaluateNode(FolderNode *node)
{
    if (!node->left.exists)
        return node->right.exists ? EntryStatus::RightOnly : EntryStatus::Same;
    if (!node->right.exists)
        return EntryStatus::LeftOnly;

    if (node->left.isDir != node->right.isDir)
        return EntryStatus::Different;

    if (node->left.isDir) {
        for (const auto &child : node->children) {
            if (child->status != EntryStatus::Same)
                return EntryStatus::Different;
        }
        return EntryStatus::Same;
    }

    if (node->left.size != node->right.size)
        return EntryStatus::Different;

    // 逐字节比较模式以内容为准：大小相同但时间戳不同、内容相同则视为相同。
    if (m_options.compareContents) {
        return sameFileContent(node->left.path, node->right.path) ? EntryStatus::Same
                                                                  : EntryStatus::Different;
    }

    if (m_options.compareTimestamps) {
        const qint64 delta = qAbs(node->left.modified.secsTo(node->right.modified));
        if (delta > m_options.timestampToleranceSeconds)
            return EntryStatus::Different;
    }

    return EntryStatus::Same;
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
