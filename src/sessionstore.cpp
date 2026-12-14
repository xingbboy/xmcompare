#include "sessionstore.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QUuid>

#include <algorithm>

void SessionStore::load()
{
    m_sessions.clear();

    QSettings settings;
    settings.beginGroup(QStringLiteral("sessions"));
    const int count = settings.beginReadArray(QStringLiteral("items"));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        SessionInfo info;
        info.id = settings.value(QStringLiteral("id")).toString();
        info.type = settings.value(QStringLiteral("type")).toString() == QLatin1String("text")
            ? SessionType::Text
            : SessionType::Folder;
        info.leftPath = settings.value(QStringLiteral("left")).toString();
        info.rightPath = settings.value(QStringLiteral("right")).toString();
        info.lastOpened = settings.value(QStringLiteral("lastOpened")).toDateTime();
        if (info.id.isEmpty())
            info.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!info.lastOpened.isValid())
            info.lastOpened = QDateTime::currentDateTime();
        if (!info.leftPath.isEmpty() || !info.rightPath.isEmpty())
            m_sessions.append(info);
    }
    settings.endArray();
    settings.endGroup();

    std::sort(m_sessions.begin(), m_sessions.end(), [](const SessionInfo &a, const SessionInfo &b) {
        if (a.lastOpened == b.lastOpened)
            return a.id < b.id;
        return a.lastOpened > b.lastOpened;
    });
}

void SessionStore::save() const
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("sessions"));
    settings.beginWriteArray(QStringLiteral("items"), m_sessions.size());
    for (int i = 0; i < m_sessions.size(); ++i) {
        settings.setArrayIndex(i);
        const SessionInfo &info = m_sessions.at(i);
        settings.setValue(QStringLiteral("id"), info.id);
        settings.setValue(QStringLiteral("type"),
                          info.type == SessionType::Text ? QStringLiteral("text") : QStringLiteral("folder"));
        settings.setValue(QStringLiteral("left"), info.leftPath);
        settings.setValue(QStringLiteral("right"), info.rightPath);
        settings.setValue(QStringLiteral("lastOpened"), info.lastOpened);
    }
    settings.endArray();
    settings.endGroup();
    settings.sync();
}

QVector<SessionInfo> SessionStore::sessions() const
{
    return m_sessions;
}

SessionInfo SessionStore::touch(SessionType type, const QString &leftPath, const QString &rightPath)
{
    const QString key = sessionKey(type, leftPath, rightPath);
    for (SessionInfo &info : m_sessions) {
        if (sessionKey(info.type, info.leftPath, info.rightPath) == key) {
            info.lastOpened = QDateTime::currentDateTime();
            info.leftPath = leftPath;
            info.rightPath = rightPath;
            std::sort(m_sessions.begin(), m_sessions.end(), [](const SessionInfo &a, const SessionInfo &b) {
                return a.lastOpened > b.lastOpened;
            });
            return info;
        }
    }

    SessionInfo info;
    info.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    info.type = type;
    info.leftPath = leftPath;
    info.rightPath = rightPath;
    info.lastOpened = QDateTime::currentDateTime();
    m_sessions.prepend(info);

    while (m_sessions.size() > 60)
        m_sessions.removeLast();

    return info;
}

bool SessionStore::remove(const QString &id)
{
    for (int i = 0; i < m_sessions.size(); ++i) {
        if (m_sessions.at(i).id == id) {
            m_sessions.removeAt(i);
            return true;
        }
    }
    return false;
}

const SessionInfo *SessionStore::find(const QString &id) const
{
    for (const SessionInfo &info : m_sessions) {
        if (info.id == id)
            return &info;
    }
    return nullptr;
}

QString SessionStore::displayTitle(const SessionInfo &session)
{
    const QString leftName = QFileInfo(session.leftPath).fileName();
    const QString rightName = QFileInfo(session.rightPath).fileName();

    QString left = leftName;
    QString right = rightName;
    if (left.isEmpty())
        left = session.leftPath;
    if (right.isEmpty())
        right = session.rightPath;

    if (left.isEmpty() && right.isEmpty())
        return sessionTypeName(session.type);
    if (left.isEmpty())
        return right;
    if (right.isEmpty())
        return left;
    if (left.compare(right, Qt::CaseInsensitive) == 0)
        return left;
    return QStringLiteral("%1 <-> %2").arg(left, right);
}

QString SessionStore::groupLabel(const QDateTime &dateTime)
{
    if (!dateTime.isValid())
        return QStringLiteral("更早");

    const QDate today = QDate::currentDate();
    const QDate date = dateTime.date();
    if (date == today)
        return QStringLiteral("今天");
    if (date == today.addDays(-1))
        return QStringLiteral("昨天");
    if (date >= today.addDays(-7))
        return QStringLiteral("本周");
    if (date.year() == today.year())
        return QStringLiteral("本月");
    return QStringLiteral("更早");
}

QString SessionStore::sessionKey(SessionType type, const QString &left, const QString &right)
{
    const QString leftKey = QDir::cleanPath(QFileInfo(left).absoluteFilePath());
    const QString rightKey = QDir::cleanPath(QFileInfo(right).absoluteFilePath());
    return QStringLiteral("%1|%2|%3")
        .arg(type == SessionType::Text ? QStringLiteral("text") : QStringLiteral("folder"),
             leftKey, rightKey);
}
