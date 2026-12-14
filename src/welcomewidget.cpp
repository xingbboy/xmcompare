#include "welcomewidget.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QPainter>
#include <QPen>
#include <QToolButton>
#include <QVBoxLayout>

#include "icons.h"

WelcomeWidget::WelcomeWidget(QWidget *parent)
    : QWidget(parent)
{
    setAcceptDrops(true);

    m_hintLabel = new QLabel(QStringLiteral("拖动文件夹或文件到此处\n或点击一个会话图标开始："), this);
    m_hintLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_hintLabel->setStyleSheet(QStringLiteral("color: #303030; background: transparent;"));
    QFont hintFont = m_hintLabel->font();
    hintFont.setPointSizeF(hintFont.pointSizeF() + 1.0);
    m_hintLabel->setFont(hintFont);

    QHBoxLayout *hintRow = new QHBoxLayout;
    hintRow->setContentsMargins(0, 0, 0, 0);
    hintRow->setSpacing(0);
    hintRow->addStretch(1);
    hintRow->addWidget(m_hintLabel);
    hintRow->addStretch(1);

    QHBoxLayout *shortcutRow = new QHBoxLayout;
    shortcutRow->setContentsMargins(0, 0, 0, 0);
    shortcutRow->setSpacing(24);
    shortcutRow->addStretch(1);
    shortcutRow->addWidget(createShortcut(CompareType::FolderCompare));
    shortcutRow->addWidget(createShortcut(CompareType::TextCompare));
    shortcutRow->addStretch(1);

    m_placeholderLabel = new QLabel(this);
    m_placeholderLabel->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
    m_placeholderLabel->setWordWrap(true);
    m_placeholderLabel->setStyleSheet(QStringLiteral("color: #6E6E6E; background: transparent;"));
    m_placeholderLabel->setVisible(false);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(0);
    layout->addStretch(5);
    layout->addLayout(hintRow);
    layout->addSpacing(32);
    layout->addLayout(shortcutRow);
    layout->addSpacing(16);
    layout->addWidget(m_placeholderLabel);
    layout->addStretch(4);
}

void WelcomeWidget::showPlaceholder(const QString &text)
{
    m_placeholderLabel->setText(text);
    m_placeholderLabel->setVisible(!text.isEmpty());
}

QToolButton *WelcomeWidget::createShortcut(CompareType type)
{
    QToolButton *button = new QToolButton(this);
    button->setText(compareTypeTitle(type));
    button->setIcon(type == CompareType::FolderCompare ? icons::folderPair(48) : icons::textPair(48));
    button->setIconSize(QSize(48, 48));
    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedSize(104, 88);
    button->setToolTip(compareTypeDescription(type));
    button->setStyleSheet(QStringLiteral(
        "QToolButton { border: 1px solid transparent; border-radius: 4px;"
        " background: transparent; padding: 4px; color: #1F1F1F; }"
        "QToolButton:hover { background: #E8F1FB; border-color: #C6DDF3; }"
        "QToolButton:pressed { background: #D3E6F8; }"));

    connect(button, &QToolButton::clicked, this, [this, type]() {
        emit shortcutActivated(type);
    });

    return button;
}

void WelcomeWidget::setDragActive(bool active)
{
    if (m_dragActive == active)
        return;

    m_dragActive = active;
    update();
}

void WelcomeWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.fillRect(rect(), m_dragActive ? QColor(0xEA, 0xF4, 0xFE) : QColor(0xF9, 0xF9, 0xF9));

    if (m_dragActive) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(0x4A, 0x90, 0xD9), 2, Qt::DashLine));
        painter.drawRect(rect().adjusted(8, 8, -9, -9));
    }
}

void WelcomeWidget::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        setDragActive(true);
        return;
    }
    event->ignore();
}

void WelcomeWidget::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void WelcomeWidget::dragLeaveEvent(QDragLeaveEvent *event)
{
    event->accept();
    setDragActive(false);
}

void WelcomeWidget::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        setDragActive(false);
        return;
    }

    const QList<QUrl> urls = event->mimeData()->urls();
    event->acceptProposedAction();
    setDragActive(false);
    emit pathsDropped(urls);
}
