#include "common.h"
#include "icons.h"
#include "mainwindow.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

int main(int argc, char *argv[])
{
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
