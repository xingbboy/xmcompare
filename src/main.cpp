#include "common.h"
#include "icons.h"
#include "mainwindow.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTimer>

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
    QApplication::setWindowIcon(makeIcon(IconKind::App));

    applyAppStyle(app);

    MainWindow window;
    window.show();

    SessionType type = SessionType::Folder;
    QString left;
    QString right;
    bool openRequested = false;

    const QStringList arguments = QApplication::arguments();
    for (int i = 1; i < arguments.size(); ++i) {
        const QString &argument = arguments.at(i);
        if ((argument == QLatin1String("--folder") || argument == QLatin1String("--text"))
            && i + 2 < arguments.size()) {
            type = argument == QLatin1String("--text") ? SessionType::Text : SessionType::Folder;
            left = QDir::fromNativeSeparators(arguments.at(i + 1));
            right = QDir::fromNativeSeparators(arguments.at(i + 2));
            openRequested = true;
            break;
        }
    }

    if (openRequested) {
        QTimer::singleShot(0, &window, [&window, type, left, right]() {
            window.openSession(type, left, right);
        });
    }

    return app.exec();
}
