#include "pathbar.h"

#include "icons.h"

#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QToolButton>

PathBar::PathBar(Mode mode, QWidget *parent)
    : QWidget(parent)
    , m_mode(mode)
{
    setObjectName(QStringLiteral("pathBar"));

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(2, 1, 2, 1);
    layout->setSpacing(1);

    m_combo = new QComboBox(this);
    m_combo->setEditable(true);
    m_combo->setInsertPolicy(QComboBox::NoInsert);
    m_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_combo->setMinimumWidth(80);
    m_combo->setMaxVisibleItems(14);
    m_combo->lineEdit()->setPlaceholderText(
        mode == Mode::Folder ? QStringLiteral("选择文件夹…") : QStringLiteral("选择文件…"));
    layout->addWidget(m_combo, 1);

    auto *dropButton = new QToolButton(this);
    dropButton->setAutoRaise(true);
    dropButton->setIcon(makeIcon(IconKind::ArrowDown));
    dropButton->setIconSize(QSize(12, 12));
    dropButton->setFixedSize(15, 22);
    dropButton->setToolTip(QStringLiteral("最近使用的路径"));
    layout->addWidget(dropButton);
    connect(dropButton, &QToolButton::clicked, m_combo, &QComboBox::showPopup);

    auto makeButton = [this, layout](IconKind icon, const QString &tip) {
        auto *button = new QToolButton(this);
        button->setAutoRaise(true);
        button->setIcon(makeIcon(icon));
        button->setIconSize(QSize(16, 16));
        button->setFixedSize(22, 22);
        button->setToolTip(tip);
        layout->addWidget(button);
        return button;
    };

    m_upButton = makeButton(IconKind::UpDir, QStringLiteral("上一级"));
    m_browseButton = makeButton(IconKind::Browse, QStringLiteral("浏览…"));
    m_refreshButton = makeButton(IconKind::Refresh, QStringLiteral("刷新"));

    connect(m_combo->lineEdit(), &QLineEdit::returnPressed, this, &PathBar::activateCurrentText);
    connect(m_combo, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        if (index < 0)
            return;
        const QString path = m_combo->itemText(index);
        if (!path.isEmpty())
            emit pathActivated(path);
    });
    connect(m_upButton, &QToolButton::clicked, this, &PathBar::upRequested);
    connect(m_browseButton, &QToolButton::clicked, this, &PathBar::browseRequested);
    connect(m_refreshButton, &QToolButton::clicked, this, &PathBar::refreshRequested);
}

void PathBar::setPath(const QString &path)
{
    if (m_combo->currentText() == path)
        return;

    m_combo->blockSignals(true);
    m_combo->setEditText(path);
    if (!path.isEmpty()) {
        const QSignalBlocker blocker(m_combo);
        if (m_combo->findText(path) < 0)
            m_combo->insertItem(0, path);
        m_combo->setCurrentIndex(m_combo->findText(path));
        m_combo->setEditText(path);
    }
    m_combo->blockSignals(false);
    m_combo->lineEdit()->setCursorPosition(m_combo->lineEdit()->text().size());
}

QString PathBar::path() const
{
    return m_combo->currentText().trimmed();
}

void PathBar::setPlaceholderText(const QString &text)
{
    m_combo->lineEdit()->setPlaceholderText(text);
}

void PathBar::setEnabledControls(bool enabled)
{
    m_upButton->setEnabled(enabled);
    m_browseButton->setEnabled(enabled);
    m_refreshButton->setEnabled(enabled);
}

void PathBar::activateCurrentText()
{
    QString path = m_combo->currentText().trimmed();
    if (path.isEmpty())
        return;

    path = QDir::fromNativeSeparators(path);
    emit pathActivated(path);
}
