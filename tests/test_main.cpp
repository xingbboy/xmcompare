// XmCompare 关键逻辑单元测试与性能基线。
// 运行：xmcompare_tests            （单元测试）
//       xmcompare_tests --perf     （性能基线，10 万条目 / 100 万行）

#include "common.h"
#include "foldercompareengine.h"
#include "sessionstore.h"
#include "textcompareengine.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>

namespace {

int gPass = 0;
int gFail = 0;
QStringList gFailed;

void check(const QString &name, bool ok, const QString &detail = QString())
{
    if (ok) {
        ++gPass;
        std::printf("PASS  %s\n", qPrintable(name));
    } else {
        ++gFail;
        gFailed.append(name);
        std::printf("FAIL  %s%s\n", qPrintable(name),
                    detail.isEmpty() ? "" : qPrintable(QStringLiteral("  [") + detail + "]"));
    }
}

void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(data);
}

QString readText(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}

void testPathNormalization()
{
    // 应用统一使用 QDir 归一化拖入/输入的路径。
    check(QStringLiteral("路径：清理多余分隔符"),
          QDir::cleanPath(QStringLiteral("/tmp//a/./b/")) == QStringLiteral("/tmp/a/b"));
#ifdef Q_OS_WIN
    check(QStringLiteral("路径：反斜杠转正斜杠"),
          QDir::fromNativeSeparators(QStringLiteral("C:\\data\\file.txt"))
              == QStringLiteral("C:/data/file.txt"));
#else
    check(QStringLiteral("路径：保留空格与中文目录"),
          QDir::cleanPath(QStringLiteral("/tmp/中文 目录/文件.txt"))
              == QStringLiteral("/tmp/中文 目录/文件.txt"));
#endif

    SessionStore local;
    Q_UNUSED(local)
    const QString keyA = SessionStore::sessionKey(SessionType::Folder, QStringLiteral("/tmp/a/"),
                                                  QStringLiteral("/tmp/b"));
    const QString keyB = SessionStore::sessionKey(SessionType::Folder, QStringLiteral("/tmp/a"),
                                                  QStringLiteral("/tmp/b/"));
    check(QStringLiteral("路径：会话键对末尾分隔符不敏感"), keyA == keyB,
          keyA + QStringLiteral(" | ") + keyB);

    check(QStringLiteral("路径：显示标题首尾一致"),
          SessionStore::displayTitle(SessionInfo{})
              == sessionTypeName(SessionType::Folder));
}

void testFilterRules()
{
    check(QStringLiteral("过滤：简单通配符"),
          FolderCompareEngine::nameMatchesAnyPattern(QStringLiteral("main.cpp"),
                                                     {QStringLiteral("*.cpp")}));
    check(QStringLiteral("过滤：多个模式用分号分隔"),
          FolderCompareEngine::nameMatchesAnyPattern(
              QStringLiteral("build.log"),
              {QStringLiteral("*.cpp; *.log")}));
    check(QStringLiteral("过滤：不含通配符按包含匹配"),
          FolderCompareEngine::nameMatchesAnyPattern(QStringLiteral("readme.txt"),
                                                     {QStringLiteral("readme")}));
    check(QStringLiteral("过滤：排除规则命中"),
          FolderCompareEngine::nameMatchesAnyPattern(QStringLiteral("a.tmp"),
                                                     {QStringLiteral("*.tmp")}));
    check(QStringLiteral("过滤：空模式不过滤"),
          FolderCompareEngine::nameMatchesAnyPattern(QStringLiteral("anything"), {}));
    check(QStringLiteral("过滤：扩展名大小写不敏感"),
          FolderCompareEngine::typeMatchesFilter(QStringLiteral("MAIN.CPP"),
                                                 {QStringLiteral("cpp;h")}));
    check(QStringLiteral("过滤：扩展名不匹配"),
          !FolderCompareEngine::typeMatchesFilter(QStringLiteral("a.lua"),
                                                  {QStringLiteral("cpp;h")}));
    check(QStringLiteral("过滤：通配符归一化"), FolderCompareEngine::normalizedPattern(
                                                   QStringLiteral("abc"))
                                                   == QStringLiteral("*abc*"));
}

