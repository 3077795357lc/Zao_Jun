#include "icons.h"

#include <QPainter>
#include <QPainterPath>
#include <QtMath>

void drawIcon(QPainter &p, IconKind kind, const QRectF &rect, const QColor &color)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);

    const qreal cx = rect.center().x();
    const qreal cy = rect.center().y();
    const qreal r  = qMin(rect.width(), rect.height()) / 2.0;
    const qreal w  = qMax(2.0, r / 6.0);

    switch (kind) {
    case IconKind::Home: {
        QPainterPath roof;
        roof.moveTo(cx, cy - r);
        roof.lineTo(cx - r, cy - r * 0.1);
        roof.lineTo(cx + r, cy - r * 0.1);
        roof.closeSubpath();
        p.fillPath(roof, color);
        p.fillRect(QRectF(cx - r * 0.6, cy - r * 0.1, r * 1.2, r), color);
        break;
    }
    case IconKind::Gear: {
        p.setPen(QPen(color, w));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(cx, cy), r * 0.62, r * 0.62);
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * M_PI / 4.0;
            p.drawLine(QPointF(cx + qCos(a) * r * 0.72, cy + qSin(a) * r * 0.72),
                       QPointF(cx + qCos(a) * r,        cy + qSin(a) * r));
        }
        p.setBrush(color);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(cx, cy), r * 0.22, r * 0.22);
        break;
    }
    case IconKind::List: {
        p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap));
        for (int i = -1; i <= 1; ++i)
            p.drawLine(QPointF(cx - r, cy + i * r * 0.62), QPointF(cx + r, cy + i * r * 0.62));
        break;
    }
    case IconKind::Camera: {
        p.setPen(QPen(color, w));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(cx - r, cy - r * 0.78, r * 2, r * 1.56), w * 1.5, w * 1.5);
        p.drawEllipse(QPointF(cx, cy), r * 0.42, r * 0.42);
        break;
    }
    case IconKind::Music: {
        p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(cx - r * 0.35, cy + r * 0.45), QPointF(cx - r * 0.35, cy - r));
        p.drawLine(QPointF(cx - r * 0.35, cy - r), QPointF(cx + r, cy - r * 0.62));
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawEllipse(QPointF(cx - r * 0.55, cy + r * 0.55), r * 0.42, r * 0.34);
        break;
    }
    case IconKind::Clock: {
        p.setPen(QPen(color, w));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(cx, cy), r * 0.92, r * 0.92);
        p.drawLine(QPointF(cx, cy), QPointF(cx, cy - r * 0.5));
        p.drawLine(QPointF(cx, cy), QPointF(cx + r * 0.45, cy));
        break;
    }
    case IconKind::Sun: {
        p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * M_PI / 4.0;
            p.drawLine(QPointF(cx + qCos(a) * r * 0.55, cy + qSin(a) * r * 0.55),
                       QPointF(cx + qCos(a) * r,        cy + qSin(a) * r));
        }
        p.setBrush(color);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(cx, cy), r * 0.42, r * 0.42);
        break;
    }
    case IconKind::Snow: {
        p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 3; ++i) {
            const qreal a = i * M_PI / 3.0;
            p.drawLine(QPointF(cx - qCos(a) * r, cy - qSin(a) * r),
                       QPointF(cx + qCos(a) * r, cy + qSin(a) * r));
        }
        break;
    }

    /* ---------------- 音频页媒体控制 ---------------- */
    case IconKind::Play: {
        QPainterPath tri;
        tri.moveTo(cx - r * 0.55, cy - r * 0.9);
        tri.lineTo(cx - r * 0.55, cy + r * 0.9);
        tri.lineTo(cx + r * 0.95, cy);
        tri.closeSubpath();
        p.fillPath(tri, color);
        break;
    }
    case IconKind::Pause: {
        const qreal bw = r * 0.34;
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(cx - r * 0.62, cy - r * 0.85, bw, r * 1.7), bw * 0.4, bw * 0.4);
        p.drawRoundedRect(QRectF(cx + r * 0.28, cy - r * 0.85, bw, r * 1.7), bw * 0.4, bw * 0.4);
        break;
    }
    case IconKind::Prev: {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(cx - r * 0.95, cy - r * 0.85, r * 0.28, r * 1.7),
                          r * 0.1, r * 0.1);
        QPainterPath tri;
        tri.moveTo(cx + r * 0.85, cy - r * 0.85);
        tri.lineTo(cx + r * 0.85, cy + r * 0.85);
        tri.lineTo(cx - r * 0.5, cy);
        tri.closeSubpath();
        p.fillPath(tri, color);
        break;
    }
    case IconKind::Next: {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(cx + r * 0.67, cy - r * 0.85, r * 0.28, r * 1.7),
                          r * 0.1, r * 0.1);
        QPainterPath tri;
        tri.moveTo(cx - r * 0.85, cy - r * 0.85);
        tri.lineTo(cx - r * 0.85, cy + r * 0.85);
        tri.lineTo(cx + r * 0.5, cy);
        tri.closeSubpath();
        p.fillPath(tri, color);
        break;
    }
    case IconKind::VolDown:
    case IconKind::VolUp: {
        /* 喇叭本体 */
        QPainterPath spk;
        spk.moveTo(cx - r * 0.95, cy - r * 0.28);
        spk.lineTo(cx - r * 0.55, cy - r * 0.28);
        spk.lineTo(cx - r * 0.1,  cy - r * 0.75);
        spk.lineTo(cx - r * 0.1,  cy + r * 0.75);
        spk.lineTo(cx - r * 0.55, cy + r * 0.28);
        spk.lineTo(cx - r * 0.95, cy + r * 0.28);
        spk.closeSubpath();
        p.fillPath(spk, color);

        /* 右侧减号 / 加号 */
        p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap));
        const qreal sx = cx + r * 0.42;
        p.drawLine(QPointF(sx, cy), QPointF(sx + r * 0.52, cy));
        if (kind == IconKind::VolUp)
            p.drawLine(QPointF(sx + r * 0.26, cy - r * 0.26),
                       QPointF(sx + r * 0.26, cy + r * 0.26));
        break;
    }
    }

    p.restore();
}
