#pragma once

#include <QColor>
#include <QDateTime>
#include <QString>

class QApplication;
class QWidget;

enum class SessionType {
    Folder,
    Text
};

enum class EntryStatus {
    Same,
    Different,
    LeftOnly,
    RightOnly
};

QString sessionTypeName(SessionType type);
QString entryStatusName(EntryStatus status);
QColor entryStatusColor(EntryStatus status);
QColor entryStatusTextColor(EntryStatus status);

QString formatBytesShort(qint64 bytes);
QString formatBytesExact(qint64 bytes);
QString formatDateTime(const QDateTime &dateTime);
QString fileTypeName(const QString &fileName);
QString displayEncodingName(const QString &encoderName);

void applyAppStyle(QApplication &app);

// 文件日志：写入用户数据目录，按 1 MB 滚动并只保留最新两个文件。
void installFileLogger();
QString logFilePath();

// 统一错误提示：写入日志并弹出错误对话框。
void showErrorDialog(QWidget *parent, const QString &title, const QString &message);
