#include "sessionstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <string>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {

constexpr int kMaxSessions = 60;

#ifdef Q_OS_WIN
// 用宽字符 API 读取 APPDATA，避免用户名含非 ANSI 字符时 qgetenv 走本地 8 位编码而丢字符。
QString windowsAppDataDirectory()
{
    const DWORD needed = GetEnvironmentVariableW(L"APPDATA", nullptr, 0);
    if (needed > 1) {
        std::wstring buffer(static_cast<size_t>(needed), L'\0');
        const DWORD written = GetEnvironmentVariableW(L"APPDATA", &buffer[0], needed);
        if (written > 0 && written < needed)
            return QString::fromWCharArray(buffer.c_str(), static_cast<int>(written));
    }
    return QString();
}
#endif

QString typeKey(SessionType type)
{
    return type == SessionType::Text ? QStringLiteral("text") : QStringLiteral("folder");
}

SessionType typeFromKey(const QString &key)
{
    return key == QLatin1String("text") ? SessionType::Text : SessionType::Folder;
}

bool isValidId(const QString &id)
{
    if (id.isEmpty() || id.contains(QLatin1Char('/')) || id.contains(QLatin1Char('\\'))
        || id.contains(QLatin1String("..")))
        return false;
    return true;
}

QString fileNameForId(const QString &id)
{
    return id + QStringLiteral(".json");
}

} // namespace

QString SessionStore::sessionsDirectory()
{
    // 便于单元测试与便携运行把会话目录重定向到临时位置。
    const QString override = qEnvironmentVariable("XMCOMPARE_SESSION_DIR");
    if (!override.isEmpty())
        return override;

#ifdef Q_OS_WIN
    QString base = windowsAppDataDirectory();
    if (base.isEmpty())
        base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    else
        base += QStringLiteral("/XmCompare");
#else
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.xmcompare");
#endif
    return base + QStringLiteral("/sessions");
}

void SessionStore::load()
{
    m_sessions.clear();

    QDir dir(sessionsDirectory());
    dir.mkpath(QStringLiteral("."));

    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::NoSort);
    for (const QFileInfo &file : files) {
        QFile input(file.absoluteFilePath());
        if (!input.open(QIODevice::ReadOnly))
            continue;
        const QByteArray payload = input.readAll();
        input.close();

        QJsonParseError error {};
        const QJsonDocument document = QJsonDocument::fromJson(payload, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            continue;

        SessionInfo info = fromJson(document.object());
        if (info.id.isEmpty())
            info.id = file.completeBaseName();
        if (!isValidId(info.id))
            continue;
        if (!info.lastOpened.isValid())
            info.lastOpened = file.lastModified();
        if (info.leftPath.isEmpty() && info.rightPath.isEmpty())
            continue;
        m_sessions.append(info);
    }

    std::sort(m_sessions.begin(), m_sessions.end(), [](const SessionInfo &a, const SessionInfo &b) {
        if (a.lastOpened == b.lastOpened)
            return a.id < b.id;
        return a.lastOpened > b.lastOpened;
    });
}