void testDiffSections()
{
    TextCompareEngine engine;
    TextCompareOptions options;
    TextFileData left;
    TextFileData right;
    left.ok = true;
    right.ok = true;
    left.text = QStringLiteral("a\nb\nc\nd\ne\n");
    right.text = QStringLiteral("a\nB\nc\nd\nX\n");

    const DiffResult diff = engine.compare(left, right, options);
    check(QStringLiteral("差异：区段数量为 2"), diff.sections.size() == 2,
          QString::number(diff.sections.size()));
    check(QStringLiteral("差异：统计到两处替换"),
          diff.changedLines == 2 && diff.insertedLines == 0 && diff.deletedLines == 0,
          QStringLiteral("%1/%2/%3")
              .arg(diff.changedLines)
              .arg(diff.insertedLines)
              .arg(diff.deletedLines));
    check(QStringLiteral("差异：相同行计数"), diff.equalLines == 3,
          QString::number(diff.equalLines));

    TextFileData whitespaceLeft;
    TextFileData whitespaceRight;
    whitespaceLeft.ok = true;
    whitespaceRight.ok = true;
    whitespaceLeft.text = QStringLiteral("value = 1\n");
    whitespaceRight.text = QStringLiteral("value   =   1\n");
    TextCompareOptions ignoreSpace;
    ignoreSpace.ignoreWhitespace = true;
    const DiffResult spaceDiff = engine.compare(whitespaceLeft, whitespaceRight, ignoreSpace);
    check(QStringLiteral("差异：忽略空白后只剩次要差异"),
          spaceDiff.changedLines == 0 && spaceDiff.minorLines > 0,
          QStringLiteral("changed=%1 minor=%2")
              .arg(spaceDiff.changedLines)
              .arg(spaceDiff.minorLines));

    TextCompareOptions ignoreCase;
    ignoreCase.ignoreCase = true;
    TextFileData caseLeft;
    TextFileData caseRight;
    caseLeft.ok = true;
    caseRight.ok = true;
    caseLeft.text = QStringLiteral("Hello\n");
    caseRight.text = QStringLiteral("hello\n");
    const DiffResult caseDiff = engine.compare(caseLeft, caseRight, ignoreCase);
    check(QStringLiteral("差异：忽略大小写后只剩次要差异"),
          caseDiff.changedLines == 0 && caseDiff.minorLines > 0);

    check(QStringLiteral("差异：行拆分兼容 CRLF 与 CR"),
          TextCompareEngine::splitLines(QStringLiteral("a\r\nb\rc\n")).size() == 3);
}

void testSessionStore(const QString &tempDir)
{
    const QString sessionDir = tempDir + QStringLiteral("/sessions");
    qputenv("XMCOMPARE_SESSION_DIR", sessionDir.toUtf8());

    SessionStore store;
    store.load();
    const SessionInfo created = store.touch(SessionType::Text, QStringLiteral("/tmp/a.txt"),
                                            QStringLiteral("/tmp/b.txt"));
    check(QStringLiteral("会话：新建后可读回"), !created.id.isEmpty() && store.find(created.id));

    SessionInfo info = *store.find(created.id);
    info.options.insert(QStringLiteral("fontSize"), 12);
    info.viewState.insert(QStringLiteral("currentSection"), 3);
    check(QStringLiteral("会话：更新选项与视图状态"), store.update(info));
    check(QStringLiteral("会话：收藏状态持久化"), store.setFavorite(created.id, true));

    SessionStore reloaded;
    reloaded.load();
    const SessionInfo *found = reloaded.find(created.id);
    check(QStringLiteral("会话：重新加载后内容一致"),
          found && found->favorite
              && found->options.value(QStringLiteral("fontSize")).toInt() == 12
              && found->viewState.value(QStringLiteral("currentSection")).toInt() == 3);

    check(QStringLiteral("会话：删除后不再存在"), reloaded.remove(created.id)
              && reloaded.find(created.id) == nullptr);

    qunsetenv("XMCOMPARE_SESSION_DIR");
}

