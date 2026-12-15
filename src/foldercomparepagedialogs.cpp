#include "foldercomparepage.h"

#include "foldercomparepage_p.h"
#include "icons.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

// 文件夹比较页：比较规则、比较内容、属性与忽略列表对话框。

namespace {

// 「比较内容」对话框里「选择内容」两侧的统计。
struct ContentStats {
    int files = 0;
    int dirs = 0;
    qint64 bytes = 0;
};

void accumulateContentStats(const FolderNode *node, bool leftSide, ContentStats *stats)
{
    if (!node)
        return;
    const FolderEntry &entry = leftSide ? node->left : node->right;
    if (!entry.exists)
        return;
    if (entry.isDir) {
        ++stats->dirs;
        for (const auto &child : node->children)
            accumulateContentStats(child.get(), leftSide, stats);
        return;
    }
    ++stats->files;
    stats->bytes += entry.size;
}

// 参考图中间的示意图：外框 + 顶部标题条 + 中央竖线与「=?」。
class ContentsGraphic : public QWidget {
public:
    explicit ContentsGraphic(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("contentsGraphic"));
        setFixedSize(149, 137);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));

        const QRect frame = rect().adjusted(0, 0, -1, -1);
        // 上半部分是两张文件面板（白底），底部留一条与参考图一致的窄边。
        constexpr int kBodyBottom = 123;
        painter.fillRect(QRect(frame.left() + 1, frame.top() + 1, frame.width() - 2,
                               kBodyBottom - 1),
                         QColor(Qt::white));
        painter.setPen(QColor(0x20, 0x20, 0x20));
        painter.drawRect(frame);

        painter.fillRect(QRect(frame.left() + 1, frame.top() + 1, frame.width() - 2, 7),
                         QColor(0x99, 0xb4, 0xd1));
        painter.drawLine(frame.left() + 1, frame.top() + 8, frame.right() - 1, frame.top() + 8);
        painter.drawLine(frame.left() + 1, frame.top() + kBodyBottom, frame.right() - 1,
                         frame.top() + kBodyBottom);

        const int centerX = frame.center().x();
        painter.drawLine(centerX, frame.top() + 24, centerX, frame.top() + kBodyBottom);

        QFont font = painter.font();
        font.setPointSizeF(9.0);
        painter.setFont(font);
        const QRect textRect(centerX - 13, frame.center().y() - 8, 26, 16);
        painter.fillRect(textRect, QColor(Qt::white));
        painter.setPen(QColor(0x20, 0x20, 0x20));
        painter.drawText(textRect, Qt::AlignCenter, QStringLiteral("=?"));
    }
};

// 统计块里的数字与单位分开：数字右对齐、单位左对齐，与参考图一致。
struct SizeText {
    QString number;
    QString unit;
};

SizeText sizeTextFor(qint64 bytes)
{
    if (bytes < 1024)
        return {QString::number(bytes), QStringLiteral("字节")};
    double value = bytes / 1024.0;
    QString unit = QStringLiteral("KB");
    if (value >= 1024.0) {
        value /= 1024.0;
        unit = QStringLiteral("MB");
    }
    if (value >= 1024.0) {
        value /= 1024.0;
        unit = QStringLiteral("GB");
    }
    const QString number = qAbs(value - qRound64(value)) < 0.05
        ? QString::number(qRound64(value))
        : QString::number(value, 'f', 1);
    return {number, unit};
}