bool SessionStore::writeFile(const SessionInfo &info) const
{
    if (!isValidId(info.id))
        return false;

    QDir dir(sessionsDirectory());
    if (!dir.mkpath(QStringLiteral(".")))
        return false;

    QSaveFile file(dir.filePath(fileNameForId(info.id)));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;

    const QByteArray payload = QJsonDocument(toJson(info)).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

bool SessionStore::save(const SessionInfo &info)
{
    if (!writeFile(info))
        return false;

    for (SessionInfo &existing : m_sessions) {
        if (existing.id == info.id) {
            existing = info;
            return true;
        }
    }
    m_sessions.prepend(info);
    return true;
}

bool SessionStore::update(const SessionInfo &info)
{
    for (SessionInfo &existing : m_sessions) {
        if (existing.id == info.id) {
            existing = info;
            return writeFile(info);
        }
    }
    return false;
}

QVector<SessionInfo> SessionStore::sessions() const
{
    return m_sessions;
}

SessionInfo SessionStore::touch(SessionType type, const QString &leftPath, const QString &rightPath)
{
    const QString key = sessionKey(type, leftPath, rightPath);
    for (int i = 0; i < m_sessions.size(); ++i) {
        SessionInfo &info = m_sessions[i];
        if (sessionKey(info.type, info.leftPath, info.rightPath) != key)
            continue;

        info.lastOpened = QDateTime::currentDateTime();
        info.leftPath = leftPath;
        info.rightPath = rightPath;
        const SessionInfo copy = info;
        if (i != 0) {
            m_sessions.removeAt(i);
            m_sessions.prepend(copy);
        }
        return copy;
    }

    SessionInfo info;
    info.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    info.type = type;
    info.leftPath = leftPath;
    info.rightPath = rightPath;
    info.lastOpened = QDateTime::currentDateTime();
    m_sessions.prepend(info);

    while (m_sessions.size() > kMaxSessions) {
        // 收藏（固定）的会话不参与淘汰。
        int dropIndex = -1;
        for (int i = m_sessions.size() - 1; i >= 0; --i) {
            if (!m_sessions.at(i).favorite) {
                dropIndex = i;
                break;
            }
        }
        if (dropIndex < 0)
            break;
        const SessionInfo dropped = m_sessions.takeAt(dropIndex);
        QFile::remove(QDir(sessionsDirectory()).filePath(fileNameForId(dropped.id)));
    }

    return info;
}

bool SessionStore::remove(const QString &id)
{
    for (int i = 0; i < m_sessions.size(); ++i) {
        if (m_sessions.at(i).id != id)
            continue;
        m_sessions.removeAt(i);
        QFile::remove(QDir(sessionsDirectory()).filePath(fileNameForId(id)));
        return true;
    }
    return false;
}

bool SessionStore::setFavorite(const QString &id, bool favorite)
{
    for (SessionInfo &info : m_sessions) {
        if (info.id != id)
            continue;
        info.favorite = favorite;
        return writeFile(info);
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

SessionInfo SessionStore::fromJson(const QJsonObject &object)
{
    SessionInfo info;
    info.id = object.value(QStringLiteral("id")).toString();
    info.type = typeFromKey(object.value(QStringLiteral("type")).toString());
    info.leftPath = object.value(QStringLiteral("left")).toString();
    info.rightPath = object.value(QStringLiteral("right")).toString();
    info.lastOpened = QDateTime::fromString(object.value(QStringLiteral("lastOpened")).toString(),
                                           Qt::ISODateWithMs);
    info.options = object.value(QStringLiteral("options")).toObject();
    info.viewState = object.value(QStringLiteral("viewState")).toObject();
    info.favorite = object.value(QStringLiteral("favorite")).toBool(false);
    return info;
}

QJsonObject SessionStore::toJson(const SessionInfo &info)
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), info.id);
    object.insert(QStringLiteral("type"), typeKey(info.type));
    object.insert(QStringLiteral("left"), info.leftPath);
    object.insert(QStringLiteral("right"), info.rightPath);
    object.insert(QStringLiteral("lastOpened"),
                  info.lastOpened.toString(Qt::ISODateWithMs));
    object.insert(QStringLiteral("options"), info.options);
    object.insert(QStringLiteral("viewState"), info.viewState);
    object.insert(QStringLiteral("favorite"), info.favorite);
    return object;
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
        return QStringLiteral("超过 6 天以前");

    const QDate today = QDate::currentDate();
    const qint64 days = dateTime.date().daysTo(today);
    if (days <= 0)
        return QStringLiteral("今天");
    if (days == 1)
        return QStringLiteral("昨天");
    if (days == 2)
        return QStringLiteral("2 天前");
    if (days == 3)
        return QStringLiteral("3 天前");
    if (days <= 6)
        return QStringLiteral("4-6 天前");
    return QStringLiteral("超过 6 天以前");
}

QString SessionStore::sessionKey(SessionType type, const QString &left, const QString &right)
{
    const QString leftKey = QDir::cleanPath(QFileInfo(left).absoluteFilePath());
    const QString rightKey = QDir::cleanPath(QFileInfo(right).absoluteFilePath());
    return QStringLiteral("%1|%2|%3").arg(typeKey(type), leftKey, rightKey);
}
