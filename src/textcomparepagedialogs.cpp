#include "textcomparepage.h"

#include "codeeditor.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QTextCursor>
#include <QVBoxLayout>

// 文本比较页：对齐、替换、合并与规则对话框。

void TextComparePage::showAlignDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("对齐方式"));
    dialog.setMinimumWidth(380);

    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral("差异区段内左右行的配对方式："), &dialog);
    layout->addWidget(hint);

    auto *autoRadio = new QRadioButton(QStringLiteral("自动对齐（按内容匹配，默认）"), &dialog);
    auto *byLineRadio = new QRadioButton(QStringLiteral("逐行对齐（从首个差异起按行号配对）"),
                                         &dialog);
    auto *noPairRadio = new QRadioButton(QStringLiteral("不对齐孤立行（只标记删除 / 插入）"),
                                         &dialog);
    layout->addWidget(autoRadio);
    layout->addWidget(byLineRadio);
    layout->addWidget(noPairRadio);

    if (m_options.align == LineAlignMode::ByLine)
        byLineRadio->setChecked(true);
    else if (m_options.align == LineAlignMode::NoPair)
        noPairRadio->setChecked(true);
    else
        autoRadio->setChecked(true);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    if (byLineRadio->isChecked())
        m_options.align = LineAlignMode::ByLine;
    else if (noPairRadio->isChecked())
        m_options.align = LineAlignMode::NoPair;
    else
        m_options.align = LineAlignMode::Auto;

    recomputeDiff();
    applyViewMode(m_viewMode);
    updateViewActions();
    updateContextActions();
    emit stateChanged();
}