QWidget *createStatsBlock(QWidget *parent, const ContentStats &stats, const QString &prefix)
{
    auto *block = new QWidget(parent);
    block->setObjectName(prefix + QStringLiteral("StatsBlock"));
    block->setFixedWidth(190);

    auto *grid = new QGridLayout(block);
    grid->setContentsMargins(12, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(10);

    const auto addRow = [&](int row, const QString &number, const QString &unit) {
        auto *numberLabel = new QLabel(number, block);
        numberLabel->setObjectName(prefix + QStringLiteral("Number%1").arg(row));
        numberLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto *unitLabel = new QLabel(unit, block);
        unitLabel->setObjectName(prefix + QStringLiteral("Unit%1").arg(row));
        unitLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        grid->addWidget(numberLabel, row, 0);
        grid->addWidget(unitLabel, row, 1);
    };
    addRow(0, QString::number(stats.files), QStringLiteral("个文件"));
    addRow(1, QString::number(stats.dirs), QStringLiteral("个文件夹"));
    const SizeText size = sizeTextFor(stats.bytes);
    addRow(2, size.number, size.unit);
    grid->setColumnStretch(2, 1);
    return block;
}

QWidget *createSeparator(QWidget *parent, bool inset)
{
    auto *line = new QWidget(parent);
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background: #9a9a9a;"));
    if (!inset)
        return line;
    auto *wrapper = new QWidget(parent);
    auto *layout = new QVBoxLayout(wrapper);
    layout->setContentsMargins(13, 0, 13, 0);
    layout->setSpacing(0);
    layout->addWidget(line);
    return wrapper;
}

QString describeFileAttributes(const QString &path)
{
    const QFileInfo info(path);
    QStringList attributes;
    if (!info.isWritable())
        attributes.append(QStringLiteral("只读"));
    if (info.isHidden())
        attributes.append(QStringLiteral("隐藏"));
    if (!attributes.isEmpty())
        attributes.append(QStringLiteral("存档"));
    return attributes.isEmpty() ? QStringLiteral("常规") : attributes.join(QStringLiteral("、"));
}

QString editTextFromList(const QStringList &list)
{
    return list.join(QStringLiteral("; "));
}

QStringList listFromEditText(const QString &text)
{
    QStringList result;
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("[;|]")),
                                         Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString clean = part.trimmed();
        if (!clean.isEmpty())
            result.append(clean);
    }
    return result;
}

} // namespace

