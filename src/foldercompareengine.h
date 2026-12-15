#pragma once

#include "common.h"

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <vector>

// 大小比较方式：精确比较 / 忽略大小 / 允许差值。
enum class SizeCompareMode {
    Compare,
    Ignore,
    Tolerance
};

// 文件内容比较方式：CRC 校验 / 逐字节二进制 / 按解码后的文本比较。
enum class ContentCompareMode {
    Crc,
    Binary,
    Rules
};

// 内容比较方式的持久化键，会话与默认设置共用同一套取值。
QString contentCompareModeKey(ContentCompareMode mode);
ContentCompareMode contentCompareModeFromKey(const QString &key,
                                             ContentCompareMode fallback = ContentCompareMode::Crc);

// 判为不同的首个决定性原因：按「类型 → 大小 → 内容 → 时间」的顺序取第一个成立的项，
// 保证同样的输入得到同样的原因；界面提示、汇总统计与导出都使用这个口径。
enum class DifferenceReason {
    None,
    LeftOnly,
    RightOnly,
    TypeMismatch,
    SizeDifferent,
    TimestampDifferent,
    ContentDifferent,
    ContentUnreadable,
    ChildDifferent
};

QString differenceReasonName(DifferenceReason reason);

struct FolderCompareOptions {
    bool compareTimestamps = true;
    int timestampToleranceSeconds = 2;
    bool includeHidden = false;
    bool includeSystem = false;
    bool compareContents = false;
    ContentCompareMode contentMode = ContentCompareMode::Crc;
    SizeCompareMode sizeMode = SizeCompareMode::Compare;
    int sizeToleranceBytes = 0;
    bool recursive = true;
    int maxDepth = 0; // 0 表示不限深度
    QStringList includePatterns; // 文件名过滤（支持通配符），空表示不过滤
    QStringList excludePatterns; // 排除规则，命中即隐藏
    QStringList fileTypes;       // 扩展名过滤，空表示全部
    int maxNodes = 20000;
};

struct FolderEntry {
    QString name;
    QString path;
    bool exists = false;
    bool isDir = false;
    bool isSymLink = false;
    bool cloudPlaceholder = false;
    qint64 size = 0;
    QDateTime modified;
    QString error;
};

struct FolderNode {
    QString name;
    FolderEntry left;
    FolderEntry right;
    EntryStatus status = EntryStatus::Same;
    DifferenceReason reason = DifferenceReason::None;
    int depth = 0;
    FolderNode *parent = nullptr;
    std::vector<std::unique_ptr<FolderNode>> children;
};

struct FolderScanIssue {
    QString relativePath;
    QString side;
    QString message;
};

class FolderCompareEngine {
public:
    FolderCompareEngine();

    void setOptions(const FolderCompareOptions &options);
    FolderCompareOptions options() const;

    // 一次性完成比较，供单元测试与简单场景使用。
    bool compare(const QString &leftDir, const QString &rightDir, QString *errorMessage = nullptr);

    // 增量比较：beginCompare 之后反复调用 stepScan，最后 finishCompare。
    bool beginCompare(const QString &leftDir, const QString &rightDir,
                      QString *errorMessage = nullptr);
    bool stepScan(int maxDirectories = 4);
    void finishCompare();
    void cancelScan();

    bool scanning() const { return m_scanning; }
    bool cancelled() const { return m_cancelled; }
    int scannedDirectories() const { return m_scannedDirectories; }
    int pendingDirectories() const { return m_pending.size(); }

    // 强制完整重扫（清空目录摘要缓存）。
    void clearCache();
    int cacheHits() const { return m_cacheHits; }
    int cacheMisses() const { return m_cacheMisses; }

    const FolderNode *root() const { return m_root.get(); }
    const FolderNode *rootNode() const { return m_root.get(); }

    int leftFileCount() const { return m_leftFileCount; }
    int rightFileCount() const { return m_rightFileCount; }
    qint64 leftTotalSize() const { return m_leftTotalSize; }
    qint64 rightTotalSize() const { return m_rightTotalSize; }

    QString leftError() const { return m_leftError; }
    QString rightError() const { return m_rightError; }
    bool truncated() const { return m_truncated; }
    int nodeCount() const { return m_nodeCount; }
    QVector<FolderScanIssue> issues() const { return m_issues; }

    static bool isCloudPlaceholderFile(const QString &path);
    // 按指定方式判断两个文件内容是否相同；differAt 返回第一个不同字节的偏移（仅二进制比较有效，-1 表示未知）。
    static bool filesEqual(const QString &leftPath, const QString &rightPath,
                           ContentCompareMode mode, qint64 *differAt = nullptr,
                           QString *error = nullptr);
    static bool nameMatchesAnyPattern(const QString &name, const QStringList &patterns);
    static bool typeMatchesFilter(const QString &name, const QStringList &extensions);
    static QString normalizedPattern(const QString &pattern);

private:
    struct PendingDirectory {
        FolderNode *node = nullptr;
    };

    struct CachedListing {
        qint64 modifiedMs = 0;
        QVector<QString> names;
    };

    void resetScanState();
    bool resolveRoot(const QString &leftDir, const QString &rightDir, QString *errorMessage);
    void scanOneDirectory(FolderNode *node);
    bool listDirectory(const FolderEntry &entry, const QString &relativePath, const QString &side,
                       QVector<FolderEntry> *entries);
    void enqueueDirectory(FolderNode *node);
    EntryStatus evaluateFile(FolderNode *node) const;
    EntryStatus evaluateTree(FolderNode *node);
    void accumulate(const FolderNode *node);
    void markEntryIssues(FolderNode *node);
    void addIssue(const QString &relativePath, const QString &side, const QString &message);
    static QString relativePathFor(const FolderNode *node);

    FolderCompareOptions m_options;
    std::unique_ptr<FolderNode> m_root;
    QVector<PendingDirectory> m_pending;
    QHash<QString, CachedListing> m_cache;
    QVector<FolderScanIssue> m_issues;

    int m_leftFileCount = 0;
    int m_rightFileCount = 0;
    qint64 m_leftTotalSize = 0;
    qint64 m_rightTotalSize = 0;
    int m_nodeCount = 0;
    int m_scannedDirectories = 0;
    int m_cacheHits = 0;
    int m_cacheMisses = 0;
    bool m_truncated = false;
    bool m_scanning = false;
    bool m_cancelled = false;
    QString m_leftError;
    QString m_rightError;
};
