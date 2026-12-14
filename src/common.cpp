#include "common.h"

#include <QApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLocale>
#include <QMessageBox>
#include <QMutex>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QTextStream>
#include <QWidget>

#include <cstdio>

QString sessionTypeName(SessionType type)
{
    return type == SessionType::Folder ? QStringLiteral("文件夹比较")
                                       : QStringLiteral("文本比较");
}

QString entryStatusName(EntryStatus status)
{
    switch (status) {
    case EntryStatus::Same:
        return QStringLiteral("相同");
    case EntryStatus::Different:
        return QStringLiteral("差异");
    case EntryStatus::LeftOnly:
        return QStringLiteral("仅左侧");
    case EntryStatus::RightOnly:
        return QStringLiteral("仅右侧");
    }
    return QString();
}

QColor entryStatusColor(EntryStatus status)
{
    switch (status) {
    case EntryStatus::Same:
        return QColor(0x2e, 0x7d, 0x32);
    case EntryStatus::Different:
        return QColor(0xc6, 0x28, 0x28);
    case EntryStatus::LeftOnly:
        return QColor(0x6a, 0x00, 0xd5);
    case EntryStatus::RightOnly:
        return QColor(0x6a, 0x00, 0xd5);
    }
    return QColor();
}

QColor entryStatusTextColor(EntryStatus status)
{
    switch (status) {
    case EntryStatus::Same:
        return QColor(0x21, 0x21, 0x21);
    case EntryStatus::Different:
        return QColor(0xb0, 0x00, 0x20);
    case EntryStatus::LeftOnly:
        return QColor(0x6a, 0x00, 0xd5);
    case EntryStatus::RightOnly:
        return QColor(0x6a, 0x00, 0xd5);
    }
    return QColor();
}

QString formatBytesShort(qint64 bytes)
{
    if (bytes < 0)
        return QStringLiteral("-");
    if (bytes < 1024)
        return QStringLiteral("%1 字节").arg(bytes);

    const double kb = bytes / 1024.0;
    if (kb < 1024.0)
        return QStringLiteral("%1 KB").arg(kb, 0, 'f', kb < 10.0 ? 2 : (kb < 100.0 ? 1 : 0));

    const double mb = kb / 1024.0;
    if (mb < 1024.0)
        return QStringLiteral("%1 MB").arg(mb, 0, 'f', mb < 10.0 ? 2 : (mb < 100.0 ? 1 : 0));

    const double gb = mb / 1024.0;
    return QStringLiteral("%1 GB").arg(gb, 0, 'f', gb < 10.0 ? 2 : 1);
}

QString formatBytesExact(qint64 bytes)
{
    if (bytes < 0)
        return QString();
    return QLocale(QLocale::Chinese, QLocale::China).toString(bytes);
}

QString formatDateTime(const QDateTime &dateTime)
{
    if (!dateTime.isValid())
        return QString();
    return QLocale(QLocale::Chinese, QLocale::China)
        .toString(dateTime, QStringLiteral("yyyy/M/d HH:mm:ss"));
}

QString fileTypeName(const QString &fileName)
{
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    if (suffix == QLatin1String("lua"))
        return QStringLiteral("Lua");
    if (suffix == QLatin1String("cpp") || suffix == QLatin1String("cc")
        || suffix == QLatin1String("cxx") || suffix == QLatin1String("c"))
        return QStringLiteral("C++");
    if (suffix == QLatin1String("h") || suffix == QLatin1String("hpp")
        || suffix == QLatin1String("hxx"))
        return QStringLiteral("C++ 头文件");
    if (suffix == QLatin1String("py"))
        return QStringLiteral("Python");
    if (suffix == QLatin1String("js"))
        return QStringLiteral("JavaScript");
    if (suffix == QLatin1String("ts"))
        return QStringLiteral("TypeScript");
    if (suffix == QLatin1String("json"))
        return QStringLiteral("JSON");
    if (suffix == QLatin1String("xml"))
        return QStringLiteral("XML");
    if (suffix == QLatin1String("html") || suffix == QLatin1String("htm"))
        return QStringLiteral("HTML");
    if (suffix == QLatin1String("css"))
        return QStringLiteral("CSS");
    if (suffix == QLatin1String("md"))
        return QStringLiteral("Markdown");
    if (suffix == QLatin1String("ini") || suffix == QLatin1String("cfg")
        || suffix == QLatin1String("conf"))
        return QStringLiteral("配置文件");
    if (suffix == QLatin1String("txt") || suffix.isEmpty())
        return QStringLiteral("文本");
    return suffix.toUpper();
}

