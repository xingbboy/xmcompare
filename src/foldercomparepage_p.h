#pragma once

#include "foldercompareengine.h"

#include <QString>

// 文件夹页内部共用定义：模型角色与「比较内容」文案口径。
// 角色只在本页的模型/视图里使用，集中在这里避免各编译单元各写一份。

constexpr int kNodeRole = Qt::UserRole + 1;
constexpr int kStatusColorRole = Qt::UserRole + 2;
constexpr int kExistsRole = Qt::UserRole + 3;
constexpr int kIsDirRole = Qt::UserRole + 4;
constexpr int kPathRole = Qt::UserRole + 5;

inline QString contentModeDisplayName(bool compareContents, ContentCompareMode mode)
{
    if (!compareContents)
        return QStringLiteral("快速比较（大小 + 时间戳）");
    switch (mode) {
    case ContentCompareMode::Binary:
        return QStringLiteral("二进制比较");
    case ContentCompareMode::Rules:
        return QStringLiteral("基于规则的比较");
    case ContentCompareMode::Crc:
    default:
        return QStringLiteral("CRC 比较");
    }
}
