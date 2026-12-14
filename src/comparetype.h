#pragma once

#include <QString>

// 本版本只提供两类比较会话
enum class CompareType {
    FolderCompare,
    TextCompare
};

inline QString compareTypeTitle(CompareType type)
{
    switch (type) {
    case CompareType::FolderCompare:
        return QStringLiteral("文件夹比较");
    case CompareType::TextCompare:
        return QStringLiteral("文本比较");
    }
    return QString();
}

inline QString compareTypeShortcut(CompareType type)
{
    switch (type) {
    case CompareType::FolderCompare:
        return QStringLiteral("F");
    case CompareType::TextCompare:
        return QStringLiteral("T");
    }
    return QString();
}

inline QString compareTypeDescription(CompareType type)
{
    switch (type) {
    case CompareType::FolderCompare:
        return QStringLiteral("比较两个文件夹的目录结构与文件差异");
    case CompareType::TextCompare:
        return QStringLiteral("比较两个文本文件的行级与字符级差异");
    }
    return QString();
}
