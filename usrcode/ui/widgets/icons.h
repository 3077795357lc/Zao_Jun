#ifndef ICONS_H
#define ICONS_H

#include <QColor>
#include <QRectF>

class QPainter;

/* 用 QPainter 画矢量图标，不依赖字体字形（避免板端缺字形变方块） */
enum class IconKind {
    Home,
    Gear,
    List,
    Camera,
    Music,
    Clock,
    Sun,
    Snow,
    /* 音频页媒体控制 */
    Play,
    Pause,
    Prev,
    Next,
    VolDown,
    VolUp
};

void drawIcon(QPainter &p, IconKind kind, const QRectF &rect, const QColor &color);

#endif /* ICONS_H */
