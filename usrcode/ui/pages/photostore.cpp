#include "photostore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QSaveFile>
#include <QTextStream>
#include <QDebug>

#include <stdio.h>
#include <sys/statvfs.h>
#include <unistd.h>

const char *PhotoStore::kDir = "/root/photos";

/* 单张照片预留的空间上限：640x480 JPEG 实测 50-80KB，
 * 这里按 256KB 保守估算，避免尺寸变化后判断失准。 */
static const qint64 kPerPhotoEstimate = 256 * 1024;

/* 保存前要求的最小剩余空间：够放一张，再留 50MB 给系统和日志。
 * 根分区总共剩 700MB 左右，50MB 余量不会误伤正常拍照。 */
static const qint64 kSafetyMargin = 50LL * 1024 * 1024;

qint64 PhotoStore::freeBytes()
{
    struct statvfs vfs;

    if (statvfs(kDir, &vfs) != 0) {
        /* 目录还不存在就退一级看根分区 */
        if (statvfs("/root", &vfs) != 0)
            return -1;
    }

    return (qint64)vfs.f_bavail * (qint64)vfs.f_frsize;
}

qint64 PhotoStore::estimateSize(int width, int height)
{
    Q_UNUSED(width);
    Q_UNUSED(height);
    return kPerPhotoEstimate;
}

QString PhotoStore::makeFileName(const QDateTime &now)
{
    /* YYYYMMDD_HHMMSS.jpg —— 定长、可排序、无中文，vfat 也安全 */
    return now.toString("yyyyMMdd_HHmmss") + QStringLiteral(".jpg");
}

QStringList PhotoStore::listPhotos()
{
    QDir dir(QString::fromLatin1(kDir));

    if (!dir.exists())
        return QStringList();

    QStringList filters;
    filters << QStringLiteral("*.jpg") << QStringLiteral("*.jpeg");

    /* 按名字排序即可：文件名是时间戳，字典序等于时间序。
     * 再从新到旧反转输出，相册第一页就是最新一张。 */
    QStringList names = dir.entryList(filters, QDir::Files, QDir::Name);
    QStringList full;

    full.reserve(names.size());
    for (int i = names.size() - 1; i >= 0; --i)
        full << dir.absoluteFilePath(names.at(i));

    return full;
}

PhotoStore::Result PhotoStore::capture(const uchar *pixels, int width, int height,
                                       int bytesPerLine,
                                       const QString &temp, const QString &humi,
                                       const QString &led, const QString &ac)
{
    Result r;
    r.ok = false;

    if (pixels == nullptr || width <= 0 || height <= 0) {
        r.error = QStringLiteral("没有可用画面");
        return r;
    }

    /* ---------- 目录准备 ---------- */
    QDir dir;

    if (!dir.mkpath(QString::fromLatin1(kDir))) {
        r.error = QStringLiteral("无法创建目录 %1").arg(QString::fromLatin1(kDir));
        return r;
    }

    /* ---------- 容量检查：不足就明确失败，不删旧照片 ---------- */
    const qint64 freeB = freeBytes();
    const qint64 need  = kPerPhotoEstimate + kSafetyMargin;

    if (freeB >= 0 && freeB < need) {
        r.error = QStringLiteral("存储空间不足（剩余 %1 MB，需要 %2 MB），请清理 %3")
                      .arg(freeB / (1024 * 1024))
                      .arg(need / (1024 * 1024))
                      .arg(QString::fromLatin1(kDir));
        return r;
    }

    /* ---------- 深拷贝成真正拥有像素的 QImage ----------
     * 传进来的 pixels 指向 camera_monitor 的双缓冲，下一次采集就会被覆盖，
     * 而 JPEG 编码在后台线程，所以必须 copy() 出一份独立内存。 */
    const QImage view(pixels, width, height, bytesPerLine, QImage::Format_RGB32);
    const QImage owned = view.copy();

    if (owned.isNull()) {
        r.error = QStringLiteral("图像拷贝失败");
        return r;
    }

    /* ---------- 拼文件名，处理同一秒内连拍 ---------- */
    const QDateTime now = QDateTime::currentDateTime();
    QString fileName = makeFileName(now);
    QString fullPath = QDir(QString::fromLatin1(kDir)).absoluteFilePath(fileName);

    if (QFile::exists(fullPath)) {
        /* 一秒内连拍：加 _1 _2 后缀，避免覆盖 */
        const QString base = now.toString("yyyyMMdd_HHmmss");
        for (int i = 1; i < 100; ++i) {
            fileName = base + QStringLiteral("_") + QString::number(i) + QStringLiteral(".jpg");
            fullPath = QDir(QString::fromLatin1(kDir)).absoluteFilePath(fileName);
            if (!QFile::exists(fullPath))
                break;
        }
    }

    /* ---------- 编码并写入 ----------
     * QSaveFile 先写临时文件，commit() 时才原子 rename，
     * 断电不会留下半张图。 */
    QSaveFile file(fullPath);

    if (!file.open(QIODevice::WriteOnly)) {
        r.error = QStringLiteral("无法写入 %1").arg(fullPath);
        return r;
    }

    QImageWriter writer(&file, "jpeg");
    writer.setQuality(92);

    /* 把拍摄现场的状态写进 JPEG 元数据，不另建索引文件。
     * 这些是 JPEG 的 COM / APP 段，拷到电脑上用普通看图软件也能看到。 */
    writer.setText("Device",   QStringLiteral("ZaoJun"));
    writer.setText("Software", QStringLiteral("ZaoJun Qt GUI"));
    writer.setText("DateTime", now.toString(Qt::ISODate));

    if (!temp.isEmpty()) writer.setText("Temperature", temp);
    if (!humi.isEmpty()) writer.setText("Humidity",    humi);
    if (!led.isEmpty())  writer.setText("LedState",    led);
    if (!ac.isEmpty())   writer.setText("AcState",     ac);

    if (!writer.write(owned)) {
        file.cancelWriting();
        r.error = QStringLiteral("JPEG 编码失败：%1").arg(writer.errorString());
        return r;
    }

    if (!file.commit()) {
        r.error = QStringLiteral("保存失败：%1").arg(file.errorString());
        return r;
    }

    r.ok   = true;
    r.path = fullPath;
    return r;
}