void testEolAndEncoding()
{
    const QByteArray crlf = TextCompareEngine::encodeForWrite(
        QStringLiteral("a\nb\n"), QStringLiteral("UTF-8"), QStringLiteral("PC"));
    check(QStringLiteral("写回：Unix 行尾转 CRLF"),
          crlf == QByteArray("a\r\nb\r\n"), QString::fromUtf8(crlf));

    const QByteArray mac = TextCompareEngine::encodeForWrite(
        QStringLiteral("a\r\nb"), QStringLiteral("UTF-8"), QStringLiteral("Mac"));
    check(QStringLiteral("写回：转为 CR 行尾"), mac == QByteArray("a\rb"));

    const QByteArray withBom = TextCompareEngine::encodeForWrite(
        QStringLiteral("x"), QStringLiteral("UTF-8"), QStringLiteral("Unix"),
        QByteArray("\xEF\xBB\xBF"));
    check(QStringLiteral("写回：按原样补回 UTF-8 BOM"),
          withBom.startsWith("\xEF\xBB\xBF") && withBom.endsWith('x'));

    const QByteArray utf16 =
        TextCompareEngine::encodeText(QStringLiteral("中文"), QStringLiteral("UTF-16LE"));
    const QByteArray utf16Body =
        utf16.startsWith("\xFF\xFE") ? utf16.mid(2) : utf16;
    check(QStringLiteral("编码：UTF-16LE 字节正确"),
          utf16Body.size() == 4 && static_cast<unsigned char>(utf16Body.at(0)) == 0x2d
              && static_cast<unsigned char>(utf16Body.at(1)) == 0x4e,
          QStringLiteral("size=%1 hex=%2").arg(utf16.size()).arg(QString::fromLatin1(utf16.toHex())));

    QString encodeError;
    const QByteArray fallback =
        TextCompareEngine::encodeText(QStringLiteral("中文"), QStringLiteral("no-such-encoding"),
                                      &encodeError);
    check(QStringLiteral("编码：未知编码回退 UTF-8 并给出提示"),
          fallback == QStringLiteral("中文").toUtf8() && !encodeError.isEmpty());
}

const FolderNode *findNodeByRelativePath(const FolderNode *node, const QString &path)
{
    if (!node || path.isEmpty())
        return nullptr;
    const FolderNode *current = node;
    const QStringList parts = path.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        const FolderNode *next = nullptr;
        for (const auto &child : current->children) {
            if (child->name == part) {
                next = child.get();
                break;
            }
        }
        if (!next)
            return nullptr;
        current = next;
    }
    return current;
}

