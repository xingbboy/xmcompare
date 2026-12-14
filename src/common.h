#pragma once

#include <QColor>
#include <QDateTime>
#include <QString>

class QApplication;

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
