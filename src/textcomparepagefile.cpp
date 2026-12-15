#include "textcomparepage.h"

#include "codeeditor.h"

#include <QAction>
#include <QDir>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <QSignalBlocker>

#include <exception>

// 文本比较页：文件读写、编码/行尾落盘与合并到文件。

void TextComparePage::loadFiles(bool initialLoad)
{
    Q_UNUSED(initialLoad)

    QElapsedTimer timer;
    timer.start();

    m_editing = false;
    if (m_editAction)
        m_editAction->setChecked(false);
    if (m_leftEditor) {
        m_leftEditor->setReadOnly(true);
        m_rightEditor->setReadOnly(true);
    }

    QString error;
    const QString leftOverride =
        m_leftEncodingOverride.isEmpty() ? m_defaultEncoding : m_leftEncodingOverride;
    const QString rightOverride =
        m_rightEncodingOverride.isEmpty() ? m_defaultEncoding : m_rightEncodingOverride;
    try {
        m_engine.loadFile(m_leftPath, leftOverride, &m_leftFile, &error);
        m_engine.loadFile(m_rightPath, rightOverride, &m_rightFile, &error);

        m_leftText = m_leftFile.ok ? m_leftFile.text : QString();
        m_rightText = m_rightFile.ok ? m_rightFile.text : QString();
        m_leftDirty = false;
        m_rightDirty = false;
        m_currentSection = -1;

        m_loading = true;
        cancelChunkedFill();
        m_pendingScrollLeft = -1;
        m_pendingScrollRight = -1;
        m_leftEditor->clear();
        m_rightEditor->clear();
        m_loading = false;

        updateEditorPlaceholders();
        recomputeDiff();
        applyViewMode(m_viewMode);
        updateReadOnlyState();
        updateSyntaxHighlighters();
        updateDisplayOptions();
        updateInfoLabels();
    } catch (const std::exception &exception) {
        m_loading = false;
        m_leftFile.ok = false;
        m_rightFile.ok = false;
        m_leftText.clear();
        m_rightText.clear();
        showErrorDialog(this, QStringLiteral("文本比较"),
                        QString::fromUtf8(exception.what()));
    } catch (...) {
        m_loading = false;
        showErrorDialog(this, QStringLiteral("文本比较"), QStringLiteral("加载文件时发生未知错误"));
    }

    m_lastLoadMs = static_cast<int>(timer.elapsed());
    updateStatusBar();

    emit pathsChanged(m_leftPath, m_rightPath);
}

void TextComparePage::saveEditedFiles()
{
    if (!m_editing) {
        QMessageBox::information(this, QStringLiteral("保存"),
                                 QStringLiteral("请先点击工具栏的「编辑」进入编辑模式。"));
        return;
    }
    if (!m_leftDirty && !m_rightDirty) {
        QMessageBox::information(this, QStringLiteral("保存"),
                                 QStringLiteral("没有需要保存的修改。"));
        return;
    }

    bool savedAny = false;
    QStringList failures;
    QSettings policySettings;
    const bool autoSave =
        policySettings.value(QStringLiteral("defaults/savePolicy"), QStringLiteral("confirm"))
            .toString()
        == QLatin1String("auto");
    for (bool leftSide : {true, false}) {
        const bool dirty = leftSide ? m_leftDirty : m_rightDirty;
        const QString path = leftSide ? m_leftPath : m_rightPath;
        if (!dirty || path.isEmpty())
            continue;

        const QString sideName = leftSide ? QStringLiteral("左侧") : QStringLiteral("右侧");
        if (!autoSave
            && QMessageBox::question(
                   this, QStringLiteral("保存"),
                   QStringLiteral("保存%1的修改到：\n%2\n\n是否继续？")
                       .arg(sideName, QDir::toNativeSeparators(path)),
                   QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                != QMessageBox::Yes) {
            continue;
        }

        QString error;
        if (writeSideToDisk(leftSide, currentText(leftSide), &error)) {
            savedAny = true;
        } else {
            failures.append(error);
        }
    }

    if (!failures.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             failures.join(QLatin1Char('\n')));
    }
    if (savedAny)
        reloadPreservingView();
}