// 「比较内容」对话框里的三种内容方式必须各自真实生效。
void testContentCompareModes(const QString &tempDir)
{
    const QString left = tempDir + QStringLiteral("/content-left");
    const QString right = tempDir + QStringLiteral("/content-right");
    QDir(left).removeRecursively();
    QDir(right).removeRecursively();
    QDir().mkpath(left);
    QDir().mkpath(right);

    const QByteArray payload(4096, 'a');
    QByteArray changed = payload;
    changed[2048] = 'b';
    writeFile(left + QStringLiteral("/same.bin"), payload);
    writeFile(right + QStringLiteral("/same.bin"), payload);
    writeFile(left + QStringLiteral("/changed.bin"), payload);
    writeFile(right + QStringLiteral("/changed.bin"), changed);
    // 同一段文本，一侧 UTF-8、一侧 UTF-16LE：字节不同、解码后相同。
    writeFile(left + QStringLiteral("/text.txt"),
              QStringLiteral("第一行\n第二行\n").toUtf8());
    writeFile(right + QStringLiteral("/text.txt"),
              TextCompareEngine::encodeForWrite(QStringLiteral("第一行\n第二行\n"),
                                                QStringLiteral("UTF-16LE"),
                                                QStringLiteral("Unix"),
                                                QByteArray("\xFF\xFE")));
    writeFile(left + QStringLiteral("/.hidden.txt"), QByteArray("hidden"));
    writeFile(right + QStringLiteral("/.hidden.txt"), QByteArray("hidden"));

    const auto statusFor = [&](bool compareContents, ContentCompareMode mode, const QString &name,
                               bool *found) {
        FolderCompareOptions options;
        options.compareContents = compareContents;
        options.contentMode = mode;
        FolderCompareEngine engine;
        engine.setOptions(options);
        QString error;
        if (!engine.compare(left, right, &error)) {
            *found = false;
            return EntryStatus::Different;
        }
        const FolderNode *node = findNodeByRelativePath(engine.root(), name);
        *found = node != nullptr;
        return node ? node->status : EntryStatus::Different;
    };

    bool found = false;
    {
        const EntryStatus rulesStatus =
            statusFor(true, ContentCompareMode::Rules, QStringLiteral("text.txt"), &found);
        check(QStringLiteral("内容比较：按规则忽略编码差异"),
              rulesStatus == EntryStatus::Same && found,
              QStringLiteral("status=%1 found=%2").arg(int(rulesStatus)).arg(found));
    }
    check(QStringLiteral("内容比较：CRC 判定相同"),
          statusFor(true, ContentCompareMode::Crc, QStringLiteral("same.bin"), &found)
                  == EntryStatus::Same
              && found);
    check(QStringLiteral("内容比较：CRC 判定不同"),
          statusFor(true, ContentCompareMode::Crc, QStringLiteral("changed.bin"), &found)
                  == EntryStatus::Different
              && found);
    check(QStringLiteral("内容比较：CRC 把编码差异判为不同"),
          statusFor(true, ContentCompareMode::Crc, QStringLiteral("text.txt"), &found)
                  == EntryStatus::Different
              && found);
    check(QStringLiteral("内容比较：二进制判定相同"),
          statusFor(true, ContentCompareMode::Binary, QStringLiteral("same.bin"), &found)
                  == EntryStatus::Same
              && found);
    check(QStringLiteral("内容比较：二进制判定不同"),
          statusFor(true, ContentCompareMode::Binary, QStringLiteral("changed.bin"), &found)
                  == EntryStatus::Different
              && found);
    check(QStringLiteral("内容比较：按规则仍能发现字节不同"),
          statusFor(true, ContentCompareMode::Rules, QStringLiteral("changed.bin"), &found)
                  == EntryStatus::Different
              && found);
    // 默认不包含隐藏项目（与参考图里「在操作中包含隐藏的项目」默认未勾选一致）。
    statusFor(false, ContentCompareMode::Crc, QStringLiteral(".hidden.txt"), &found);
    check(QStringLiteral("内容比较：默认不包含隐藏项目"), !found);
    // 快速比较（大小 + 时间戳）仍然存在：大小相同、内容不同也判为相同。
    check(QStringLiteral("内容比较：快速比较不受内容方式影响"),
          statusFor(false, ContentCompareMode::Crc, QStringLiteral("changed.bin"), &found)
                  == EntryStatus::Same
              && found);
}

void collectReasonDump(const FolderNode *node, const QString &prefix, QStringList *out)
{
    for (const auto &child : node->children) {
        const QString path = prefix.isEmpty() ? child->name
                                              : prefix + QLatin1Char('/') + child->name;
        out->append(QStringLiteral("%1|%2|%3")
                        .arg(path)
                        .arg(int(child->status))
                        .arg(int(child->reason)));
        collectReasonDump(child.get(), path, out);
    }
}

