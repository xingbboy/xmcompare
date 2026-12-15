#include "icons.h"

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>

#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

const QColor kBlue(0x15, 0x65, 0xc0);
const QColor kGreen(0x2e, 0x7d, 0x32);
const QColor kRed(0xc6, 0x28, 0x28);
const QColor kAmber(0xef, 0x6c, 0x00);
const QColor kPurple(0x6a, 0x1b, 0x9a);
const QColor kGray(0x54, 0x60, 0x6d);
const QColor kSteel(0x78, 0x90, 0x9c);
const QColor kYellow(0xf9, 0xa8, 0x25);

void drawPage(QPainter &p, const QRectF &r, const QColor &line = kSteel, bool lines = false)
{
    QPainterPath path;
    path.moveTo(r.left(), r.top());
    path.lineTo(r.right() - 5.0, r.top());
    path.lineTo(r.right(), r.top() + 5.0);
    path.lineTo(r.right(), r.bottom());
    path.lineTo(r.left(), r.bottom());
    path.closeSubpath();

    p.setPen(QPen(line, 1.2));
    p.setBrush(QColor(0xff, 0xff, 0xff));
    p.drawPath(path);
    p.setPen(QPen(line, 1.0));
    p.drawLine(QPointF(r.right() - 5.0, r.top()), QPointF(r.right() - 5.0, r.top() + 5.0));
    p.drawLine(QPointF(r.right() - 5.0, r.top() + 5.0), QPointF(r.right(), r.top() + 5.0));

    if (lines) {
        p.setPen(QPen(QColor(0x90, 0xa4, 0xae), 1.0));
        const qreal top = r.top() + 8.0;
        for (int i = 0; i < 3; ++i) {
            p.drawLine(QPointF(r.left() + 2.5, top + i * 4.0),
                       QPointF(r.right() - 2.5, top + i * 4.0));
        }
    }
}

void drawFolder(QPainter &p, const QRectF &r, const QColor &fill = kYellow)
{
    QPainterPath path;
    path.moveTo(r.left(), r.top() + 3.0);
    path.lineTo(r.left() + r.width() * 0.42, r.top() + 3.0);
    path.lineTo(r.left() + r.width() * 0.52, r.top() + 6.5);
    path.lineTo(r.right(), r.top() + 6.5);
    path.lineTo(r.right(), r.bottom() - 1.0);
    path.lineTo(r.left(), r.bottom() - 1.0);
    path.closeSubpath();
    p.setPen(QPen(fill.darker(135), 1.2));
    p.setBrush(fill);
    p.drawPath(path);

    QPainterPath top;
    top.moveTo(r.left(), r.top() + 9.0);
    top.lineTo(r.right(), r.top() + 9.0);
    top.lineTo(r.right(), r.bottom() - 1.0);
    top.lineTo(r.left(), r.bottom() - 1.0);
    top.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(fill.lighter(112));
    p.drawPath(top);
}

void arrowHead(QPainter &p, const QPointF &tip, const QColor &color, qreal size = 6.0)
{
    p.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawLine(tip, QPointF(tip.x() - size * 0.65, tip.y() - size * 0.65));
    p.drawLine(tip, QPointF(tip.x() - size * 0.65, tip.y() + size * 0.65));
}

// 任意方向的箭头：从 from 画到 tip，箭头尖端在 tip。
void drawArrowToward(QPainter &p, const QPointF &from, const QPointF &tip, const QColor &color,
                     qreal width = 2.2, qreal head = 5.2)
{
    p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawLine(from, tip);

    const QPointF delta = tip - from;
    const qreal length = std::hypot(delta.x(), delta.y());
    if (length < 0.001)
        return;
    const QPointF unit(delta.x() / length, delta.y() / length);
    const QPointF normal(-unit.y(), unit.x());
    p.drawLine(tip, tip - unit * head + normal * head * 0.62);
    p.drawLine(tip, tip - unit * head - normal * head * 0.62);
}

void drawCheck(QPainter &p, const QPointF &center, qreal radius, const QColor &color)
{
    p.setPen(QPen(color, 1.5));
    p.setBrush(QColor(0xff, 0xff, 0xff));
    p.drawEllipse(center, radius, radius);
    QPainterPath check;
    check.moveTo(center.x() - radius * 0.48, center.y() + radius * 0.02);
    check.lineTo(center.x() - radius * 0.12, center.y() + radius * 0.38);
    check.lineTo(center.x() + radius * 0.5, center.y() - radius * 0.36);
    p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(check);
}