bool TextComparePage::writeSideToDisk(bool leftSide, const QString &text, QString *errorMessage)
{
    const QString path = leftSide ? m_leftPath : m_rightPath;
    const TextFileData &file = leftSide ? m_leftFile : m_rightFile;
    if (path.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("路径为空，无法保存。");
        return false;
    }

    QString encoding = file.encoding;
    const QString overrideName = leftSide ? m_leftEncodingOverride : m_rightEncodingOverride;
    if (!overrideName.isEmpty() && overrideName != QStringLiteral("自动"))
        encoding = overrideName;
    if (encoding.isEmpty())
        encoding = QStringLiteral("UTF-8");

    QString output = text;
    // 编辑器按行承载文本，末尾换行不会出现在文档里；按原文件状态补回，避免保存后丢失。
    if (file.text.endsWith(QLatin1Char('\n')) && !output.endsWith(QLatin1Char('\n')))
        output.append(QLatin1Char('\n'));

    // BOM 只在编码与 BOM 类型一致时保留：切换编码后仍写原 BOM 会让文件解码错乱。
    QByteArray bom;
    if (encoding.startsWith(QLatin1String("UTF-8"))) {
        if (file.raw.startsWith("\xEF\xBB\xBF"))
            bom = QByteArray("\xEF\xBB\xBF");
    } else if (encoding.startsWith(QLatin1String("UTF-16"))) {
        if (file.raw.startsWith("\xFF\xFE"))
            bom = QByteArray("\xFF\xFE");
        else if (file.raw.startsWith("\xFE\xFF"))
            bom = QByteArray("\xFE\xFF");
    }

    return writeTextToPath(path, output, encoding, file.eol, bom, errorMessage);
}

bool TextComparePage::writeTextToPath(const QString &path, const QString &text,
                                      const QString &encoding, const QString &eol,
                                      const QByteArray &bom, QString *errorMessage)
{
    if (path.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("路径为空，无法保存。");
        return false;
    }

    const QByteArray bytes = TextCompareEngine::encodeForWrite(text, encoding, eol, bom);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorMessage)
            *errorMessage = QStringLiteral("%1：%2").arg(QDir::toNativeSeparators(path),
                                                         out.errorString());
        return false;
    }
    if (out.write(bytes) != bytes.size()) {
        out.cancelWriting();
        if (errorMessage)
            *errorMessage = QStringLiteral("%1：写入失败").arg(QDir::toNativeSeparators(path));
        return false;
    }
    if (!out.commit()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("%1：%2").arg(QDir::toNativeSeparators(path),
                                                         out.errorString());
        return false;
    }
    return true;
}

void TextComparePage::reloadPreservingView()
{
    const QJsonObject state = viewState();
    const bool wasEditing = m_editing;
    loadFiles(false);
    applyViewState(state);
    if (wasEditing)
        toggleEditing(true);
}