void FolderComparePage::showRulesDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("文件夹比较规则"));
    dialog.setMinimumWidth(460);
    dialog.resize(480, dialog.sizeHint().height());

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto makeForm = [](QGroupBox *group) {
        auto *form = new QFormLayout(group);
        form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
        form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
        form->setHorizontalSpacing(8);
        form->setVerticalSpacing(6);
        return form;
    };

    auto *nameGroup = new QGroupBox(QStringLiteral("名称与类型"), &dialog);
    QFormLayout *nameForm = makeForm(nameGroup);
    auto *includeEdit = new QLineEdit(editTextFromList(m_options.includePatterns), nameGroup);
    includeEdit->setPlaceholderText(QStringLiteral("例如 *.cpp;*.h;readme*，留空表示全部"));
    includeEdit->setToolTip(QStringLiteral("支持通配符 * 与 ?，多项用分号分隔"));
    nameForm->addRow(QStringLiteral("包含"), includeEdit);

    auto *excludeEdit = new QLineEdit(editTextFromList(m_options.excludePatterns), nameGroup);
    excludeEdit->setPlaceholderText(QStringLiteral("例如 *.tmp;*.bak;.git"));
    nameForm->addRow(QStringLiteral("排除"), excludeEdit);

    auto *typeEdit = new QLineEdit(editTextFromList(m_options.fileTypes), nameGroup);
    typeEdit->setPlaceholderText(QStringLiteral("例如 cpp;h;lua，留空表示全部"));
    typeEdit->setToolTip(QStringLiteral("按扩展名过滤文件；文件夹始终显示"));
    nameForm->addRow(QStringLiteral("文件类型"), typeEdit);
    layout->addWidget(nameGroup);

    auto *timeGroup = new QGroupBox(QStringLiteral("时间"), &dialog);
    QFormLayout *timeForm = makeForm(timeGroup);
    auto *timestamps = new QCheckBox(QStringLiteral("比较时间戳"), timeGroup);
    timestamps->setChecked(m_options.compareTimestamps);
    timeForm->addRow(QString(), timestamps);

    auto *tolerance = new QSpinBox(timeGroup);
    tolerance->setRange(0, 86400);
    tolerance->setSuffix(QStringLiteral(" 秒"));
    tolerance->setValue(m_options.timestampToleranceSeconds);
    timeForm->addRow(QStringLiteral("时间容差"), tolerance);
    layout->addWidget(timeGroup);

    auto *sizeGroup = new QGroupBox(QStringLiteral("大小"), &dialog);
    QFormLayout *sizeForm = makeForm(sizeGroup);
    auto *sizeModeCombo = new QComboBox(sizeGroup);
    sizeModeCombo->addItem(QStringLiteral("精确比较大小"), int(SizeCompareMode::Compare));
    sizeModeCombo->addItem(QStringLiteral("忽略大小"), int(SizeCompareMode::Ignore));
    sizeModeCombo->addItem(QStringLiteral("允许差值"), int(SizeCompareMode::Tolerance));
    sizeModeCombo->setCurrentIndex(sizeModeCombo->findData(int(m_options.sizeMode)));
    sizeForm->addRow(QStringLiteral("比较方式"), sizeModeCombo);

    auto *sizeTolerance = new QSpinBox(sizeGroup);
    sizeTolerance->setRange(0, 1024 * 1024 * 1024);
    sizeTolerance->setSingleStep(1024);
    sizeTolerance->setSuffix(QStringLiteral(" 字节"));
    sizeTolerance->setValue(m_options.sizeToleranceBytes);
    sizeForm->addRow(QStringLiteral("大小容差"), sizeTolerance);
    sizeTolerance->setEnabled(m_options.sizeMode == SizeCompareMode::Tolerance);
    connect(sizeModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), sizeTolerance,
            [sizeModeCombo, sizeTolerance](int) {
                sizeTolerance->setEnabled(sizeModeCombo->currentData().toInt()
                                          == int(SizeCompareMode::Tolerance));
            });
    layout->addWidget(sizeGroup);

    auto *scopeGroup = new QGroupBox(QStringLiteral("范围"), &dialog);
    QFormLayout *scopeForm = makeForm(scopeGroup);

    auto *system = new QCheckBox(QStringLiteral("包含系统文件"), scopeGroup);
    system->setChecked(m_options.includeSystem);
    scopeForm->addRow(QString(), system);

    auto *recursive = new QCheckBox(QStringLiteral("包含子文件夹"), scopeGroup);
    recursive->setChecked(m_options.recursive);
    scopeForm->addRow(QString(), recursive);

    auto *depth = new QSpinBox(scopeGroup);
    depth->setRange(0, 64);
    depth->setSpecialValueText(QStringLiteral("不限"));
    depth->setValue(m_options.maxDepth);
    scopeForm->addRow(QStringLiteral("最大深度"), depth);
    depth->setEnabled(m_options.recursive);
    connect(recursive, &QCheckBox::toggled, depth, &QWidget::setEnabled);
    layout->addWidget(scopeGroup);

    layout->addStretch(1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    m_options.compareTimestamps = timestamps->isChecked();
    m_options.timestampToleranceSeconds = tolerance->value();
    m_options.includeSystem = system->isChecked();
    m_options.sizeMode = SizeCompareMode(sizeModeCombo->currentData().toInt());
    m_options.sizeToleranceBytes = sizeTolerance->value();
    m_options.recursive = recursive->isChecked();
    m_options.maxDepth = depth->value();
    m_options.includePatterns = listFromEditText(includeEdit->text());
    m_options.excludePatterns = listFromEditText(excludeEdit->text());
    m_options.fileTypes = listFromEditText(typeEdit->text());

    m_engine.clearCache();
    updateContentActions();
    refreshCompare();
}

