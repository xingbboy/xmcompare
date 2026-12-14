#pragma once

#include "common.h"

#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QVector>

struct SessionInfo {
    QString id;
    SessionType type = SessionType::Folder;
    QString leftPath;
    QString rightPath;
    QDateTime lastOpened;
    QJsonObject options;
    QJsonObject viewState;
    bool favorite = false;
};

class SessionStore {
public:
    void load();

    bool save(const SessionInfo &info);
    bool update(const SessionInfo &info);
    bool remove(const QString &id);
    bool setFavorite(const QString &id, bool favorite);

    QVector<SessionInfo> sessions() const;
    SessionInfo touch(SessionType type, const QString &leftPath, const QString &rightPath);
    const SessionInfo *find(const QString &id) const;

    static QString sessionsDirectory();
    static QString displayTitle(const SessionInfo &session);
    static QString groupLabel(const QDateTime &dateTime);
    static QString sessionKey(SessionType type, const QString &left, const QString &right);

private:
    bool writeFile(const SessionInfo &info) const;
    static SessionInfo fromJson(const QJsonObject &object);
    static QJsonObject toJson(const SessionInfo &info);

    QVector<SessionInfo> m_sessions;
};
