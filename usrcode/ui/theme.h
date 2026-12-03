#ifndef THEME_H
#define THEME_H

#include <QColor>
#include <QString>

/* 暖色新中式：色值原样继承 usrcode/ui/ui_theme.h */
#define COLOR_BG        0xFDF6EC
#define COLOR_CARD      0xFFFFFF
#define COLOR_ROW       0xFFF9F0
#define COLOR_TEXT      0x5B4636
#define COLOR_TEXT_DIM  0xA67C52
#define COLOR_SIDEBAR   0xF7E4C7
#define COLOR_ACCENT    0xE08C2E
#define COLOR_SW_OFF    0xCDBBA6
#define COLOR_SW_ON     0x4CAF50
#define COLOR_LATTICE   0xF3E6D2
#define COLOR_BLUE      0x3498DB

static inline QColor themeColor(unsigned int rgb, int alpha = 255)
{
    return QColor((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, alpha);
}

static inline const char *theme_qss(void)
{
    return
        "QWidget#root { background: #FDF6EC; }"
        "QLabel#clock  { color: #5B4636; }"
        "QLabel#date   { color: #A67C52; font-size: 18px; }"
        "QLabel#tag    { color: #5B4636; font-size: 20px;"
        "                background: #F7E4C7; border-radius: 22px; }"
        "QLabel#h1     { color: #E08C2E; font-size: 22px; }"
        "QLabel#dim    { color: #A67C52; font-size: 18px; }"
        "QLabel#state  { color: #A67C52; font-size: 20px; }";
}

#endif /* THEME_H */
