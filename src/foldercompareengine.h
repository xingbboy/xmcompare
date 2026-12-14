#pragma once

#include "common.h"

#include <QDateTime>
#include <QString>
#include <QVector>

#include <memory>
#include <vector>

struct FolderCompareOptions {
    bool compareTimestamps = true;
    int timestampToleranceSeconds = 2;
    bool includeHidden = true;
    bool compareContents = false;
    int maxNodes = 20000;
};

struct FolderEntry {
    QString name;
    QString path;
    bool exists = false;
    bool isDir = false;
    bool isSymLink = false;
    qint64 size = 0;
    QDateTime modified;
};

struct FolderNode {
    QString name;
    FolderEntry left;
    FolderEntry right;
    EntryStatus status = EntryStatus::Same;
    int depth = 0;
    FolderNode *parent = nullptr;
    std::vector<std::unique_ptr<FolderNode>> children;
};

class FolderCompareEngine {
public:
    FolderCompareEngine();

    void setOptions(const FolderCompareOptions &options);
    FolderCompareOptions options() const;

    bool compare(const QString &leftDir, const QString &rightDir, QString *errorMessage = nullptr);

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

private:
    void scanDirectory(FolderNode *parent, const FolderEntry &left, const FolderEntry &right);
    void appendChildren(FolderNode *parent, const FolderEntry &left, const FolderEntry &right);
    EntryStatus evaluateNode(FolderNode *node);
    void accumulate(const FolderNode *node);

    FolderCompareOptions m_options;
    std::unique_ptr<FolderNode> m_root;
    int m_leftFileCount = 0;
    int m_rightFileCount = 0;
    qint64 m_leftTotalSize = 0;
    qint64 m_rightTotalSize = 0;
    int m_nodeCount = 0;
    bool m_truncated = false;
    QString m_leftError;
    QString m_rightError;
};