void FolderComparePage::showCompareContentsDialog()
{
    QSettings defaultSettings;
    defaultSettings.beginGroup(QStringLiteral("defaults"));
    const bool showResultDefault =
        defaultSettings.value(QStringLiteral("compareContentsShowResult"), false).toBool();
    defaultSettings.endGroup();

    ContentStats leftStats;
    ContentStats rightStats;
    const QStringList selected = captureSelection().paths;
    if (selected.isEmpty() && m_engine.root()) {
        // 没有选中具体条目时按整个比较范围统计，与参考图画出的两侧总数一致。
        accumulateContentStats(m_engine.root(), true, &leftStats);
        accumulateContentStats(m_engine.root(), false, &rightStats);
    }
    for (const QString &path : selected) {
        const FolderNode *node = m_nodeByPath.value(path);
        accumulateContentStats(node, true, &leftStats);
        accumulateContentStats(node, false, &rightStats);
    }

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("compareContentsDialog"));
    dialog.setWindowTitle(QStringLiteral("比较内容"));
    dialog.setModal(true);
    dialog.setFixedWidth(604);

    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // —— 选择内容 ——
    auto *chooseSection = new QWidget(&dialog);
    auto *chooseLayout = new QVBoxLayout(chooseSection);
    chooseLayout->setContentsMargins(14, 14, 14, 0);
    chooseLayout->setSpacing(0);

    auto *chooseLabel = new QLabel(QStringLiteral("选择内容："), chooseSection);
    chooseLabel->setObjectName(QStringLiteral("chooseLabel"));
    chooseLayout->addWidget(chooseLabel);

    auto *statsRow = new QHBoxLayout;
    statsRow->setContentsMargins(0, 10, 0, 0);
    statsRow->setSpacing(0);
    statsRow->addWidget(createStatsBlock(chooseSection, leftStats, QStringLiteral("left")), 0,
                        Qt::AlignVCenter);
    statsRow->addStretch(1);
    statsRow->addWidget(new ContentsGraphic(chooseSection), 0, Qt::AlignTop);
    statsRow->addStretch(1);
    statsRow->addWidget(createStatsBlock(chooseSection, rightStats, QStringLiteral("right")), 0,
                        Qt::AlignVCenter);
    chooseLayout->addLayout(statsRow);
    chooseLayout->addSpacing(47);
    root->addWidget(chooseSection);
    root->addWidget(createSeparator(&dialog, true));

    // —— 操作 ——
    auto *operationSection = new QWidget(&dialog);
    auto *opLayout = new QVBoxLayout(operationSection);
    opLayout->setContentsMargins(14, 18, 14, 16);
    opLayout->setSpacing(0);

    auto *opTitle = new QLabel(QStringLiteral("操作："), operationSection);
    opTitle->setObjectName(QStringLiteral("operationLabel"));
    opLayout->addWidget(opTitle);
    opLayout->addSpacing(9);

    auto *opHint = new QLabel(QStringLiteral("比较选择文件、文件夹的内容。"), operationSection);
    opHint->setObjectName(QStringLiteral("operationHint"));
    opLayout->addWidget(opHint);
    opLayout->addSpacing(12);

    auto *radioCrc = new QRadioButton(QStringLiteral("CRC 比较"), operationSection);
    radioCrc->setObjectName(QStringLiteral("radioCrc"));
    auto *radioBinary = new QRadioButton(QStringLiteral("二进制比较(&N)"), operationSection);
    radioBinary->setObjectName(QStringLiteral("radioBinary"));
    auto *radioRules = new QRadioButton(QStringLiteral("基于规则的比较(&U)"), operationSection);
    radioRules->setObjectName(QStringLiteral("radioRules"));
    // 默认第一项；若当前会话已在按内容比较，则回显当前方式。
    if (m_options.compareContents) {
        radioCrc->setChecked(m_options.contentMode == ContentCompareMode::Crc);
        radioBinary->setChecked(m_options.contentMode == ContentCompareMode::Binary);
        radioRules->setChecked(m_options.contentMode == ContentCompareMode::Rules);
    }
    if (!radioCrc->isChecked() && !radioBinary->isChecked() && !radioRules->isChecked())
        radioCrc->setChecked(true);
    opLayout->addWidget(radioCrc);
    opLayout->addSpacing(8);
    opLayout->addWidget(radioBinary);
    opLayout->addSpacing(8);
    opLayout->addWidget(radioRules);
    opLayout->addSpacing(15);

    auto *showResult = new QCheckBox(QStringLiteral("显示结果对话框(&T)"), operationSection);
    showResult->setObjectName(QStringLiteral("checkShowResult"));
    showResult->setChecked(showResultDefault);
    opLayout->addWidget(showResult);
    root->addWidget(operationSection);
    root->addWidget(createSeparator(&dialog, true));

    // —— 过滤 ——
    auto *filterSection = new QWidget(&dialog);
    auto *filterLayout = new QVBoxLayout(filterSection);
    filterLayout->setContentsMargins(14, 12, 14, 0);
    filterLayout->setSpacing(0);

    auto *filterTitle = new QLabel(QStringLiteral("过滤："), filterSection);
    filterTitle->setObjectName(QStringLiteral("filterLabel"));
    filterLayout->addWidget(filterTitle);
    filterLayout->addSpacing(12);

    auto *hintRow = new QHBoxLayout;
    hintRow->setSpacing(0);
    auto *funnelLabel = new QLabel(filterSection);
    funnelLabel->setObjectName(QStringLiteral("filterFunnel"));
    funnelLabel->setPixmap(makeIcon(IconKind::Funnel).pixmap(16, 16));
    funnelLabel->setFixedSize(16, 16);
    auto *filterHint =
        new QLabel(QStringLiteral("选择的文件夹包含被显示或文件过滤隐藏的项目。"), filterSection);
    filterHint->setObjectName(QStringLiteral("filterHint"));
    hintRow->addSpacing(6);
    hintRow->addWidget(funnelLabel, 0, Qt::AlignVCenter);
    hintRow->addSpacing(15);
    hintRow->addWidget(filterHint, 1, Qt::AlignVCenter);
    filterLayout->addLayout(hintRow);
    filterLayout->addSpacing(22);

    auto *hiddenRow = new QHBoxLayout;
    hiddenRow->setSpacing(0);
    hiddenRow->addSpacing(36);
    auto *includeHidden =
        new QCheckBox(QStringLiteral("在操作中包含隐藏的项目(&I)"), filterSection);
    includeHidden->setObjectName(QStringLiteral("checkIncludeHidden"));
    includeHidden->setChecked(m_options.includeHidden);
    hiddenRow->addWidget(includeHidden, 0, Qt::AlignVCenter);
    hiddenRow->addStretch(1);
    auto *rulesButton = new QToolButton(filterSection);
    rulesButton->setObjectName(QStringLiteral("filterRulesButton"));
    rulesButton->setIcon(makeIcon(IconKind::FilterList));
    rulesButton->setIconSize(QSize(26, 26));
    rulesButton->setFixedSize(33, 31);
    rulesButton->setToolTip(QStringLiteral("过滤规则…"));
    connect(rulesButton, &QToolButton::clicked, this, [this]() {
        // 过滤按钮打开现有的规则对话框，规则关闭后立即重算。
        showRulesDialog();
    });
    hiddenRow->addWidget(rulesButton, 0, Qt::AlignVCenter);
    filterLayout->addLayout(hiddenRow);
    root->addWidget(filterSection);
    root->addStretch(1);

    // —— 按钮 ——
    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(13, 0, 13, 14);
    buttonRow->setSpacing(13);
    buttonRow->addStretch(1);
    auto *startButton = new QPushButton(QStringLiteral("开始(&S)"), &dialog);
    startButton->setObjectName(QStringLiteral("startButton"));
    startButton->setDefault(true);
    startButton->setMinimumSize(110, 34);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), &dialog);
    cancelButton->setObjectName(QStringLiteral("cancelButton"));
    cancelButton->setMinimumSize(110, 34);
    buttonRow->addWidget(startButton);
    buttonRow->addWidget(cancelButton);
    root->addLayout(buttonRow);
    root->addWidget(createSeparator(&dialog, false));

    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(13, 6, 14, 8);
    bottomRow->setSpacing(0);
    auto *dontShowAgain = new QCheckBox(QStringLiteral("不再显示(&D)"), &dialog);
    dontShowAgain->setObjectName(QStringLiteral("checkDontShowAgain"));
    bottomRow->addWidget(dontShowAgain);
    bottomRow->addStretch(1);
    root->addLayout(bottomRow);

    dialog.adjustSize();
    dialog.resize(604, qMax(666, dialog.sizeHint().height()));

    connect(startButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);

    // 取消：不写任何选项，未提交的修改全部丢弃。
    if (dialog.exec() != QDialog::Accepted)
        return;

    ContentCompareMode mode = ContentCompareMode::Crc;
    if (radioBinary->isChecked())
        mode = ContentCompareMode::Binary;
    else if (radioRules->isChecked())
        mode = ContentCompareMode::Rules;

    QSettings settings;
    settings.beginGroup(QStringLiteral("defaults"));
    settings.setValue(QStringLiteral("compareContentsShowResult"), showResult->isChecked());
    settings.setValue(QStringLiteral("compareContentsSkip"), dontShowAgain->isChecked());
    settings.setValue(QStringLiteral("compareContentsMode"), contentCompareModeKey(mode));
    settings.setValue(QStringLiteral("compareContentsIncludeHidden"), includeHidden->isChecked());
    settings.endGroup();
    settings.sync();

    applyContentCompareOptions(mode, includeHidden->isChecked(), showResult->isChecked());
}

