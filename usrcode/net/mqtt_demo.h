#ifndef MQTT_H
#define MQTT_H

/* MQTT 客户端（手搓版）对外接口
 *
 * 只连一个 Broker：可以把设备状态发布出去，也可以订阅控制指令收回来。
 * 典型用法：
 *   mqtt_start(host, port, client_id, on_msg);   // 连接 + 启动接收线程
 *   mqtt_publish("home/zaojun/status/led", "on", 1, 1);   // 主线程随时发
 *   mqtt_stop();                                 // 退出前清理
 */

/* 收到"已订阅主题"的消息时被调用。
 * 注意：它在 MQTT 接收线程里执行，不是在 LVGL 主线程里！
 *      所以回调里不要直接操作 LVGL 控件（跨线程不安全），
 *      正确做法是只更新 data/ 状态表，让界面自己去读（见 dev_status.h 的设计）。
 * topic  : 主题字符串（已补 '\0' 结尾）
 * payload: 载荷字符串（已补 '\0' 结尾）
 */
typedef void (*mqtt_msg_cb_t)(const char *topic, const char *payload);

/* 连接 Broker 并启动接收线程。成功返回 0，失败返回 -1。
 * host/port: Broker 地址，例如 "broker.emqx.io", 1883
 * client_id: 本客户端唯一标识，同一 Broker 上不能有重复的 ClientID
 * cb       : 收到消息的回调，可为 NULL（表示暂不处理收到的消息）
 */
int mqtt_start(const char *host, int port, const char *client_id, mqtt_msg_cb_t cb);

/* 发布一条消息。qos 传 0 或 1，retain 传 0 或 1。成功返回 0，失败返回 -1 */
int mqtt_publish(const char *topic, const char *payload, int qos, int retain);

/* 订阅一个主题（支持 + 和 # 通配符），qos 传 0 或 1。成功返回 0，失败返回 -1 */
int mqtt_subscribe(const char *topic, int qos);

/* 停止接收线程并断开连接 */
void mqtt_stop(void);

#endif /* MQTT_H */