void drawStar(QPainter &p, const QPointF &c, qreal outer, qreal inner, const QColor &color)
{
    QPolygonF star;
    for (int i = 0; i < 10; ++i) {
        const qreal angle = -M_PI / 2.0 + i * M_PI / 5.0;
        const qreal radius = (i % 2 == 0) ? outer : inner;
        star << QPointF(c.x() + std::cos(angle) * radius, c.y() + std::sin(angle) * radius);
    }
    p.setPen(QPen(color.darker(125), 1.0));
    p.setBrush(color);
    p.drawPolygon(star);
}

void drawGear(QPainter &p, const QPointF &c, qreal r, const QColor &color)
{
    p.setPen(QPen(color.darker(115), 2.4));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, r * 0.62, r * 0.62);
    p.setPen(QPen(color.darker(115), 2.0, Qt::SolidLine, Qt::RoundCap));
    for (int i = 0; i < 8; ++i) {
        const qreal a = i * M_PI / 4.0;
        p.drawLine(QPointF(c.x() + std::cos(a) * r * 0.72, c.y() + std::sin(a) * r * 0.72),
                   QPointF(c.x() + std::cos(a) * r, c.y() + std::sin(a) * r));
    }
    p.setBrush(QColor(0xff, 0xff, 0xff));
    p.setPen(QPen(color, 1.0));
    p.drawEllipse(c, r * 0.22, r * 0.22);
}

void drawTwoPages(QPainter &p, const QRectF &base)
{
    drawPage(p, QRectF(base.left() - 1.0, base.top() + 3.0, base.width() - 2.0, base.height() - 2.0),
             QColor(0x9e, 0x9e, 0x9e), false);
    drawPage(p, QRectF(base.left() + 3.0, base.top(), base.width() - 2.0, base.height() - 2.0),
             kSteel, false);
}