void TextComparePage::showReplaceDialog()
{
    CodeEditor *editor = activeEditor();
    if (!editor)
        return;

    QString initial;
    QTextCursor cursor = editor->textCursor();
    if (cursor.hasSelection()) {
        initial = cursor.selectedText();
        initial.replace(QChar(0x2029), QLatin1Char('\n'));
    } else {
        const int sectionIndex = activeSection();
        const QStringList lines = TextCompareEngine::splitLines(currentText(m_leftActive));
        if (sectionIndex >= 0) {
            const DiffSection &section = m_diff.sections.at(sectionIndex);
            QStringList slice;
            for (int row = section.firstRow; row <= section.lastRow && row < m_diff.rows.size();
                 ++row) {
                const DiffRow &diffRow = m_diff.rows.at(row);
                const int line = m_leftActive ? diffRow.leftLine : diffRow.rightLine;
                if (line >= 1 && line <= lines.size())
                    slice.append(lines.at(line - 1));
            }
            initial = slice.join(QLatin1Char('\n'));
        }
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("替换内容"));
    dialog.setMinimumSize(520, 360);

    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(
        QStringLiteral("替换当前选区；没有选区时替换当前差异区段在活动侧的内容。"),
        &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *edit = new QPlainTextEdit(&dialog);
    edit->setPlainText(initial);
    edit->selectAll();
    layout->addWidget(edit, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const QString replacement = edit->toPlainText();
    replaceActiveRange(replacement, false);
}

void TextComparePage::showMergeDialog()
{
    if (!m_leftFile.ok || !m_rightFile.ok) {
        QMessageBox::information(this, QStringLiteral("合并"),
                                 QStringLiteral("两侧文件都必须存在才能合并。"));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("合并输出"));
    dialog.setMinimumWidth(440);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto *baseGroup = new QGroupBox(QStringLiteral("合并基准"), &dialog);
    auto *baseLayout = new QVBoxLayout(baseGroup);
    auto *keepLeft = new QRadioButton(QStringLiteral("以左侧为基准（把右侧差异写入结果）"),
                                      baseGroup);
    auto *keepRight = new QRadioButton(QStringLiteral("以右侧为基准（把左侧差异写入结果）"),
                                       baseGroup);
    keepLeft->setChecked(true);
    baseLayout->addWidget(keepLeft);
    baseLayout->addWidget(keepRight);
    layout->addWidget(baseGroup);

    auto *targetGroup = new QGroupBox(QStringLiteral("输出位置"), &dialog);
    auto *targetLayout = new QVBoxLayout(targetGroup);
    auto *toNewFile = new QRadioButton(QStringLiteral("保存为新文件…"), targetGroup);
    auto *toLeft = new QRadioButton(QStringLiteral("覆盖左侧文件"), targetGroup);
    auto *toRight = new QRadioButton(QStringLiteral("覆盖右侧文件"), targetGroup);
    toNewFile->setChecked(true);
    targetLayout->addWidget(toNewFile);
    targetLayout->addWidget(toLeft);
    targetLayout->addWidget(toRight);
    layout->addWidget(targetGroup);

    auto *infoLabel = new QLabel(
        QStringLiteral("共 %1 个差异区段，其中 %2 个冲突（两侧都修改）。")
            .arg(m_diff.sections.size())
            .arg(conflictCount()),
        &dialog);
    infoLabel->setStyleSheet(QStringLiteral("color: #555;"));
    layout->addWidget(infoLabel);
    layout->addStretch(1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const bool preferLeft = keepLeft->isChecked();
    QString error;

    if (toNewFile->isChecked()) {
        const QString basePath = preferLeft ? m_leftPath : m_rightPath;
        const QFileInfo baseInfo(basePath);
        const QString suggestion =
            baseInfo.absolutePath() + QLatin1Char('/') + baseInfo.completeBaseName()
            + QStringLiteral(".merged.") + baseInfo.suffix();
        const QString targetPath = QFileDialog::getSaveFileName(
            this, QStringLiteral("保存合并结果"), suggestion);
        if (targetPath.isEmpty())
            return;
        if (!mergeToFile(targetPath, preferLeft, &error)) {
            showErrorDialog(this, QStringLiteral("合并失败"), error);
            return;
        }
        QMessageBox::information(this, QStringLiteral("合并完成"),
                                 QStringLiteral("已保存合并结果：\n%1")
                                     .arg(QDir::toNativeSeparators(targetPath)));
        return;
    }

    const bool leftTarget = toLeft->isChecked();
    if (m_readOnlyMode) {
        QMessageBox::information(this, QStringLiteral("合并"),
                                 QStringLiteral("当前处于只读模式，不能覆盖文件。"));
        return;
    }
    const QString targetPath = leftTarget ? m_leftPath : m_rightPath;
    if (QMessageBox::question(
            this, QStringLiteral("合并"),
            QStringLiteral("将用合并结果覆盖：\n%1\n\n是否继续？")
                .arg(QDir::toNativeSeparators(targetPath)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    if (!mergeToSide(leftTarget, preferLeft, &error)) {
        showErrorDialog(this, QStringLiteral("合并失败"), error);
        return;
    }
    reloadPreservingView();
}

void TextComparePage::showRulesDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("文本比较规则"));
    dialog.setMinimumWidth(320);

    auto *layout = new QVBoxLayout(&dialog);
    auto *caseBox = new QCheckBox(QStringLiteral("忽略大小写差异"), &dialog);
    caseBox->setChecked(m_options.ignoreCase);
    auto *spaceBox = new QCheckBox(QStringLiteral("忽略空白字符差异"), &dialog);
    spaceBox->setChecked(m_options.ignoreWhitespace);
    auto *minorBox = new QCheckBox(QStringLiteral("显示次要差异（空白/大小写）"), &dialog);
    minorBox->setChecked(m_options.showMinor);

    layout->addWidget(caseBox);
    layout->addWidget(spaceBox);
    layout->addWidget(minorBox);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    m_options.ignoreCase = caseBox->isChecked();
    m_options.ignoreWhitespace = spaceBox->isChecked();
    m_options.showMinor = minorBox->isChecked();
    recomputeDiff();
    applyViewMode(m_viewMode);
}
