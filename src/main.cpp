#include "common.h"
#include "icons.h"
#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTimer>

namespace {

QString singleInstanceKey()
{
    return QStringLiteral("xmcompare-single-instance");
}

// 解析 --folder / --text 与紧随其后的两个路径，供正常启动与单实例转发共用。
void openFromArguments(MainWindow *window, const QStringList &arguments)
{
    if (!window)
        return;

    SessionType type = SessionType::Folder;
    bool explicitType = false;
    QStringList paths;
    for (const QString &argument : arguments) {
        if (argument == QLatin1String("--folder") || argument == QLatin1String("-f")) {
            type = SessionType::Folder;
            explicitType = true;
        } else if (argument == QLatin1String("--text") || argument == QLatin1String("-t")) {
            type = SessionType::Text;
            explicitType = true;
        } else if (argument.startsWith(QLatin1Char('-'))) {
            continue;
        } else {
            paths.append(QDir::fromNativeSeparators(argument));
        }
    }

    if (!explicitType && paths.size() >= 2) {
        // 未指定模式时按路径类型判断：两个文件用文本比较，其余按文件夹比较。
        if (QFileInfo(paths.at(0)).isFile() && QFileInfo(paths.at(1)).isFile())
            type = SessionType::Text;
    }

    if (paths.size() >= 2)
        window->openSession(type, paths.at(0), paths.at(1));
    else if (paths.size() == 1)
        window->openSession(type, paths.at(0), QString());
    if (!paths.isEmpty()) {
        qInfo() << QStringLiteral("已打开会话：")
                << (type == SessionType::Text ? QStringLiteral("文本比较")
                                              : QStringLiteral("文件夹比较"))
                << paths;
    }
}

bool forwardToRunningInstance(const QStringList &arguments)
{
    QLocalSocket socket;
    socket.connectToServer(singleInstanceKey());
    if (!socket.waitForConnected(400)) {
        qWarning() << QStringLiteral("连接已运行实例失败：") << socket.errorString()
                   << socket.fullServerName();
        return false;
    }

    const QByteArray payload = arguments.join(QLatin1Char('\n')).toUtf8();
    socket.write(payload);
    socket.flush();
    if (!socket.waitForBytesWritten(800)) {
        // 对端可能已读完并关闭，只要写缓冲清空即视为送达，再等待 ACK 确认。
        if (socket.bytesToWrite() > 0) {
            qWarning() << QStringLiteral("向已运行实例发送参数失败：") << socket.errorString();
            return false;
        }
    }
    if (socket.bytesAvailable() == 0)
        socket.waitForReadyRead(1500);
    const bool acknowledged = socket.readAll().contains("OK");
    if (!acknowledged)
        qWarning() << QStringLiteral("已运行实例未确认接收参数：") << socket.errorString();
    socket.disconnectFromServer();
    return acknowledged;
}

} // namespace

int main(int argc, char *argv[])
{
    // Qt 5 的 High DPI 缩放需要显式开启，且必须在创建 QApplication 之前设置；
    // Qt 6 默认开启，对应的属性已废弃，不再设置。
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling, true);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps, true);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif

    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("XmCompare"));
    QApplication::setOrganizationDomain(QStringLiteral("xmcompare.local"));
    QApplication::setApplicationName(QStringLiteral("XmCompare"));
    QApplication::setApplicationDisplayName(QStringLiteral("XmCompare"));
    QApplication::setApplicationVersion(QStringLiteral("1.0.0"));

    installFileLogger();

    QIcon applicationIcon(QStringLiteral(":/icons/app.ico"));
    if (applicationIcon.isNull())
        applicationIcon = makeIcon(IconKind::App);
    QApplication::setWindowIcon(applicationIcon);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("XmCompare 文件比较工具（文件夹比较 / 文本比较）\n"
                       "示例：xmcompare --folder D:\\A D:\\B\n"
                       "      xmcompare --text  a.txt b.txt"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption folderOption(
        QStringList{QStringLiteral("f"), QStringLiteral("folder")},
        QStringLiteral("打开文件夹比较：--folder <左侧目录> <右侧目录>"));
    const QCommandLineOption textOption(
        QStringList{QStringLiteral("t"), QStringLiteral("text")},
        QStringLiteral("打开文本比较：--text <左侧文件> <右侧文件>"));
    parser.addOption(folderOption);
    parser.addOption(textOption);
    parser.process(app);

    if (parser.isSet(folderOption) && parser.isSet(textOption)) {
        QMessageBox::warning(nullptr, QStringLiteral("参数错误"),
                             QStringLiteral("--folder 与 --text 不能同时使用。"));
        return 2;
    }

    const QStringList requestedArguments = QCoreApplication::arguments().mid(1);
    const bool openRequested =
        parser.isSet(folderOption) || parser.isSet(textOption)
        || !parser.positionalArguments().isEmpty();

    // 单实例：已有实例时把参数转发过去并退出，避免出现两个主窗口争用会话文件。
    const QString lockPath = QDir::temp().filePath(QStringLiteral("xmcompare.lock"));
    QLockFile lockFile(lockPath);
    // 30 秒后视为过期；配合下面的强制清理，崩溃后残留下来的锁不会永久阻塞启动。
    lockFile.setStaleLockTime(30000);
    if (!lockFile.tryLock(150)) {
        qInfo() << QStringLiteral("已有实例运行，尝试转发命令行参数");
        if (forwardToRunningInstance(requestedArguments)) {
            qInfo() << QStringLiteral("参数已转发给已运行实例");
            return 0;
        }
        qWarning() << QStringLiteral("转发失败，尝试清理过期锁");
        if (!lockFile.removeStaleLockFile()) {
            // 锁的持有者已无法连接（通常是上次进程被强制结束），直接移除后重试。
            QFile::remove(lockPath);
        }
        if (!lockFile.tryLock(150)) {
            QMessageBox::warning(
                nullptr, QStringLiteral("XmCompare"),
                QStringLiteral("已有实例正在运行，但无法连接。请先关闭它再重试。"));
            return 0;
        }
    }

    applyAppStyle(app);

    MainWindow window;
    window.setWindowIcon(applicationIcon);
    window.show();

    QLocalServer server;
    QLocalServer::removeServer(singleInstanceKey());
    if (server.listen(singleInstanceKey())) {
        qInfo() << QStringLiteral("单实例监听已启动");
        QObject::connect(&server, &QLocalServer::newConnection, &window, [&server, &window]() {
            while (QLocalSocket *socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QLocalSocket::disconnected, socket,
                                 &QLocalSocket::deleteLater);
                if (!socket->waitForReadyRead(500))
                    continue;
                const QString payload = QString::fromUtf8(socket->readAll());
                window.raise();
                window.activateWindow();
                openFromArguments(&window, payload.split(QLatin1Char('\n'),
                                                          Qt::SkipEmptyParts));
                socket->write("OK");
                socket->flush();
                socket->disconnectFromServer();
            }
        });
    } else {
        qWarning() << QStringLiteral("单实例监听启动失败：") << server.errorString();
    }

    if (openRequested) {
        const QStringList arguments = requestedArguments;
        QTimer::singleShot(0, &window, [&window, arguments]() {
            openFromArguments(&window, arguments);
        });
    }

    const int result = app.exec();
    lockFile.unlock();
    return result;
}