void TextComparePage::copySectionToSide(bool leftTarget, bool allSections)
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        QMessageBox::information(this, QStringLiteral("复制区段"),
                                 QStringLiteral("两侧文件都必须存在才能复制区段。"));
        return;
    }
    if (m_diff.sections.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("复制区段"),
                                 QStringLiteral("当前没有差异区段。"));
        return;
    }
    if (!allSections
        && (m_currentSection < 0 || m_currentSection >= m_diff.sections.size())) {
        QMessageBox::information(
            this, QStringLiteral("复制区段"),
            QStringLiteral("请先用「上一区段 / 下一区段」或「部分」定位到要复制的差异区段。"));
        return;
    }

    const QString targetPath = leftTarget ? m_leftPath : m_rightPath;
    const QString targetName = leftTarget ? QStringLiteral("左侧") : QStringLiteral("右侧");
    const QString sourceName = leftTarget ? QStringLiteral("右侧") : QStringLiteral("左侧");
    if (targetPath.isEmpty())
        return;

    const QString sourceText = currentText(!leftTarget);
    const QString targetText = currentText(leftTarget);
    const QStringList sourceLines = TextCompareEngine::splitLines(sourceText);
    QStringList targetLines = TextCompareEngine::splitLines(targetText);
    const bool targetTrailingNewline = targetText.endsWith(QLatin1Char('\n'));

    QVector<int> sectionIndexes;
    if (allSections) {
        for (int i = 0; i < m_diff.sections.size(); ++i)
            sectionIndexes.append(i);
    } else {
        sectionIndexes.append(m_currentSection);
    }

    for (int i = sectionIndexes.size() - 1; i >= 0; --i) {
        const DiffSection &section = m_diff.sections.at(sectionIndexes.at(i));
        QVector<int> sourceLineNumbers;
        QVector<int> targetLineNumbers;
        for (int row = section.firstRow; row <= section.lastRow; ++row) {
            const DiffRow &diffRow = m_diff.rows.at(row);
            const int sourceLine = leftTarget ? diffRow.rightLine : diffRow.leftLine;
            const int targetLine = leftTarget ? diffRow.leftLine : diffRow.rightLine;
            if (sourceLine > 0)
                sourceLineNumbers.append(sourceLine);
            if (targetLine > 0)
                targetLineNumbers.append(targetLine);
        }

        QStringList slice;
        for (int line : sourceLineNumbers) {
            if (line >= 1 && line <= sourceLines.size())
                slice.append(sourceLines.at(line - 1));
        }

        int from = 0;
        int removeCount = 0;
        if (!targetLineNumbers.isEmpty()) {
            from = qBound(0, targetLineNumbers.first() - 1, targetLines.size());
            removeCount = targetLineNumbers.last() - targetLineNumbers.first() + 1;
            removeCount = qBound(0, removeCount, targetLines.size() - from);
        } else {
            int insertAfter = 0;
            for (int row = section.firstRow - 1; row >= 0; --row) {
                const int line =
                    leftTarget ? m_diff.rows.at(row).leftLine : m_diff.rows.at(row).rightLine;
                if (line > 0) {
                    insertAfter = line;
                    break;
                }
            }
            from = qBound(0, insertAfter, targetLines.size());
        }
        targetLines = targetLines.mid(0, from) + slice + targetLines.mid(from + removeCount);
    }

    QString newText = targetLines.join(QLatin1Char('\n'));
    if (targetTrailingNewline)
        newText.append(QLatin1Char('\n'));

    const QString nativePath = QDir::toNativeSeparators(targetPath);
    QString question;
    if (allSections) {
        question = QStringLiteral("将把 %1 个差异区段从%2复制到%3，覆盖文件：\n%4\n\n是否继续？")
                       .arg(sectionIndexes.size())
                       .arg(sourceName, targetName, nativePath);
    } else {
        question = QStringLiteral("将用%1内容替换%2的第 %3 个差异区段，并写入：\n%4\n\n是否继续？")
                       .arg(sourceName, targetName)
                       .arg(m_currentSection + 1)
                       .arg(nativePath);
    }
    if (QMessageBox::question(this, QStringLiteral("复制区段"), question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    QString error;
    if (!writeSideToDisk(leftTarget, newText, &error)) {
        showErrorDialog(this, QStringLiteral("复制区段失败"), error);
        return;
    }
    reloadPreservingView();
}

QString TextComparePage::buildMergedText(bool preferLeft) const
{
    const QString baseText = currentText(preferLeft);
    const QString sourceText = currentText(!preferLeft);
    QStringList baseLines = TextCompareEngine::splitLines(baseText);
    const QStringList sourceLines = TextCompareEngine::splitLines(sourceText);
    const bool trailingNewline = baseText.endsWith(QLatin1Char('\n'));

    // 从后往前替换，避免前面的插入影响后面的行号。
    for (int i = m_diff.sections.size() - 1; i >= 0; --i) {
        const DiffSection &section = m_diff.sections.at(i);
        QVector<int> baseLineNumbers;
        QVector<int> sourceLineNumbers;
        for (int row = section.firstRow; row <= section.lastRow; ++row) {
            const DiffRow &diffRow = m_diff.rows.at(row);
            const int baseLine = preferLeft ? diffRow.leftLine : diffRow.rightLine;
            const int sourceLine = preferLeft ? diffRow.rightLine : diffRow.leftLine;
            if (baseLine > 0)
                baseLineNumbers.append(baseLine);
            if (sourceLine > 0)
                sourceLineNumbers.append(sourceLine);
        }

        QStringList slice;
        for (int line : sourceLineNumbers) {
            if (line >= 1 && line <= sourceLines.size())
                slice.append(sourceLines.at(line - 1));
        }

        int from = 0;
        int removeCount = 0;
        if (!baseLineNumbers.isEmpty()) {
            from = qBound(0, baseLineNumbers.first() - 1, baseLines.size());
            removeCount = baseLineNumbers.last() - baseLineNumbers.first() + 1;
            removeCount = qBound(0, removeCount, baseLines.size() - from);
        } else {
            int insertAfter = 0;
            for (int row = section.firstRow - 1; row >= 0; --row) {
                const int line = preferLeft ? m_diff.rows.at(row).leftLine
                                            : m_diff.rows.at(row).rightLine;
                if (line > 0) {
                    insertAfter = line;
                    break;
                }
            }
            from = qBound(0, insertAfter, baseLines.size());
        }
        baseLines = baseLines.mid(0, from) + slice + baseLines.mid(from + removeCount);
    }

    QString merged = baseLines.join(QLatin1Char('\n'));
    if (trailingNewline)
        merged.append(QLatin1Char('\n'));
    return merged;
}

bool TextComparePage::mergeToFile(const QString &targetPath, bool preferLeft,
                                  QString *errorMessage)
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        if (errorMessage)
            *errorMessage = QStringLiteral("两侧文件都必须存在才能合并。");
        return false;
    }
    if (targetPath.trimmed().isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("目标路径为空。");
        return false;
    }

    const TextFileData &base = preferLeft ? m_leftFile : m_rightFile;
    QString encoding = base.encoding;
    if (encoding.isEmpty())
        encoding = QStringLiteral("UTF-8");
    QByteArray bom;
    if (base.raw.startsWith("\xEF\xBB\xBF"))
        bom = QByteArray("\xEF\xBB\xBF");
    else if (base.raw.startsWith("\xFF\xFE"))
        bom = QByteArray("\xFF\xFE");
    else if (base.raw.startsWith("\xFE\xFF"))
        bom = QByteArray("\xFE\xFF");

    return writeTextToPath(targetPath, buildMergedText(preferLeft), encoding, base.eol, bom,
                           errorMessage);
}