QString displayEncodingName(const QString &encoderName)
{
    if (encoderName.isEmpty())
        return QStringLiteral("—");
    if (encoderName.compare(QLatin1String("UTF-16LE"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("UTF-16 LE");
    if (encoderName.compare(QLatin1String("UTF-16BE"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("UTF-16 BE");
    return encoderName;
}

namespace {

QMutex g_logMutex;
QString g_logPath;
qint64 g_logWrites = 0;

constexpr qint64 kMaxLogSize = 1024 * 1024;

QString logDirectory()
{
    const QString override = qEnvironmentVariable("XMCOMPARE_LOG_DIR");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

QString logLevelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return QStringLiteral("调试");
    case QtInfoMsg:
        return QStringLiteral("信息");
    case QtWarningMsg:
        return QStringLiteral("警告");
    case QtCriticalMsg:
        return QStringLiteral("错误");
    case QtFatalMsg:
        return QStringLiteral("致命");
    }
    return QStringLiteral("信息");
}

void rotateLogIfNeeded(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists() || info.size() < kMaxLogSize)
        return;
    QFile::remove(path + QStringLiteral(".1"));
    QFile::rename(path, path + QStringLiteral(".1"));
}

void fileMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    Q_UNUSED(context)

    const QString line = QStringLiteral("%1 [%2] %3\n")
                             .arg(QDateTime::currentDateTime().toString(
                                      QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                  logLevelName(type), message);

    QMutexLocker locker(&g_logMutex);
    if (!g_logPath.isEmpty()) {
        if (++g_logWrites % 200 == 1)
            rotateLogIfNeeded(g_logPath);
        QFile file(g_logPath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            file.write(line.toUtf8());
            file.close();
        }
    }
    std::fputs(line.toUtf8().constData(), stderr);
}

} // namespace

void installFileLogger()
{
    const QString directory = logDirectory();
    if (!directory.isEmpty())
        QDir().mkpath(directory);
    g_logPath = QDir(directory).filePath(QStringLiteral("xmcompare.log"));
    rotateLogIfNeeded(g_logPath);
    qInstallMessageHandler(fileMessageHandler);
}

QString logFilePath()
{
    return g_logPath;
}

void showErrorDialog(QWidget *parent, const QString &title, const QString &message)
{
    qCritical().noquote() << title << QStringLiteral(":") << message;
    QMessageBox::critical(parent, title, message);
}

void applyAppStyle(QApplication &app)
{
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QSettings settings;
    settings.beginGroup(QStringLiteral("view"));
    const qreal uiFontSize = qBound(7.0, settings.value(QStringLiteral("uiFontSize"), 9.0).toReal(),
                                    18.0);
    settings.endGroup();

    // Windows 7 自带 Segoe UI 与微软雅黑；按顺序挑选本机实际存在的字体作为回退链，
    // 避免样式表里的 font-family 列表在 Qt 5 上只取第一个字体。
    const QStringList candidates = {
        QStringLiteral("Segoe UI"),
        QStringLiteral("Microsoft YaHei UI"),
        QStringLiteral("Microsoft YaHei"),
        QStringLiteral("SimSun"),
        QStringLiteral("Noto Sans CJK SC"),
        QStringLiteral("DejaVu Sans")
    };
    QFontDatabase database;
    const QStringList available = database.families();
    QStringList families;
    for (const QString &candidate : candidates) {
        if (available.contains(candidate, Qt::CaseInsensitive))
            families.append(candidate);
    }

    QFont appFont = app.font();
    if (!families.isEmpty()) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 13, 0)
        appFont.setFamilies(families);
#else
        appFont.setFamily(families.first());
#endif
    }
    appFont.setPointSizeF(uiFontSize);
    app.setFont(appFont);

    app.setStyleSheet(QStringLiteral(R"(
QWidget {
    color: #1f2328;
}
QMainWindow, QDialog {
    background: #f2f3f5;
}
QMenuBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 #ecf0f4, stop:1 #dde3ea);
    border: none;
    padding: 0px 2px;
}
QMenuBar::item {
    background: transparent;
    padding: 6px 10px;
}
QMenuBar::item:selected {
    background: #cfe3f7;
    border: 1px solid #a9c7e6;
    padding: 5px 9px;
}
QMenu {
    background: #ffffff;
    border: 1px solid #b9c0c8;
    padding: 2px;
}
QMenu::item {
    padding: 4px 24px 4px 24px;
}
QMenu::item:selected {
    background: #cfe3f7;
}
QMenu::separator {
    height: 1px;
    background: #e0e3e7;
    margin: 3px 5px;
}
QToolBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 #dde3ea, stop:1 #c8d1da);
    border: none;
    border-bottom: 1px solid #7a7a7a;
    spacing: 0px;
    padding: 2px 4px;
}
QToolBar::separator {
    background: #a9b4c0;
    width: 1px;
    margin: 5px 5px;
}
QToolButton {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 2px;
    padding: 1px 4px;
    color: #1f2328;
}
QToolButton:hover {
    background: #e7f0fb;
    border-color: #a9c7e6;
}
QToolButton:pressed, QToolButton:checked {
    background: #cfe3f7;
    border-color: #7fa9d5;
}
QToolButton:disabled {
    color: #9aa0a6;
}
QTreeView, QListView {
    background: #ffffff;
    alternate-background-color: #f8faf9;
    border: none;
    outline: 0;
    selection-background-color: #a8cdf1;
    selection-color: #10233a;
}
QTreeView::item {
    padding: 0px;
    border: 0px;
}
QTreeView::item:selected {
    background: #a8cdf1;
    color: #10233a;
}
QHeaderView {
    background: #ffffff;
}
QHeaderView::section {
    background: #ffffff;
    color: #33383f;
    border: none;
    border-right: 1px solid #e4e4e4;
    border-bottom: 1px solid #a0a0a0;
    padding: 0px 5px;
    font-weight: normal;
}
QSplitter::handle {
    background: #a0a0a0;
}
QTabWidget::pane {
    border: none;
    background: #ffffff;
}
QTabBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                stop:0 #dde3ea, stop:1 #d2d9e2);
}
QTabBar::tab {
    background: #e8ecf1;
    color: #2b3138;
    border: 1px solid #a9b4c0;
    border-bottom: none;
    padding: 4px 10px;
    margin: 3px 2px 0px 0px;
    min-height: 17px;
}
QTabBar::tab:selected {
    background: #ffffff;
}
QTabBar::tab:hover:!selected {
    background: #f0f4f8;
}
QLineEdit, QComboBox {
    background: #ffffff;
    border: 1px solid #b9c0c8;
    border-radius: 2px;
    padding: 1px 4px;
    min-height: 18px;
    selection-background-color: #bcd9f5;
    selection-color: #10233a;
}
QLineEdit:focus, QComboBox:focus {
    border-color: #6fa5d8;
}
QPushButton {
    background: #f6f7f9;
    border: 1px solid #b9c0c8;
    border-radius: 2px;
    padding: 3px 12px;
    min-height: 18px;
}
QPushButton:hover {
    background: #eaf3fc;
    border-color: #8bb4dd;
}
QPushButton:pressed {
    background: #cfe3f7;
}
QScrollBar:vertical {
    background: #f3f4f6;
    width: 14px;
    margin: 0px;
    border-left: 1px solid #e2e5e9;
}
QScrollBar::handle:vertical {
    background: #c3c8cf;
    min-height: 22px;
    border-radius: 3px;
    margin: 2px 3px;
}
QScrollBar::handle:vertical:hover {
    background: #a9b0b9;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: none;
}
QScrollBar:horizontal {
    background: #f3f4f6;
    height: 14px;
    margin: 0px;
    border-top: 1px solid #e2e5e9;
}
QScrollBar::handle:horizontal {
    background: #c3c8cf;
    min-width: 22px;
    border-radius: 3px;
    margin: 3px 2px;
}
QScrollBar::handle:horizontal:hover {
    background: #a9b0b9;
}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    width: 0px;
}
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
    background: none;
}
QStatusBar {
    background: #f0f0f0;
    border-top: 1px solid #d7d7d7;
}
QToolTip {
    background: #ffffe1;
    color: #1f2328;
    border: 1px solid #a8adb5;
    padding: 2px 4px;
}
)"));
}
