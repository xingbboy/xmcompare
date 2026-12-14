#pragma once

#include "common.h"

#include <QDateTime>
#include <QString>
#include <QVector>

struct SessionInfo {
    QString id;
    SessionType type = SessionType::Folder;
    QString leftPath;
    QString rightPath;
    QDateTime lastOpened;
};

class SessionStore {
public:
    void load();
    void save() const;

    QVector<SessionInfo> sessions() const;
    SessionInfo touch(SessionType type, const QString &leftPath, const QString &rightPath);
    bool remove(const QString &id);
    const SessionInfo *find(const QString &id) const;

    static QString displayTitle(const SessionInfo &session);
    static QString groupLabel(const QDateTime &dateTime);
    static QString sessionKey(SessionType type, const QString &left, const QString &right);

private:
    QVector<SessionInfo> m_sessions;
};
