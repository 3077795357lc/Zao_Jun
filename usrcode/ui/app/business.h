#ifndef BUSINESS_H
#define BUSINESS_H

/* 业务层启动：硬件初始化 + 采集线程 + NTP + MQTT
 * 板端专用（PC 端用 mock.cpp 顶替） */
void business_start(void);
void business_stop(void);

#endif /* BUSINESS_H */