// 差异原因：按「类型 → 大小 → 内容 → 时间」取第一个成立的原因，且同样输入结果一致。
void testDifferenceReasons(const QString &tempDir)
{
    const QString left = tempDir + QStringLiteral("/reason-left");
    const QString right = tempDir + QStringLiteral("/reason-right");
    QDir(left).removeRecursively();
    QDir(right).removeRecursively();
    QDir().mkpath(left);
    QDir().mkpath(right);

    const auto setModified = [](const QString &path, const QDateTime &when) {
        QFile file(path);
        if (file.open(QIODevice::ReadWrite))
            file.setFileTime(when, QFileDevice::FileModificationTime);
    };

    writeFile(left + QStringLiteral("/same.txt"), QByteArray("same"));
    writeFile(right + QStringLiteral("/same.txt"), QByteArray("same"));
    const QDateTime base(QDate(2024, 1, 2), QTime(3, 4, 5));
    setModified(left + QStringLiteral("/same.txt"), base);
    setModified(right + QStringLiteral("/same.txt"), base);

    writeFile(left + QStringLiteral("/size.txt"), QByteArray("abc"));
    writeFile(right + QStringLiteral("/size.txt"), QByteArray("abcdef"));

    writeFile(left + QStringLiteral("/time.txt"), QByteArray("same"));
    writeFile(right + QStringLiteral("/time.txt"), QByteArray("same"));
    setModified(left + QStringLiteral("/time.txt"), base);
    setModified(right + QStringLiteral("/time.txt"), base.addSecs(3600));

    QByteArray payload(64, 'x');
    QByteArray changed = payload;
    changed[10] = 'y';
    writeFile(left + QStringLiteral("/content.bin"), payload);
    writeFile(right + QStringLiteral("/content.bin"), changed);

    writeFile(left + QStringLiteral("/onlyleft.txt"), QByteArray("l"));
    writeFile(right + QStringLiteral("/onlyright.txt"), QByteArray("r"));

    writeFile(left + QStringLiteral("/clash"), QByteArray("file on left"));
    QDir().mkpath(right + QStringLiteral("/clash"));

    writeFile(left + QStringLiteral("/sub/shared.txt"), QByteArray("shared"));
    writeFile(right + QStringLiteral("/sub/shared.txt"), QByteArray("shared"));
    writeFile(left + QStringLiteral("/sub/extra.txt"), QByteArray("extra"));

    const auto reasonFor = [&](const FolderCompareOptions &options, const QString &name,
                               EntryStatus *status) {
        FolderCompareEngine engine;
        engine.setOptions(options);
        QString error;
        if (!engine.compare(left, right, &error)) {
            *status = EntryStatus::Same;
            return DifferenceReason::None;
        }
        const FolderNode *node = findNodeByRelativePath(engine.root(), name);
        if (!node) {
            *status = EntryStatus::Same;
            return DifferenceReason::None;
        }
        *status = node->status;
        return node->reason;
    };

    FolderCompareOptions fast;
    EntryStatus status = EntryStatus::Same;
    DifferenceReason reason = reasonFor(fast, QStringLiteral("same.txt"), &status);
    check(QStringLiteral("差异原因：相同文件没有原因"),
          status == EntryStatus::Same && reason == DifferenceReason::None,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    reason = reasonFor(fast, QStringLiteral("size.txt"), &status);
    check(QStringLiteral("差异原因：大小不同"),
          status == EntryStatus::Different && reason == DifferenceReason::SizeDifferent,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    reason = reasonFor(fast, QStringLiteral("time.txt"), &status);
    check(QStringLiteral("差异原因：修改时间不同"),
          status == EntryStatus::Different && reason == DifferenceReason::TimestampDifferent,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    reason = reasonFor(fast, QStringLiteral("onlyleft.txt"), &status);
    check(QStringLiteral("差异原因：仅左侧存在"),
          status == EntryStatus::LeftOnly && reason == DifferenceReason::LeftOnly,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    reason = reasonFor(fast, QStringLiteral("onlyright.txt"), &status);
    check(QStringLiteral("差异原因：仅右侧存在"),
          status == EntryStatus::RightOnly && reason == DifferenceReason::RightOnly,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    reason = reasonFor(fast, QStringLiteral("clash"), &status);
    check(QStringLiteral("差异原因：一侧文件夹一侧文件"),
          status == EntryStatus::Different && reason == DifferenceReason::TypeMismatch,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    reason = reasonFor(fast, QStringLiteral("sub"), &status);
    check(QStringLiteral("差异原因：文件夹因子项不同"),
          status == EntryStatus::Different && reason == DifferenceReason::ChildDifferent,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    FolderCompareOptions byContent;
    byContent.compareContents = true;
    byContent.contentMode = ContentCompareMode::Crc;
    reason = reasonFor(byContent, QStringLiteral("content.bin"), &status);
    check(QStringLiteral("差异原因：内容不同（CRC）"),
          status == EntryStatus::Different && reason == DifferenceReason::ContentDifferent,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    reason = reasonFor(byContent, QStringLiteral("same.txt"), &status);
    check(QStringLiteral("差异原因：内容相同视为无差异"),
          status == EntryStatus::Same && reason == DifferenceReason::None,
          QStringLiteral("status=%1 reason=%2").arg(int(status)).arg(int(reason)));

    check(QStringLiteral("差异原因：名称与枚举一致"),
          differenceReasonName(DifferenceReason::SizeDifferent) == QStringLiteral("大小不同")
              && differenceReasonName(DifferenceReason::ChildDifferent)
                  == QStringLiteral("子项存在差异"));

    // 同样的输入必须得到同样的结果：连续两次比较的状态与原因完全一致。
    const auto dump = [&]() {
        FolderCompareOptions options;
        FolderCompareEngine engine;
        engine.setOptions(options);
        QStringList lines;
        QString error;
        if (engine.compare(left, right, &error))
            collectReasonDump(engine.root(), QString(), &lines);
        return lines;
    };
    const QStringList first = dump();
    const QStringList second = dump();
    check(QStringLiteral("差异原因：重复比较结果一致"),
          !first.isEmpty() && first == second,
          QStringLiteral("%1 项").arg(first.size()));
}

void testAlignModes()
{
    TextCompareEngine engine;
    TextFileData left;
    TextFileData right;
    left.ok = true;
    right.ok = true;
    // 中间片段左右顺序相反：自动对齐能找回一行，逐行对齐按行号一一配对。
    left.text = QStringLiteral("head\na1\nb2\ntail\n");
    right.text = QStringLiteral("head\nb2\na1\ntail\n");

    TextCompareOptions autoOptions;
    const DiffResult autoDiff = engine.compare(left, right, autoOptions);
    check(QStringLiteral("对齐：自动模式找回相同行"),
          autoDiff.changedLines + autoDiff.insertedLines + autoDiff.deletedLines == 2
              && autoDiff.equalLines == 3,
          QStringLiteral("changed=%1 inserted=%2 deleted=%3 equal=%4")
              .arg(autoDiff.changedLines)
              .arg(autoDiff.insertedLines)
              .arg(autoDiff.deletedLines)
              .arg(autoDiff.equalLines));

    TextCompareOptions byLineOptions;
    byLineOptions.align = LineAlignMode::ByLine;
    const DiffResult byLineDiff = engine.compare(left, right, byLineOptions);
    check(QStringLiteral("对齐：逐行模式按行号配对"),
          byLineDiff.changedLines == 2 && byLineDiff.insertedLines == 0
              && byLineDiff.deletedLines == 0,
          QStringLiteral("%1/%2/%3")
              .arg(byLineDiff.changedLines)
              .arg(byLineDiff.insertedLines)
              .arg(byLineDiff.deletedLines));

    // 不对齐模式：连续替换块不再配对成“修改行”。
    TextFileData replaceLeft;
    TextFileData replaceRight;
    replaceLeft.ok = true;
    replaceRight.ok = true;
    replaceLeft.text = QStringLiteral("head\na1\nb2\nc3\ntail\n");
    replaceRight.text = QStringLiteral("head\nX1\nY2\nZ3\ntail\n");

    TextCompareOptions noPairOptions;
    noPairOptions.align = LineAlignMode::NoPair;
    const DiffResult noPairDiff = engine.compare(replaceLeft, replaceRight, noPairOptions);
    check(QStringLiteral("对齐：不对齐模式只产生删除与插入"),
          noPairDiff.changedLines == 0 && noPairDiff.deletedLines == 3
              && noPairDiff.insertedLines == 3,
          QStringLiteral("%1/%2/%3")
              .arg(noPairDiff.changedLines)
              .arg(noPairDiff.deletedLines)
              .arg(noPairDiff.insertedLines));

    const DiffResult replaceAuto = engine.compare(replaceLeft, replaceRight, autoOptions);
    check(QStringLiteral("对齐：自动模式把连续替换块配对成修改行"),
          replaceAuto.changedLines == 3 && replaceAuto.deletedLines == 0
              && replaceAuto.insertedLines == 0,
          QStringLiteral("%1/%2/%3")
              .arg(replaceAuto.changedLines)
              .arg(replaceAuto.deletedLines)
              .arg(replaceAuto.insertedLines));
}

// 二进制识别：无 BOM 且含 NUL 才判二进制，UTF-16（有 BOM）仍按文本处理。
void testBinaryDetection(const QString &tempDir)
{
    TextCompareEngine engine;
    QString error;

    const QString binPath = tempDir + QStringLiteral("/blob.bin");
    {
        QFile file(binPath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QByteArray("PK\x03\x04", 4));
            file.write(QByteArray(1, '\0'));
            file.write(QByteArray("payload", 7));
        }
    }
    TextFileData binaryData;
    const bool binaryOk = engine.loadFile(binPath, QString(), &binaryData, &error);
    check(QStringLiteral("二进制识别：文件可读"), binaryOk && binaryData.ok, error);
    check(QStringLiteral("二进制识别：无 BOM 含 NUL 判为二进制"), binaryData.binary);

    const QString utf16Path = tempDir + QStringLiteral("/utf16.txt");
    {
        QFile file(utf16Path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QByteArray("\xFF\xFE", 2));
            QByteArray payload;
            payload.append('A');
            payload.append('\0');
            payload.append('B');
            payload.append('\0');
            file.write(payload);
        }
    }
    TextFileData utf16Data;
    engine.loadFile(utf16Path, QString(), &utf16Data, &error);
    check(QStringLiteral("二进制识别：UTF-16 BOM 不判为二进制"), !utf16Data.binary);
    check(QStringLiteral("二进制识别：UTF-16 文本解码正确"), utf16Data.text == QStringLiteral("AB"),
          utf16Data.text);

    const QString textPath = tempDir + QStringLiteral("/plain.txt");
    {
        QFile file(textPath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write("plain text\n");
    }
    TextFileData plainData;
    engine.loadFile(textPath, QString(), &plainData, &error);
    check(QStringLiteral("二进制识别：纯文本不判为二进制"), !plainData.binary);
}

void runUnitTests(const QString &tempDir)
{
    std::printf("=== XmCompare 单元测试 ===\n");
    testPathNormalization();
    testFilterRules();
    testDiffSections();
    testAlignModes();
    testSessionStore(tempDir);
    testEolAndEncoding();
    testContentCompareModes(tempDir);
    testDifferenceReasons(tempDir);
    testBinaryDetection(tempDir);

    std::printf("\n结果：通过 %d 项，失败 %d 项\n", gPass, gFail);
    for (const QString &name : gFailed)
        std::printf(" - %s\n", qPrintable(name));
}

void runPerformanceBaseline(const QString &tempDir)
{
    std::printf("=== 性能基线 ===\n");

    // 10 万条目文件夹：100 个目录 × 1000 个文件。
    const QString folderRoot = tempDir + QStringLiteral("/perf-folder");
    QElapsedTimer createTimer;
    createTimer.start();
    const int directoryCount = 100;
    const int filesPerDirectory = 1000;
    for (int d = 0; d < directoryCount; ++d) {
        const QString directory =
            folderRoot + QStringLiteral("/dir%1").arg(d, 3, 10, QLatin1Char('0'));
        QDir().mkpath(directory);
        for (int f = 0; f < filesPerDirectory; ++f) {
            QFile file(directory + QStringLiteral("/file%1.txt").arg(f, 4, 10, QLatin1Char('0')));
            if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
                file.write("x");
        }
    }
    const qint64 createMs = createTimer.elapsed();

    FolderCompareOptions options;
    options.maxNodes = 500000;
    FolderCompareEngine engine;
    engine.setOptions(options);
    QElapsedTimer scanTimer;
    scanTimer.start();
    QString error;
    const bool ok = engine.compare(folderRoot, folderRoot, &error);
    const qint64 scanMs = scanTimer.elapsed();
    std::printf("文件夹比较：%d 个目录 / %d 个文件，扫描 %lld ms（建树 %lld ms），"
                "结果 %s，节点 %d\n",
                directoryCount, directoryCount * filesPerDirectory,
                static_cast<long long>(scanMs), static_cast<long long>(createMs),
                ok ? "成功" : qPrintable(error), engine.nodeCount());

    QElapsedTimer rescanTimer;
    rescanTimer.start();
    engine.compare(folderRoot, folderRoot);
    const qint64 rescanMs = rescanTimer.elapsed();
    std::printf("文件夹比较：第二次（摘要缓存）%lld ms，缓存命中 %d / 未命中 %d\n",
                static_cast<long long>(rescanMs), engine.cacheHits(), engine.cacheMisses());

    // 100 万行文本：每 10000 行一处修改，其余相同。
    const int lineCount = 1000000;
    QStringList leftLines;
    QStringList rightLines;
    leftLines.reserve(lineCount);
    rightLines.reserve(lineCount);
    for (int i = 0; i < lineCount; ++i) {
        const QString line = QStringLiteral("line %1: the quick brown fox jumps over the lazy dog")
                                 .arg(i);
        leftLines.append(line);
        rightLines.append(i % 10000 == 5000 ? line + QStringLiteral(" changed") : line);
    }
    TextFileData left;
    TextFileData right;
    left.ok = true;
    right.ok = true;
    left.text = leftLines.join(QLatin1Char('\n'));
    right.text = rightLines.join(QLatin1Char('\n'));

    TextCompareEngine textEngine;
    TextCompareOptions textOptions;
    QElapsedTimer diffTimer;
    diffTimer.start();
    const DiffResult diff = textEngine.compare(left, right, textOptions);
    const qint64 diffMs = diffTimer.elapsed();
    std::printf("文本比较：%d 行，差异 %lld ms，区段 %d，修改行 %d\n", lineCount,
                static_cast<long long>(diffMs), diff.sections.size(), diff.changedLines);

    std::printf("机器信息：%s，Qt %s\n", qPrintable(QSysInfo::prettyProductName()),
                qVersion());
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("XmCompare"));
    QCoreApplication::setApplicationName(QStringLiteral("XmCompareTests"));

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        std::printf("无法创建临时目录\n");
        return 2;
    }

    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.contains(QStringLiteral("--perf"))) {
        runPerformanceBaseline(tempDir.path());
        return 0;
    }

    runUnitTests(tempDir.path());
    return gFail == 0 ? 0 : 1;
}