QIcon buildIcon(IconKind kind)
{
    constexpr int kSize = 64;
    QPixmap pm(kSize, kSize);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.scale(kSize / 32.0, kSize / 32.0);

    switch (kind) {
    case IconKind::App: {
        drawFolder(p, QRectF(3.0, 7.0, 15.0, 12.0), QColor(0xfb, 0xc0, 0x2e));
        drawPage(p, QRectF(13.0, 5.0, 13.0, 17.0), kSteel, true);
        drawCheck(p, QPointF(23.0, 23.0), 5.4, kGreen);
        break;
    }
    case IconKind::Home: {
        QPainterPath roof;
        roof.moveTo(3.5, 15.0);
        roof.lineTo(16.0, 3.8);
        roof.lineTo(28.5, 15.0);
        roof.closeSubpath();
        p.setPen(QPen(QColor(0x1b, 0x5e, 0x20), 1.2));
        p.setBrush(QColor(0x43, 0xa0, 0x47));
        p.drawPath(roof);

        p.setPen(QPen(QColor(0x15, 0x65, 0xc0), 1.3));
        p.setBrush(QColor(0xf4, 0xf9, 0xff));
        p.drawRect(QRectF(7.0, 14.0, 18.0, 14.0));
        p.setPen(QPen(QColor(0x15, 0x65, 0xc0), 1.1));
        p.setBrush(QColor(0xcf, 0xe3, 0xf7));
        p.drawRect(QRectF(13.5, 20.0, 5.0, 8.0));
        break;
    }
    case IconKind::All: {
        const QColor colors[4] = {kBlue, kGreen, kAmber, kRed};
        for (int i = 0; i < 4; ++i) {
            p.setPen(Qt::NoPen);
            p.setBrush(colors[i]);
            p.drawRoundedRect(QRectF(4.0 + (i % 2) * 13.0, 4.5 + (i / 2) * 13.0, 10.5, 10.5), 2.0, 2.0);
        }
        break;
    }
    case IconKind::Diff: {
        drawTwoPages(p, QRectF(5.0, 4.0, 19.0, 23.0));
        p.setPen(QPen(kRed, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(17.5, 16.0), QPointF(25.5, 16.0));
        p.drawLine(QPointF(21.5, 12.0), QPointF(21.5, 20.0));
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.setPen(QPen(kRed, 1.0));
        p.drawEllipse(QPointF(22.0, 23.0), 5.5, 5.5);
        p.setPen(QPen(kRed, 1.6));
        p.drawLine(QPointF(20.0, 21.0), QPointF(24.0, 25.0));
        p.drawLine(QPointF(24.0, 21.0), QPointF(20.0, 25.0));
        break;
    }
    case IconKind::Same: {
        drawTwoPages(p, QRectF(5.0, 4.0, 19.0, 23.0));
        drawCheck(p, QPointF(23.0, 23.0), 6.0, kGreen);
        break;
    }
    case IconKind::Newer: {
        drawPage(p, QRectF(4.0, 4.0, 16.0, 22.0), kSteel, true);
        p.setPen(QPen(kGreen, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(24.0, 24.0), QPointF(24.0, 10.0));
        arrowHead(p, QPointF(24.0, 9.0), kGreen, 7.0);
        break;
    }
    case IconKind::Older: {
        drawPage(p, QRectF(4.0, 4.0, 16.0, 22.0), kSteel, true);
        p.setPen(QPen(kAmber, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(24.0, 8.0), QPointF(24.0, 22.0));
        arrowHead(p, QPointF(24.0, 23.0), kAmber, 7.0);
        break;
    }
    case IconKind::Filter: {
        QPainterPath funnel;
        funnel.moveTo(4.0, 5.0);
        funnel.lineTo(28.0, 5.0);
        funnel.lineTo(19.0, 16.0);
        funnel.lineTo(19.0, 27.0);
        funnel.lineTo(13.0, 24.5);
        funnel.lineTo(13.0, 16.0);
        funnel.closeSubpath();
        p.setPen(QPen(kBlue.darker(120), 1.2));
        p.setBrush(QColor(0x64, 0xb5, 0xf6));
        p.drawPath(funnel);
        break;
    }
    case IconKind::FilterOff: {
        QPainterPath funnel;
        funnel.moveTo(5.0, 6.0);
        funnel.lineTo(27.0, 6.0);
        funnel.lineTo(19.0, 16.0);
        funnel.lineTo(19.0, 26.0);
        funnel.lineTo(13.0, 24.0);
        funnel.lineTo(13.0, 16.0);
        funnel.closeSubpath();
        p.setPen(QPen(QColor(0x90, 0x96, 0x9d), 1.2));
        p.setBrush(QColor(0xcf, 0xd3, 0xd8));
        p.drawPath(funnel);
        p.setPen(QPen(kRed, 2.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(6.0, 25.0), QPointF(26.0, 5.0));
        break;
    }
    case IconKind::Rules: {
        drawGear(p, QPointF(16.0, 16.0), 12.0, QColor(0x60, 0x7d, 0x8b));
        break;
    }
    case IconKind::Copy: {
        drawPage(p, QRectF(3.5, 3.5, 15.0, 19.0), QColor(0x9e, 0x9e, 0x9e));
        drawPage(p, QRectF(8.0, 7.0, 15.0, 19.0), kSteel);
        p.setPen(QPen(kGreen, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(9.0, 24.0), QPointF(26.0, 24.0));
        arrowHead(p, QPointF(27.0, 24.0), kGreen, 6.0);
        break;
    }
    case IconKind::Expand: {
        p.setPen(QPen(QColor(0x90, 0x96, 0x9d), 1.2));
        p.setBrush(QColor(0xfa, 0xfb, 0xfc));
        p.drawRoundedRect(QRectF(9.0, 9.0, 14.0, 14.0), 2.0, 2.0);
        p.setPen(QPen(kGreen, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(12.0, 12.0), QPointF(6.0, 6.0));
        arrowHead(p, QPointF(5.0, 5.0), kGreen, 6.0);
        p.drawLine(QPointF(20.0, 20.0), QPointF(26.0, 26.0));
        arrowHead(p, QPointF(27.0, 27.0), kGreen, 6.0);
        break;
    }
    case IconKind::Collapse: {
        p.setPen(QPen(QColor(0x90, 0x96, 0x9d), 1.2));
        p.setBrush(QColor(0xfa, 0xfb, 0xfc));
        p.drawRoundedRect(QRectF(9.0, 9.0, 14.0, 14.0), 2.0, 2.0);
        p.setPen(QPen(kBlue, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(6.0, 6.0), QPointF(12.0, 12.0));
        arrowHead(p, QPointF(13.0, 13.0), kBlue, 6.0);
        p.drawLine(QPointF(26.0, 26.0), QPointF(20.0, 20.0));
        arrowHead(p, QPointF(19.0, 19.0), kBlue, 6.0);
        break;
    }
    case IconKind::Select: {
        p.setPen(QPen(QColor(0xb9, 0xc0, 0xc8), 1.2));
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.drawRoundedRect(QRectF(4.0, 5.0, 9.0, 9.0), 1.5, 1.5);
        p.drawRoundedRect(QRectF(4.0, 18.0, 9.0, 9.0), 1.5, 1.5);
        p.setPen(QPen(kGreen, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath check;
        check.moveTo(5.5, 9.5);
        check.lineTo(8.0, 12.0);
        check.lineTo(12.0, 6.5);
        p.drawPath(check);
        p.setPen(QPen(QColor(0x90, 0xa4, 0xae), 1.5));
        p.drawLine(QPointF(16.0, 8.5), QPointF(28.0, 8.5));
        p.drawLine(QPointF(16.0, 12.0), QPointF(25.0, 12.0));
        p.drawLine(QPointF(16.0, 21.0), QPointF(28.0, 21.0));
        p.drawLine(QPointF(16.0, 24.5), QPointF(24.0, 24.5));
        break;
    }
    case IconKind::File: {
        drawPage(p, QRectF(7.0, 3.5, 18.0, 25.0), kSteel, true);
        p.setPen(QPen(QColor(0x64, 0xb5, 0xf6), 1.4));
        p.drawLine(QPointF(10.0, 12.0), QPointF(22.0, 12.0));
        p.drawLine(QPointF(10.0, 16.0), QPointF(22.0, 16.0));
        p.drawLine(QPointF(10.0, 20.0), QPointF(18.0, 20.0));
        break;
    }
    case IconKind::Refresh:
    case IconKind::Reload: {
        if (kind == IconKind::Reload)
            drawPage(p, QRectF(5.0, 4.0, 14.0, 20.0), kSteel, true);
        p.setPen(QPen(kGreen, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(15.0, 9.0, 15.0, 15.0), 35 * 16, 285 * 16);
        arrowHead(p, QPointF(20.0, 9.5), kGreen, 6.0);
        break;
    }
    case IconKind::Session: {
        p.setPen(QPen(QColor(0x7a, 0x86, 0x92), 1.2));
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.drawRoundedRect(QRectF(3.0, 5.0, 26.0, 22.0), 2.0, 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x64, 0x8c, 0xbe));
        p.drawRect(QRectF(4.0, 6.0, 24.0, 4.5));
        p.setPen(QPen(QColor(0x90, 0xa4, 0xae), 1.2));
        p.setBrush(QColor(0xf5, 0xf8, 0xfb));
        p.drawRect(QRectF(6.0, 13.0, 9.0, 11.0));
        p.drawRect(QRectF(17.0, 13.0, 9.0, 11.0));
        break;
    }
    case IconKind::PrevSection: {
        drawPage(p, QRectF(6.0, 4.0, 17.0, 24.0), kSteel, true);
        p.setPen(QPen(kBlue, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(24.0, 21.0), QPointF(24.0, 10.0));
        arrowHead(p, QPointF(24.0, 9.0), kBlue, 7.0);
        break;
    }
    case IconKind::NextSection: {
        drawPage(p, QRectF(6.0, 4.0, 17.0, 24.0), kSteel, true);
        p.setPen(QPen(kBlue, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(24.0, 11.0), QPointF(24.0, 22.0));
        arrowHead(p, QPointF(24.0, 23.0), kBlue, 7.0);
        break;
    }
    case IconKind::Swap: {
        p.setPen(QPen(kBlue, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(4.0, 11.0), QPointF(27.0, 11.0));
        arrowHead(p, QPointF(28.0, 11.0), kBlue, 6.5);
        p.setPen(QPen(kRed, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(28.0, 21.0), QPointF(5.0, 21.0));
        arrowHead(p, QPointF(4.0, 21.0), kRed, 6.5);
        break;
    }
    case IconKind::Format: {
        QFont font = p.font();
        font.setPixelSize(19);
        font.setBold(true);
        p.setFont(font);
        p.setPen(QPen(kBlue, 1.0));
        p.drawText(QRectF(3.0, 2.0, 26.0, 24.0), Qt::AlignCenter, QStringLiteral("A"));
        p.setPen(QPen(kAmber, 1.8));
        p.drawLine(QPointF(7.0, 26.0), QPointF(25.0, 26.0));
        break;
    }
    case IconKind::Edit: {
        p.setPen(QPen(QColor(0x5d, 0x40, 0x37), 1.2));
        p.setBrush(QColor(0xff, 0xcc, 0x80));
        QPolygonF pencil;
        pencil << QPointF(5.0, 27.0) << QPointF(7.0, 20.0)
               << QPointF(22.0, 5.0) << QPointF(27.0, 10.0)
               << QPointF(12.0, 25.0);
        p.drawPolygon(pencil);
        p.setPen(QPen(QColor(0xef, 0x6c, 0x00), 1.4));
        p.drawLine(QPointF(7.5, 20.0), QPointF(12.0, 24.5));
        break;
    }
    case IconKind::Save: {
        p.setPen(QPen(kBlue, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(QColor(0xf2, 0xf7, 0xfc));
        QPolygonF body;
        body << QPointF(6.0, 4.0) << QPointF(23.0, 4.0) << QPointF(28.0, 9.0)
             << QPointF(28.0, 28.0) << QPointF(6.0, 28.0);
        p.drawPolygon(body);
        p.setPen(QPen(kSteel, 1.2));
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.drawRect(QRectF(10.0, 4.5, 12.0, 8.0));
        p.setBrush(QColor(0xd6, 0xe6, 0xf5));
        p.drawRect(QRectF(10.0, 18.0, 14.0, 10.0));
        break;
    }
    case IconKind::Partial: {
        drawPage(p, QRectF(7.0, 3.5, 18.0, 25.0), kSteel, false);
        p.setPen(QPen(kPurple, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(10.0, 7.0), QPointF(8.0, 7.0));
        p.drawLine(QPointF(8.0, 7.0), QPointF(8.0, 25.0));
        p.drawLine(QPointF(8.0, 25.0), QPointF(10.0, 25.0));
        p.drawLine(QPointF(22.0, 7.0), QPointF(24.0, 7.0));
        p.drawLine(QPointF(24.0, 7.0), QPointF(24.0, 25.0));
        p.drawLine(QPointF(24.0, 25.0), QPointF(22.0, 25.0));
        p.setPen(QPen(kPurple, 1.4, Qt::DotLine));
        p.drawLine(QPointF(12.0, 16.0), QPointF(20.0, 16.0));
        break;
    }
    case IconKind::Minor: {
        drawStar(p, QPointF(16.0, 16.0), 12.0, 5.2, kYellow);
        break;
    }
    case IconKind::UpDown: {
        p.setPen(QPen(kGreen, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(11.0, 24.0), QPointF(11.0, 8.0));
        arrowHead(p, QPointF(11.0, 7.0), kGreen, 6.5);
        p.setPen(QPen(kRed, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(21.0, 8.0), QPointF(21.0, 24.0));
        arrowHead(p, QPointF(21.0, 25.0), kRed, 6.5);
        break;
    }
    case IconKind::Folder: {
        drawFolder(p, QRectF(2.5, 6.0, 27.0, 21.0));
        break;
    }
    case IconKind::FolderOrphan: {
        drawFolder(p, QRectF(2.5, 6.0, 27.0, 21.0), QColor(0x9b, 0x2f, 0xd6));
        break;
    }
    case IconKind::TextFile: {
        drawPage(p, QRectF(6.0, 3.0, 20.0, 26.0), kSteel, false);
        p.setPen(QPen(QColor(0x64, 0xb5, 0xf6), 1.5));
        for (int i = 0; i < 4; ++i)
            p.drawLine(QPointF(10.0, 10.0 + i * 4.0), QPointF(22.0, 10.0 + i * 4.0));
        break;
    }
    case IconKind::CompareFolder: {
        drawFolder(p, QRectF(1.5, 6.0, 12.0, 10.0), QColor(0xfb, 0xc0, 0x2e));
        drawFolder(p, QRectF(1.5, 18.0, 12.0, 10.0), QColor(0xfb, 0xc0, 0x2e));
        p.setPen(QPen(kBlue, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(16.0, 11.0), QPointF(28.0, 11.0));
        arrowHead(p, QPointF(29.0, 11.0), kBlue, 5.5);
        p.drawLine(QPointF(16.0, 23.0), QPointF(28.0, 23.0));
        arrowHead(p, QPointF(29.0, 23.0), kBlue, 5.5);
        break;
    }
    case IconKind::CompareText: {
        drawPage(p, QRectF(2.0, 6.0, 12.0, 18.0), kSteel, true);
        drawPage(p, QRectF(12.0, 8.0, 12.0, 18.0), kSteel, true);
        p.setPen(QPen(kBlue, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(22.0, 23.0), QPointF(29.0, 23.0));
        arrowHead(p, QPointF(30.0, 23.0), kBlue, 5.0);
        break;
    }
    case IconKind::Check: {
        drawCheck(p, QPointF(16.0, 16.0), 12.0, kGreen);
        break;
    }
    case IconKind::Info: {
        p.setPen(QPen(kBlue.darker(120), 1.2));
        p.setBrush(kBlue);
        p.drawEllipse(QPointF(16.0, 16.0), 12.5, 12.5);
        QFont font = p.font();
        font.setPixelSize(17);
        font.setBold(true);
        p.setFont(font);
        p.setPen(QPen(Qt::white, 1.0));
        p.drawText(QRectF(4.0, 3.0, 24.0, 26.0), Qt::AlignCenter, QStringLiteral("i"));
        break;
    }
    case IconKind::Browse: {
        drawFolder(p, QRectF(2.0, 6.0, 22.0, 18.0));
        p.setPen(QPen(kBlue, 2.0));
        p.setBrush(QColor(0xf5, 0xf9, 0xff));
        p.drawEllipse(QPointF(23.0, 21.0), 6.0, 6.0);
        p.drawLine(QPointF(27.5, 25.5), QPointF(31.0, 29.0));
        break;
    }
    case IconKind::UpDir: {
        drawFolder(p, QRectF(3.0, 7.0, 21.0, 17.0));
        p.setPen(QPen(kBlue, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(25.0, 28.0), QPointF(25.0, 16.0));
        arrowHead(p, QPointF(25.0, 15.0), kBlue, 6.0);
        break;
    }
    case IconKind::Add: {
        p.setPen(QPen(kGreen.darker(120), 1.2));
        p.setBrush(QColor(0xa5, 0xd6, 0xa7));
        p.drawEllipse(QPointF(16.0, 16.0), 12.0, 12.0);
        p.setPen(QPen(kGreen.darker(150), 2.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(16.0, 9.0), QPointF(16.0, 23.0));
        p.drawLine(QPointF(9.0, 16.0), QPointF(23.0, 16.0));
        break;
    }
    case IconKind::Trash: {
        p.setPen(QPen(kGray, 1.3));
        p.setBrush(QColor(0xee, 0xf0, 0xf2));
        p.drawRoundedRect(QRectF(8.0, 9.0, 16.0, 19.0), 2.0, 2.0);
        p.drawLine(QPointF(5.0, 8.0), QPointF(27.0, 8.0));
        p.drawLine(QPointF(12.0, 5.0), QPointF(20.0, 5.0));
        p.setPen(QPen(QColor(0x9e, 0xa4, 0xaa), 1.2));
        p.drawLine(QPointF(13.0, 13.0), QPointF(13.0, 24.0));
        p.drawLine(QPointF(19.0, 13.0), QPointF(19.0, 24.0));
        break;
    }
    case IconKind::ArrowLeft: {
        p.setPen(QPen(kBlue, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(28.0, 16.0), QPointF(5.0, 16.0));
        arrowHead(p, QPointF(4.0, 16.0), kBlue, 8.0);
        break;
    }
    case IconKind::ArrowRight: {
        p.setPen(QPen(kBlue, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(4.0, 16.0), QPointF(27.0, 16.0));
        arrowHead(p, QPointF(28.0, 16.0), kBlue, 8.0);
        break;
    }
    case IconKind::ArrowDown: {
        p.setPen(QPen(QColor(0x55, 0x5c, 0x64), 2.0, Qt::SolidLine, Qt::RoundCap,
                      Qt::RoundJoin));
        p.drawLine(QPointF(9.0, 12.0), QPointF(16.0, 19.0));
        p.drawLine(QPointF(16.0, 19.0), QPointF(23.0, 12.0));
        break;
    }
    case IconKind::Binary: {
        drawPage(p, QRectF(6.0, 3.0, 20.0, 26.0), kSteel, false);
        QFont font = p.font();
        font.setPixelSize(10);
        font.setBold(true);
        p.setFont(font);
        p.setPen(QPen(kBlue, 1.0));
        p.drawText(QRectF(6.0, 8.0, 20.0, 14.0), Qt::AlignCenter, QStringLiteral("01"));
        break;
    }
    case IconKind::Sync: {
        p.setPen(QPen(kBlue, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(5.0, 7.0, 22.0, 18.0), 30 * 16, 140 * 16);
        arrowHead(p, QPointF(24.5, 8.5), kBlue, 6.0);
        p.setPen(QPen(kGreen, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(5.0, 7.0, 22.0, 18.0), 210 * 16, 140 * 16);
        arrowHead(p, QPointF(7.5, 23.5), kGreen, 6.0);
        break;
    }
    case IconKind::Stop: {
        p.setPen(QPen(kRed.darker(120), 1.2));
        p.setBrush(kRed);
        p.drawEllipse(QPointF(16.0, 16.0), 12.5, 12.5);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.drawRoundedRect(QRectF(10.0, 10.0, 12.0, 12.0), 1.5, 1.5);
        break;
    }
    case IconKind::Fold: {
        p.setPen(QPen(kBlue, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(5.0, 16.0), QPointF(27.0, 16.0));
        p.setBrush(kBlue);
        p.setPen(Qt::NoPen);
        QPolygonF upper;
        upper << QPointF(16.0, 4.5) << QPointF(10.5, 12.0) << QPointF(21.5, 12.0);
        p.drawPolygon(upper);
        QPolygonF lower;
        lower << QPointF(16.0, 27.5) << QPointF(10.5, 20.0) << QPointF(21.5, 20.0);
        p.drawPolygon(lower);
        break;
    }
    case IconKind::Unfold: {
        p.setPen(QPen(kGreen, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(5.0, 16.0), QPointF(27.0, 16.0));
        p.setBrush(kGreen);
        p.setPen(Qt::NoPen);
        QPolygonF upper;
        upper << QPointF(16.0, 3.5) << QPointF(10.5, 11.0) << QPointF(21.5, 11.0);
        p.drawPolygon(upper);
        QPolygonF lower;
        lower << QPointF(16.0, 28.5) << QPointF(10.5, 21.0) << QPointF(21.5, 21.0);
        p.drawPolygon(lower);
        break;
    }
    case IconKind::Bookmark: {
        QPainterPath ribbon;
        ribbon.moveTo(9.0, 4.0);
        ribbon.lineTo(23.0, 4.0);
        ribbon.lineTo(23.0, 28.0);
        ribbon.lineTo(16.0, 22.5);
        ribbon.lineTo(9.0, 28.0);
        ribbon.closeSubpath();
        p.setPen(QPen(kBlue.darker(120), 1.3));
        p.setBrush(QColor(0x64, 0xb5, 0xf6));
        p.drawPath(ribbon);
        break;
    }
    case IconKind::Merge: {
        drawPage(p, QRectF(2.0, 6.0, 11.0, 16.0), kSteel, true);
        drawPage(p, QRectF(2.0, 12.0, 11.0, 16.0), QColor(0x9e, 0x9e, 0x9e), false);
        p.setPen(QPen(kGreen, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(15.0, 10.0), QPointF(22.0, 16.0));
        p.drawLine(QPointF(15.0, 22.0), QPointF(22.0, 16.0));
        p.drawLine(QPointF(22.0, 16.0), QPointF(29.0, 16.0));
        break;
    }
    case IconKind::Settings: {
        drawGear(p, QPointF(16.0, 16.0), 12.0, kGray);
        break;
    }
    case IconKind::Pin: {
        p.setPen(QPen(kAmber.darker(130), 1.2));
        p.setBrush(kYellow);
        p.drawEllipse(QPointF(16.0, 9.0), 7.0, 7.0);
        p.setPen(QPen(kGray, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(16.0, 16.0), QPointF(16.0, 27.0));
        p.setPen(QPen(kAmber.darker(120), 1.1));
        p.drawLine(QPointF(11.0, 20.0), QPointF(21.0, 20.0));
        break;
    }
    case IconKind::Search: {
        p.setPen(QPen(kBlue, 2.0));
        p.setBrush(QColor(0xf5, 0xf9, 0xff));
        p.drawEllipse(QPointF(14.0, 14.0), 8.0, 8.0);
        p.drawLine(QPointF(20.0, 20.0), QPointF(28.0, 28.0));
        break;
    }
    case IconKind::CompareContent: {
        QFont font = p.font();
        font.setPixelSize(15);
        font.setBold(true);
        p.setFont(font);
        p.setPen(QPen(kGreen, 1.0));
        p.drawText(QRectF(1.0, 2.0, 14.0, 28.0), Qt::AlignCenter, QStringLiteral("="));
        p.setPen(QPen(kBlue, 1.0));
        p.drawText(QRectF(15.0, 2.0, 16.0, 28.0), Qt::AlignCenter, QStringLiteral("?"));
        break;
    }
    case IconKind::CopySide: {
        drawArrowToward(p, QPointF(4.0, 16.0), QPointF(28.0, 16.0), kYellow.darker(135), 2.6, 6.0);
        break;
    }
    case IconKind::MoveSide: {
        drawArrowToward(p, QPointF(4.0, 16.0), QPointF(28.0, 16.0), kRed, 2.6, 6.0);
        break;
    }
    case IconKind::CopyFolder: {
        drawFolder(p, QRectF(12.0, 15.0, 18.0, 14.0), kYellow);
        drawArrowToward(p, QPointF(17.0, 22.0), QPointF(5.0, 9.0), kYellow.darker(135), 2.2, 5.2);
        break;
    }
    case IconKind::MoveFolder: {
        drawFolder(p, QRectF(12.0, 15.0, 18.0, 14.0), QColor(0xf0, 0xd2, 0xd2));
        drawArrowToward(p, QPointF(17.0, 22.0), QPointF(5.0, 9.0), kRed, 2.2, 5.2);
        break;
    }
    case IconKind::Clock: {
        p.setPen(QPen(kSteel.darker(120), 1.6));
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.drawEllipse(QPointF(16.0, 16.0), 11.0, 11.0);
        p.setPen(QPen(kBlue, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(16.0, 16.0), QPointF(16.0, 8.5));
        p.drawLine(QPointF(16.0, 16.0), QPointF(22.0, 19.0));
        break;
    }
    case IconKind::NewFolder: {
        drawFolder(p, QRectF(1.5, 7.0, 22.0, 18.0));
        p.setPen(QPen(kGreen.darker(140), 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(24.0, 17.0), QPointF(24.0, 28.0));
        p.drawLine(QPointF(18.5, 22.5), QPointF(29.5, 22.5));
        break;
    }
    case IconKind::Remove: {
        p.setPen(QPen(kRed, 3.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(8.0, 8.0), QPointF(24.0, 24.0));
        p.drawLine(QPointF(24.0, 8.0), QPointF(8.0, 24.0));
        break;
    }
    case IconKind::Funnel: {
        QPolygonF funnel;
        funnel << QPointF(4.0, 6.0) << QPointF(28.0, 6.0) << QPointF(19.5, 16.5)
               << QPointF(19.5, 26.5) << QPointF(13.0, 23.0) << QPointF(13.0, 16.5);
        p.setPen(QPen(kSteel.darker(135), 1.4));
        p.setBrush(kSteel.lighter(140));
        p.drawPolygon(funnel);
        break;
    }
    case IconKind::CopySideLeft: {
        drawArrowToward(p, QPointF(28.0, 16.0), QPointF(4.0, 16.0), kYellow.darker(135), 2.6, 6.0);
        break;
    }
    case IconKind::CopyLineSide: {
        drawArrowToward(p, QPointF(4.0, 16.0), QPointF(28.0, 16.0), QColor(0x90, 0xb4, 0xd8),
                        2.0, 5.2);
        break;
    }
    case IconKind::CopyLineSideLeft: {
        drawArrowToward(p, QPointF(28.0, 16.0), QPointF(4.0, 16.0), QColor(0x90, 0xb4, 0xd8),
                        2.0, 5.2);
        break;
    }
    case IconKind::Scissors: {
        p.setPen(QPen(QColor(0x78, 0x90, 0x9c), 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(10.0, 6.0), QPointF(22.5, 20.0));
        p.drawLine(QPointF(22.0, 6.0), QPointF(9.5, 20.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(7.5, 25.0), 3.2, 3.2);
        p.drawEllipse(QPointF(24.5, 25.0), 3.2, 3.2);
        break;
    }
    case IconKind::Paste: {
        p.setPen(QPen(kSteel.darker(120), 1.4));
        p.setBrush(QColor(0xf7, 0xf2, 0xdf));
        p.drawRoundedRect(QRectF(6.0, 5.0, 20.0, 24.0), 2.0, 2.0);
        p.setPen(QPen(kSteel, 1.2));
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.drawRect(QRectF(10.0, 10.0, 12.0, 15.0));
        p.setPen(QPen(QColor(0x90, 0xa4, 0xae), 1.0));
        for (int i = 0; i < 3; ++i)
            p.drawLine(QPointF(12.0, 14.0 + i * 3.5), QPointF(20.0, 14.0 + i * 3.5));
        p.setPen(QPen(kSteel.darker(130), 1.2));
        p.setBrush(QColor(0xf2, 0xf2, 0xf2));
        p.drawRoundedRect(QRectF(11.0, 2.5, 10.0, 5.0), 1.0, 1.0);
        break;
    }
    case IconKind::CopyPages: {
        drawTwoPages(p, QRectF(6.0, 3.0, 18.0, 24.0));
        break;
    }
    case IconKind::FilterList: {
        // 列表 + 眼睛：表示“被过滤显示的条目”。
        drawPage(p, QRectF(3.0, 4.0, 20.0, 24.0), kSteel, false);
        p.setPen(QPen(QColor(0x60, 0x74, 0x80), 1.5));
        for (int i = 0; i < 3; ++i)
            p.drawLine(QPointF(7.0, 10.0 + i * 4.5), QPointF(19.0, 10.0 + i * 4.5));
        QPainterPath eye;
        eye.moveTo(15.5, 24.0);
        eye.quadTo(21.0, 28.5, 26.5, 24.0);
        eye.quadTo(21.0, 19.5, 15.5, 24.0);
        p.setPen(QPen(kBlue, 1.3));
        p.setBrush(QColor(0xff, 0xff, 0xff));
        p.drawPath(eye);
        p.setBrush(kBlue);
        p.drawEllipse(QPointF(21.0, 24.0), 1.9, 1.9);
        break;
    }
    }

    p.end();
    return QIcon(pm);
}

} // namespace

QIcon makeIcon(IconKind kind)
{
    static QHash<int, QIcon> cache;
    const int key = static_cast<int>(kind);
    auto it = cache.constFind(key);
    if (it != cache.constEnd())
        return it.value();
    const QIcon icon = buildIcon(kind);
    cache.insert(key, icon);
    return icon;
}
