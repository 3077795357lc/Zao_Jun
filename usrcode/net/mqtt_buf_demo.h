#ifndef MQTT_BUF_H
#define MQTT_BUF_H

/* MQTT 组包/解包通用工具（下层积木，随 mqtt_demo.c 一起存档）
 *
 * 这些函数只干一件事：往缓冲区里按 MQTT 的字节格式写数据 / 从缓冲区读数据。
 * 它们和"具体是哪种报文"无关（CONNECT、PUBLISH、SUBSCRIBE 都复用它们），
 * 所以叫"通用积木"。mqtt_demo.c 里拼具体报文时调用这里，就不用自己 buf[n++]。
 *
 * 命名说明：pb = Packet Buffer（组包缓冲区），只是本项目的内部命名，非标准。
 *
 * ------------------------------------------------------------------------------
 * 【核心概念】PacketBuf_t 是"笔"，不是"数据"
 *   PacketBuf_t 内部一个字节的数据都没有，它只记录三件事：
 *     纸在哪（data） / 纸多大（cap） / 写到第几个字节了（len）
 *   真正的字节存在它 data 指向的那个数组里。
 *
 * 【典型用法】先打草稿，再拼最终报文
 *   unsigned char bodybuf[256], out[512];
 *   PacketBuf_t   body, pkt;
 *
 *   pb_init(&body, bodybuf, sizeof(bodybuf));  // 笔1 绑到草稿纸
 *   pb_str (&body, "MQTT");                    // 往草稿纸写内容
 *   ...
 *   pb_init(&pkt, out, sizeof(out));           // 笔2 绑到最终答卷
 *   pb_u8  (&pkt, 0x10);                       // 写固定头
 *   pb_remaining_length(&pkt, body.len);       // 写剩余长度（要先知道 body 多长）
 *   pb_raw (&pkt, bodybuf, body.len);          // 把草稿纸内容搬过来
 *   return pkt.len;                            // 交出一条报文的总长度
 * ------------------------------------------------------------------------------
 */

#include <stdint.h>
#include <string.h>

/* ============================== 写缓冲区结构体 ==============================
 * 作用：代表一支"写包的笔"，记录往哪写、还能写多少、写到哪了。
 * 注意：它本身不存字节，字节存在 data 指向的数组里。
 */
typedef struct {
    unsigned char *data;   /* 指向底层数组（"纸在哪"） */
    int            cap;    /* 数组容量，用于防越界（"纸多大"） */
    int            len;    /* 已写入字节数，也是下一个待写入位置（"写到第几个字"） */
} PacketBuf_t;

/* ─────────────────────────────── pb_init ───────────────────────────────
 * 作用：把"笔"和"纸"绑定，并把游标归零。写任何内容之前都要先调用它。
 * 参数：b   —— 【出参】要初始化的写缓冲区，即"哪支笔"
 *       buf —— 【入参】底层字节数组的地址，即"哪张纸"
 *       cap —— 【入参】数组容量，通常传 sizeof(buf)，用于防越界
 * 返回：无
 * 用法：PacketBuf_t pkt;
 *       unsigned char out[512];
 *       pb_init(&pkt, out, sizeof(out));
 * ────────────────────────────────────────────────────────────────────── */
static inline void pb_init(PacketBuf_t *b, unsigned char *buf, int cap)
{
    b->data = buf;
    b->cap  = cap;
    b->len  = 0;
}

/* ─────────────────────────────── pb_u8 ────────────────────────────────
 * 作用：往缓冲区写入 1 个字节。
 * 参数：b —— 写缓冲区
 *       v —— 【入参】要写入的那 1 字节
 * 返回：无
 * 用法：pb_u8(&pkt, 0x10);          // 写入 1 字节 0x10
 * 备注：若缓冲区已满（len >= cap）则什么都不写（防越界，静默丢弃）
 * ────────────────────────────────────────────────────────────────────── */
static inline void pb_u8(PacketBuf_t *b, unsigned char v)
{
    if (b->len < b->cap) {
        b->data[b->len++] = v;
    }
}

/* ─────────────────────────────── pb_u16 ───────────────────────────────
 * 作用：写入 2 字节整数。MQTT 规定多字节整数必须"高字节在前"（大端/网络序），
 *       本函数自动帮你拆分，不用自己移位。
 * 参数：b —— 写缓冲区
 *       v —— 【入参】要写入的 16 位整数（如 keepalive=60、报文标识符、长度）
 * 返回：无
 * 用法：pb_u16(&body, 60);         // 写入 0x00 0x3C
 * ────────────────────────────────────────────────────────────────────── */
