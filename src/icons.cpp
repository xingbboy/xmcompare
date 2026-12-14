#include "icons.h"

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointF>
#include <QRectF>

#include <functional>

namespace {

constexpr qreal kAssetScale = 2.0; // 以 2 倍分辨率绘制，保证高 DPI 下清晰

QPixmap renderPixmap(int size, const std::function<void(QPainter &, const QRectF &)> &draw)
{
    QPixmap pixmap(QSize(qRound(size * kAssetScale), qRound(size * kAssetScale)));
    pixmap.setDevicePixelRatio(kAssetScale);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    draw(painter, QRectF(0, 0, size, size));
    painter.end();

    return pixmap;
}

void paintFolder(QPainter &painter, const QRectF &rect, const QColor &fill, const QColor &border)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal radius = qMax(1.0, w * 0.12);
    const qreal penWidth = qMax(1.0, w * 0.05);

    QPainterPath tab;
    tab.addRoundedRect(QRectF(rect.left() + w * 0.03, rect.top() + h * 0.05, w * 0.48, h * 0.30),
                       radius, radius);

    QPainterPath body;
    body.addRoundedRect(QRectF(rect.left() + w * 0.03, rect.top() + h * 0.22, w * 0.94, h * 0.70),
                        radius, radius);

    painter.setPen(QPen(border, penWidth));
    painter.setBrush(fill.darker(108));
    painter.drawPath(tab);
    painter.setBrush(fill);
    painter.drawPath(body);
}

void paintDocument(QPainter &painter, const QRectF &rect, const QColor &fill)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal fold = w * 0.30;
    const qreal penWidth = qMax(1.0, w * 0.05);

    QPainterPath page;
    page.moveTo(rect.left(), rect.top());
    page.lineTo(rect.right() - fold, rect.top());
    page.lineTo(rect.right(), rect.top() + fold);
    page.lineTo(rect.right(), rect.bottom());
    page.lineTo(rect.left(), rect.bottom());
    page.closeSubpath();

    painter.setPen(QPen(QColor(0x8C, 0x94, 0x9E), penWidth));
    painter.setBrush(fill);
    painter.drawPath(page);

    QPainterPath corner;
    corner.moveTo(rect.right() - fold, rect.top());
    corner.lineTo(rect.right() - fold, rect.top() + fold);
    corner.lineTo(rect.right(), rect.top() + fold);
    corner.closeSubpath();
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xDC, 0xE3, 0xEA));
    painter.drawPath(corner);

    painter.setPen(QPen(QColor(0x7F, 0xA8, 0xD4), qMax(1.0, h * 0.055)));
    const qreal left = rect.left() + w * 0.17;
    const qreal right = rect.right() - w * 0.17;
    for (int line = 1; line <= 4; ++line) {
        const qreal y = rect.top() + h * (0.24 + line * 0.14);
        const qreal lineRight = (line == 4) ? rect.right() - w * 0.42 : right;
        painter.drawLine(QPointF(left, y), QPointF(lineRight, y));
    }
}

} // namespace

namespace icons {

QIcon folder(int size)
{
    const QPixmap pixmap = renderPixmap(size, [](QPainter &painter, const QRectF &rect) {
        paintFolder(painter, rect.adjusted(rect.width() * 0.06, rect.height() * 0.12,
                                           -rect.width() * 0.02, -rect.height() * 0.10),
                    QColor(0xF2, 0xD2, 0x8C), QColor(0xB9, 0x90, 0x3F));
    });
    return QIcon(pixmap);
}

QIcon folderPair(int size)
{
    const QPixmap pixmap = renderPixmap(size, [](QPainter &painter, const QRectF &rect) {
        const qreal w = rect.width();
        const qreal h = rect.height();
        paintFolder(painter,
                    QRectF(rect.left() + w * 0.26, rect.top() + h * 0.03, w * 0.68, h * 0.64),
                    QColor(0xFB, 0xEF, 0xC9), QColor(0xC9, 0xA9, 0x61));
        paintFolder(painter,
                    QRectF(rect.left() + w * 0.04, rect.top() + h * 0.24, w * 0.68, h * 0.64),
                    QColor(0xF5, 0xD6, 0x90), QColor(0xB9, 0x90, 0x3F));
    });
    return QIcon(pixmap);
}

QIcon document(int size)
{
    const QPixmap pixmap = renderPixmap(size, [](QPainter &painter, const QRectF &rect) {
        paintDocument(painter,
                      rect.adjusted(rect.width() * 0.16, rect.height() * 0.08,
                                    -rect.width() * 0.16, -rect.height() * 0.08),
                      QColor(0xFF, 0xFF, 0xFF));
    });
    return QIcon(pixmap);
}

QIcon textPair(int size)
{
    const QPixmap pixmap = renderPixmap(size, [](QPainter &painter, const QRectF &rect) {
        const qreal w = rect.width();
        const qreal h = rect.height();
        paintDocument(painter,
                      QRectF(rect.left() + w * 0.30, rect.top() + h * 0.04, w * 0.56, h * 0.80),
                      QColor(0xFF, 0xFF, 0xFF));
        paintDocument(painter,
                      QRectF(rect.left() + w * 0.10, rect.top() + h * 0.18, w * 0.56, h * 0.80),
                      QColor(0xFF, 0xFF, 0xFF));
    });
    return QIcon(pixmap);
}

QIcon newSession(int size)
{
    const QPixmap pixmap = renderPixmap(size, [](QPainter &painter, const QRectF &rect) {
        const qreal w = rect.width();
        const qreal h = rect.height();
        paintFolder(painter,
                    QRectF(rect.left() + w * 0.04, rect.top() + h * 0.08, w * 0.86, h * 0.78),
                    QColor(0xDE, 0xEB, 0xD2), QColor(0x7D, 0x9E, 0x6B));

        const qreal badge = w * 0.36;
        const QRectF badgeRect(rect.right() - badge, rect.bottom() - badge, badge, badge);
        painter.setPen(QPen(QColor(0x4E, 0x7A, 0x3A), qMax(1.0, w * 0.04)));
        painter.setBrush(QColor(0x7F, 0xB4, 0x5B));
        painter.drawEllipse(badgeRect);

        const QPointF center = badgeRect.center();
        const qreal arm = badge * 0.26;
        painter.setPen(QPen(Qt::white, qMax(1.0, w * 0.08), Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(center.x() - arm, center.y()), QPointF(center.x() + arm, center.y()));
        painter.drawLine(QPointF(center.x(), center.y() - arm), QPointF(center.x(), center.y() + arm));
    });
    return QIcon(pixmap);
}

} // namespace icons