bool TextComparePage::mergeToSide(bool leftTarget, bool preferLeft, QString *errorMessage)
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        if (errorMessage)
            *errorMessage = QStringLiteral("两侧文件都必须存在才能合并。");
        return false;
    }
    return writeSideToDisk(leftTarget, buildMergedText(preferLeft), errorMessage);
}

void TextComparePage::toggleEditing(bool enabled)
{
    if (enabled && m_readOnlyMode) {
        QMessageBox::information(
            this, QStringLiteral("只读模式"),
            QStringLiteral("文件为%1，已自动进入只读模式；查找与差异导航仍可使用。")
                .arg(m_readOnlyReason));
        if (m_editAction) {
            const QSignalBlocker blocker(m_editAction);
            m_editAction->setChecked(false);
        }
        return;
    }
    if (enabled && m_foldingEnabled)
        setFoldingEnabled(false);

    m_editing = enabled;
    if (enabled && m_viewMode != ViewMode::All)
        applyViewMode(ViewMode::All);

    m_leftEditor->setReadOnly(!enabled);
    m_rightEditor->setReadOnly(!enabled);
    if (enabled)
        m_leftEditor->setFocus();
    m_editAction->setChecked(enabled);
    updateViewActions();
    updateStatusBar();
}

void TextComparePage::setEncodingOverride(bool leftSide, const QString &encoding)
{
    if (leftSide)
        m_leftEncodingOverride = encoding;
    else
        m_rightEncodingOverride = encoding;
    loadFiles(false);
}