static inline void pb_u16(PacketBuf_t *b, uint16_t v)
{
    pb_u8(b, (unsigned char)(v >> 8));       /* 高字节 */
    pb_u8(b, (unsigned char)(v & 0xFF));     /* 低字节 */
}

/* ─────────────────────────────── pb_raw ───────────────────────────────
 * 作用：把一段"原始字节"整块拷进缓冲区（一次 memcpy，不用逐字节写）。
 *       典型用途：写入主题、载荷，或把草稿纸上的 body 搬到最终报文里。
 * 参数：b —— 写缓冲区
 *       p —— 【入参】源数据地址（从哪拷）
 *       n —— 【入参】要拷多少字节
 * 返回：无
 * 用法：pb_raw(&pkt, bodybuf, body.len);          // 把 body 追加到 pkt 后面
 *       pb_raw(&body, payload, strlen(payload));   // 写入载荷
 * 备注：若剩余空间不足（len + n > cap）则整块不拷（防越界，静默丢弃）
 * ────────────────────────────────────────────────────────────────────── */
static inline void pb_raw(PacketBuf_t *b, const void *p, int n)
{
    if (b->len + n <= b->cap) {
        memcpy(b->data + b->len, p, n);
        b->len += n;
    }
}

/* ─────────────────────────────── pb_str ───────────────────────────────
 * 作用：写入一个 MQTT 格式的字符串，即"2 字节长度 + 字符串内容"。
 *       MQTT 里的主题名、ClientID、协议名 "MQTT" 都是这个格式。
 * 参数：b —— 写缓冲区
 *       s —— 【入参】要写入的 C 字符串（以 '\0' 结尾，不写入 '\0' 本身）
 * 返回：无
 * 用法：pb_str(&body, "MQTT");     // 写入 00 04 'M' 'Q' 'T' 'T'
 *       pb_str(&body, "zaojun");   // 写入 00 06 'z' 'a' 'o' 'j' 'u' 'n'
 * ────────────────────────────────────────────────────────────────────── */
static inline void pb_str(PacketBuf_t *b, const char *s)
{
    int n = (int)strlen(s);
    pb_u16(b, (uint16_t)n);
    pb_raw(b, s, n);//s从哪开始拷，n要拷多少个字节
}

/* ────────────────────────── pb_remaining_length ───────────────────────
 * 作用：写入 MQTT 的"剩余长度"字段，使用协议特有的【变长编码】。
 *       剩余长度 = 可变头 + 载荷 的字节数（**不含固定头本身**）。
 *       编码规则：每字节只用低 7 位，最高位=1 表示"还有下一字节"。
 * 参数：b      —— 写缓冲区
 *       length —— 【入参】剩余长度的数值，通常传 body.len
 * 返回：实际写入的字节数（1~4），一般用不到
 * 用法：pb_remaining_length(&pkt, body.len);
 *       例：length = 18  → 写 1 字节 0x1A
 *           length = 200 → 写 2 字节 0xC8 0x01
 * 注意：写入的是"可变头 + 载荷"的长度，**不要**把固定头也算进去！
 * ────────────────────────────────────────────────────────────────────── */
static inline int pb_remaining_length(PacketBuf_t *b, int length)
{
    int n = 0;
    do {
        unsigned char byte = (unsigned char)(length % 128);  /* 取低 7 位 */
        length /= 128;
        if (length > 0) {
            byte |= 0x80;                                    /* 还有后继字节 */
        }
        pb_u8(b, byte);
        n++;
    } while (length > 0);
    return n;
}

/* ──────────────────────────── pb_decode_length ────────────────────────
 * 作用：解包用。从收到的字节里读出"剩余长度"的数值（变长编码的解码），
 *       是 pb_remaining_length 的逆运算。
 * 参数：buf  —— 【入参】指向"剩余长度"字段的第一个字节
 *       used —— 【出参】本函数消耗了几个字节（1~4）；调用者靠它知道
 *                剩余长度字段占了几个字节，才能算出 body 从哪里开始
 * 返回：解出来的剩余长度数值（= 后面 body 的字节数）
 * 用法：int used;
 *       int remaining = pb_decode_length(lenbuf, &used);
 *       recv_n(g_fd, body, remaining);   // 再收这么多字节就是完整 body
 * 注意：调用前必须保证 buf 里已经有足够字节（见 mqtt_recv_thread 的 TODO 6）
 * ────────────────────────────────────────────────────────────────────── */
static inline int pb_decode_length(const unsigned char *buf, int *used)
{
    int value = 0;
    int mul   = 1;
    int i     = 0;
    unsigned char byte;

    do {
        byte   = buf[i];
        value += (byte & 0x7F) * mul;
        mul   *= 128;
        i++;
    } while ((byte & 0x80) && i < 4);

    *used = i;
    return value;
}

#endif /* MQTT_BUF_H */
