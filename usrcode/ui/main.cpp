#include <QApplication>
#include <QFont>
#include <QDebug>

#include "app/business.h"
#include "input/evdevtouch.h"
#include "shell.h"
#include "theme.h"

int main(int argc, char **argv)
{
    /* 触摸事件转鼠标：控件按鼠标语义工作即可 */
    QCoreApplication::setAttribute(Qt::AA_SynthesizeMouseForUnhandledTouchEvents, true);

    QApplication app(argc, argv);

    QFont font(QStringLiteral("Microsoft YaHei"));
    font.setPixelSize(18);
    app.setFont(font);
    app.setStyleSheet(QString::fromLatin1(theme_qss()));

    EvdevTouch *touch = new EvdevTouch("/dev/input/event1", &app);
    if (!touch->isOpen())
        qInfo() << "evdevtouch: 未打开 /dev/input/event1（PC 环境下正常）";

    business_start();

    Shell shell;
    shell.show();

    const int rc = app.exec();

    business_stop();
    return rc;
}
