#ifndef PHOTOSTORE_H
#define PHOTOSTORE_H

#include <QString>
#include <QDateTime>

/* 照片存储：把摄像头的一帧存成 JPEG 到 /root/photos/
 *
 * 设计要点：
 *   - 只用 Qt 自带的 jpeg 插件（板端 /usr/lib/qt/plugins/imageformats/libqjpeg.so），
 *     不引入任何第三方编码库
 *   - 文件名用拍照时间戳 YYYYMMDD_HHMMSS.jpg，天然唯一且可按名排序
 *   - 拍摄现场的状态（温湿度、设备开关）写进 JPEG 的 text 元数据，
 *     不另建索引文件；图片拷到电脑上用普通看图软件也能看到
 *   - 容量策略：空间不足直接失败并返回原因，绝不自动删用户照片
 *   - 写入用「先写 .tmp 再 rename」保证断电不留半张图
 */
class PhotoStore
{
public:
    /* 存储目录，默认 /root/photos/ */
    static const char *kDir;

    struct Result {
        bool    ok;
        QString path;   /* 成功时的完整路径 */
        QString error;  /* 失败原因（给界面显示） */
    };

    /* 拍摄一张：把 pixels 指向的 XRGB8888 图像编码保存。
     *
     * pixels  : 宽 bytesPerLine 对齐的 XRGB8888 数据（camera_monitor 的帧）
     * width   : 图像宽
     * height  : 图像高
     * bytesPerLine : 行跨度，一般 width * 4
     * 其余参数写入 JPEG 元数据，可为空字符串。
     *
     * 注意：本函数会深拷贝像素，调用返回后 pixels 可以继续被采集线程复用。 */
    static Result capture(const uchar *pixels, int width, int height, int bytesPerLine,
                          const QString &temp, const QString &humi,
                          const QString &led, const QString &ac);

    /* 可写空间检查（字节）。用于界面启动时提示。 */
    static qint64 freeBytes();

    /* 单张照片的预估大小上限，容量检查用 */
    static qint64 estimateSize(int width, int height);

    /* 列出已有照片，按时间从新到旧排序 */
    static QStringList listPhotos();

private:
    static QString makeFileName(const QDateTime &now);
    /* 剩余空间是否足够再存一张 */
    static bool     hasRoomFor(const QString &err);
};

#endif /* PHOTOSTORE_H */
