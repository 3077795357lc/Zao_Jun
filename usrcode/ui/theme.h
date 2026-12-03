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

/* 玻璃控件统一色值：半透明白底 + 更亮的高光描边。
 * 控件放在浅色卡片上时靠描边区分，放在深色蒙版上时靠白底透出层次。 */
#define GLASS_FILL_A    178
#define GLASS_BORDER_A  222

/* 玻璃卡统一样式：半透明白底 + 高光描边。
 * 配合 Shell 的渐变背景，透上来的底色让卡片呈现磨砂质感。
 * 注意 QSS 的 rgba() 分量是 0-255 整数。 */
/* 注意：选择器必须带 objectName（QWidget#glassCard）。
 *  Qt 的样式表会向下继承给子控件，若只写 background:rgba(...)，
 *  卡片里的 QLabel / 自绘控件也会被套上同样的半透明白底，
 *  表现为文字后面一块块白色方块。 */
static inline QString glassStyleSheet(int radius = 24)
{
    return QString("QWidget#glassCard{background:rgba(255,255,255,182);"
                   "border:1px solid rgba(255,255,255,216);"
                   "border-radius:%1px;}").arg(radius);
}

static inline const char *theme_qss(void)
{
    return
        "QWidget#root { background: #FDF6EC; }"
        "QLabel#clock  { color: #5B4636; }"
        "QLabel#date   { color: #A67C52; font-size: 18px; }"
        "QLabel#tag    { color: #5B4636; font-size: 20px;"
        "                background: rgba(255,255,255,196);"
        "                border: 1px solid rgba(255,255,255,224);"
        "                border-radius: 22px; }"
        "QLabel#h1     { color: #E08C2E; font-size: 22px; }"
        "QLabel#dim    { color: #A67C52; font-size: 18px; }"
        "QLabel#state  { color: #A67C52; font-size: 20px; }";
}

#endif /* THEME_H */