void FolderComparePage::applyContentCompareOptions(ContentCompareMode mode, bool includeHidden,
                                                    bool showResult)
{
    const bool hiddenChanged = m_options.includeHidden != includeHidden;
    m_options.compareContents = true;
    m_options.contentMode = mode;
    m_options.includeHidden = includeHidden;
    if (hiddenChanged)
        m_engine.clearCache();
    updateContentActions();
    m_pendingResultDialog = showResult;
    refreshCompare();
    emit stateChanged();
}

void FolderComparePage::showPropertiesForSelection()
{
    const SelectionSnapshot snapshot = captureSelection();
    if (snapshot.paths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("属性"),
                                 QStringLiteral("请先选择条目。"));
        return;
    }

    if (!snapshot.multi) {
        const FolderNode *node = m_nodeByPath.value(snapshot.paths.first());
        if (!node)
            return;
        const auto describe = [](const FolderEntry &entry) {
            if (!entry.exists)
                return QStringLiteral("（此侧没有该条目）");
            QStringList lines;
            lines.append(QStringLiteral("名称：%1").arg(entry.name));
            lines.append(QStringLiteral("路径：%1").arg(QDir::toNativeSeparators(entry.path)));
            lines.append(QStringLiteral("类型：%1")
                             .arg(entry.isDir ? QStringLiteral("文件夹") : QStringLiteral("文件")));
            lines.append(QStringLiteral("大小：%1")
                             .arg(entry.isDir ? QStringLiteral("—")
                                              : QStringLiteral("%1 字节").arg(entry.size)));
            lines.append(QStringLiteral("修改时间：%1").arg(formatDateTime(entry.modified)));
            lines.append(QStringLiteral("属性：%1").arg(describeFileAttributes(entry.path)));
            return lines.join(QLatin1Char('\n'));
        };

        const QString text = QStringLiteral("相对路径：%1\n比较结果：%2\n\n【左侧】\n%3\n\n【右侧】\n%4")
                                 .arg(relativePathForNode(node), entryStatusName(node->status),
                                      describe(node->left), describe(node->right));
        QMessageBox::information(this, QStringLiteral("属性"), text);
        return;
    }

    int files = 0;
    int dirs = 0;
    int bothSides = 0;
    int leftOnly = 0;
    int rightOnly = 0;
    qint64 leftBytes = 0;
    qint64 rightBytes = 0;
    QStringList names;
    for (const QString &path : snapshot.paths) {
        const FolderNode *node = m_nodeByPath.value(path);
        if (!node)
            continue;
        if (names.size() < 15)
            names.append(path);
        if (node->left.exists && !node->left.isDir)
            leftBytes += node->left.size;
        if (node->right.exists && !node->right.isDir)
            rightBytes += node->right.size;
        if ((node->left.exists && node->left.isDir) || (node->right.exists && node->right.isDir))
            ++dirs;
        else
            ++files;
        if (node->left.exists && node->right.exists)
            ++bothSides;
        else if (node->left.exists)
            ++leftOnly;
        else
            ++rightOnly;
    }

    QString text = QStringLiteral("选中 %1 项\n文件夹 %2 个，文件 %3 个\n两侧都有 %4 项，"
                                  "仅左侧 %5 项，仅右侧 %6 项\n左侧合计 %7\n右侧合计 %8\n\n%9")
                       .arg(snapshot.paths.size())
                       .arg(dirs)
                       .arg(files)
                       .arg(bothSides)
                       .arg(leftOnly)
                       .arg(rightOnly)
                       .arg(formatBytesExact(leftBytes), formatBytesExact(rightBytes),
                            names.join(QLatin1Char('\n')));
    QMessageBox::information(this, QStringLiteral("属性"), text);
}

void FolderComparePage::showIgnoredPathsDialog()
{
    if (m_ignoredPaths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("已忽略项"),
                                 QStringLiteral("当前没有被忽略的条目。"));
        return;
    }

    QStringList paths;
    paths.reserve(m_ignoredPaths.size());
    for (const QString &path : m_ignoredPaths)
        paths.append(path);
    std::sort(paths.begin(), paths.end());

    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("已忽略项"));
    box.setIcon(QMessageBox::Information);
    box.setText(QStringLiteral("已忽略 %1 项（隐藏但仍参与比较）：").arg(paths.size()));
    box.setDetailedText(paths.join(QLatin1Char('\n')));
    QPushButton *restoreButton = box.addButton(QStringLiteral("全部恢复"), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Close);
    box.exec();

    if (box.clickedButton() == restoreButton) {
        m_ignoredPaths.clear();
        rebuildModels();
        emit stateChanged();
    }
}
