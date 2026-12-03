/* MQTT 客户端实现（手搓练习版 · 存档，暂不参与编译）
 *
 * 【状态】TODO 7/8/9/10 已过审；TODO 1 已写出待审；TODO 2/3/4/5/6/11/12 未开始。
 *        当前工程主线不依赖本文件，留作后续有空时回来继续手搓。
 *
 * ============================ 手搓清单（你来实现这 12 处）OK============================
 *
 * 【A 组：通用手艺层（socket 收发 / 连接 / 线程管理）】OK
 *   TODO 7   send_all()             —— 循环发送，直到发完OK
 *   TODO 8   recv_n()               —— 循环接收，直到收满 n 字节OK
 *   TODO 9   send_packet()          —— 加锁后发送（多线程共享同一个 socket）OK
 *   TODO 10  net_connect()          —— TCP 四步建连（getaddrinfo/socket/connect）OK
 *   TODO 11  创建接收线程            —— 在 mqtt_start() 里
 *   TODO 12  停止接收线程            —— 在 mqtt_stop() 里
 *
 * 【B 组：MQTT 协议层（按协议格式组包 / 解包）】
 *   TODO 1   build_connect()        —— 组 CONNECT 报文
 *   TODO 2   build_publish()        —— 组 PUBLISH 报文
 *   TODO 3   build_subscribe()      —— 组 SUBSCRIBE 报文
 *   TODO 4   mqtt_handshake()       —— 发 CONNECT、收 CONNACK、判返回码
 *   TODO 5   handle_publish()       —— 解包 PUBLISH（主题 + 载荷）
 *   TODO 6   mqtt_recv_thread()     —— 接收主循环：分帧 + 分发
 *
 * 组包用 net/mqtt_buf.h 里的 pb_*（写缓冲区）、pb_remaining_length（剩余长度）。
 *
 * 建议顺序（先地基，再协议）：
 *   A 组 7 → 8 → 9 → 10   （收发和建连是后面一切的前提）
 *   B 组 1 + 4            （跑到"连接成功"，收到 20 02 00 00）
 *   B 组 2                （能发消息，MQTTX 里能收到）
 *   B 组 3 + 5 + 6        （能收指令）
 *   A 组 11 → 12          （线程的创建与停止）
 * ==================================================================================
 */
#include "net/mqtt_demo.h"
#include "net/mqtt_buf_demo.h"

#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* ============================ 配置 ============================ */
#define MQTT_BUF_SIZE   512                       /* 单条报文缓冲上限 */
#define MQTT_CMD_TOPIC  "home/zaojun/cmd/#"       /* 启动时默认订阅的控制主题 */

/* ============================ 全局状态 ============================ */
static int              g_fd = -1;                 /* 与 Broker 的 TCP 连接 fd */
static pthread_mutex_t  g_send_lock = PTHREAD_MUTEX_INITIALIZER; /* 保护发送 */
static pthread_t        g_recv_tid;                /* 接收线程 */
static int              g_thread_started = 0;      /* 接收线程是否已创建 */
static volatile int     g_running = 0;             /* 1 = 接收线程运行中 */
static mqtt_msg_cb_t    g_msg_cb = NULL;           /* 用户回调 */
static int              g_pkt_id = 1;              /* QoS>0 的报文标识符，递增使用 */

/* ok==================================================================================
 * 第 1 层：底层收发（TODO 7~9，你来实现）
 * ================================================================================== */

/* ---------------------------------------------------------------- TODO 7
 * 把 buf 里的 len 字节"全部"发送出去。成功返回 0，失败返回 -1。
 * 这是所有发送的基础，必须写对。
 *
 * 关键点：
 *   1) send() 一次**不保证发完**，可能只发出去一部分 → 必须 while 循环，直到 sent == len
 *   2) 每轮要从 buf + sent 开始发，发 len - sent 个字节
 *   3) send() 返回值意义：
 *        > 0 : 本次实际发出的字节数，累加进 sent
 *        = 0 : 异常（对端已关闭），返回 -1
 *        < 0 : 出错，看 errno
 *   4) 若 errno == EINTR（被信号打断，不是真错误）→ continue 重试
 *   5) 其他情况 → return -1
 *
 * 参考写法：ssize_t n = send(fd, buf + sent, len - sent, 0);
 */
static int send_all(int fd, const unsigned char *buf, int len)
{
    /* ===== 在这里实现"循环发满"（TODO 7）===== */
    /*这里要实现一个send_all函数，目的是为了把该发的字节数发满。
      这里发的东西具体是MQTT格式报文
        fd是传进来的
    do
    sent = 0
    sent += send（fd，buf，len）
    -send（fd，buf【sent】，lent-sent，0）}while（sent ！=len）
        */
    //len应该送的，实际送的，sent还剩下的
    ssize_t sent = 0;
    while (sent < len){    
        int n = send(fd,buf+sent,len-sent,0);
        if(n > 0){
            sent += n;  
        }else if (n == 0){
            printf("对端已关闭\n");
            return -1;
        }else{
            if (errno == EINTR) {   /* 被信号打断，重试，不算失败 */
                continue;
            }
            perror("mqtt: send 出错");
            return -1;
        }
    };
    return 0;
}

/* ---------------------------------------------------------------- TODO 8
 * 从 fd 精确收满 n 字节。成功返回 0；对端关闭或出错返回 -1。
 * 这是所有接收的基础（也是"粘包/拆包"的应对手段）。
 *
 * 关键点（和 TODO 7 对称）：
 *   1) recv() 一次**不保证收满**（TCP 是字节流，一条报文可能分几次到达）→ 必须循环
 *   2) recv() 返回值意义：
 *        > 0 : 本次实际收到的字节数，累加进 got
 *        = 0 : **对端关闭了连接** → 直接 return -1
 *        < 0 : 出错；若 errno == EINTR 则 continue 重试，否则 return -1
 *   3) 每轮要收到 buf + got 起的、n - got 个字节
 */
static int recv_n(int fd, unsigned char *buf, int n)
{
    /* ===== 在这里实现"循环收满"（TODO 8）===== */
    /*
    循环收满，先收，然后从零累计收了多少，然后第二次从这一次收起
    */
    ssize_t recvi = 0;
    while (n > 0)
    {
        recvi = recv(fd,buf,n,0);
        if (recvi < 0){
            if(errno == EINTR) continue;
            return -1;
        }
        if (recvi == 0){
            return -1;
        }
        buf += recvi;
        n   -= recvi;
    }
    return 0;
}

/* ---------------------------------------------------------------- TODO 9
 * 统一发送出口：先用互斥锁保护，再调用 send_all。
 *
 * 为什么必须加锁：
 *   mqtt_publish() 会从【主线程】发送，而接收线程将来也要发（比如心跳 PINGREQ）。
 *   两个线程同时往**同一个 socket** 写，两条报文的字节会交错混在一起，
 *   对端按"剩余长度"解析时就会错乱。加锁保证"一条报文要么整条发完、要么不发"。
 *
 * 需要做（就三行）：
 *   pthread_mutex_lock(&g_send_lock);
 *   int ret = send_all(g_fd, buf, len);
 *   pthread_mutex_unlock(&g_send_lock);
 *   return ret;
 */
static int send_packet(const unsigned char *buf, int len)
{
    /* ===== 在这里实现"加锁发送"（TODO 9）===== */
    pthread_mutex_lock(&g_send_lock);
    int ret = send_all(g_fd,buf,len);
    pthread_mutex_unlock(&g_send_lock);
    return ret;
}

/* ==================================================================================
 * 第 2 层：报文组包（TODO 1~3，你来实现）
 * 每个函数把报文写进 out（容量 MQTT_BUF_SIZE），返回写好的总字节数；失败返回 -1。
 * 用 pb_init() 开始，pb_u8/pb_u16/pb_str/pb_raw 写内容，pb_remaining_length 写剩余长度。
 * ================================================================================== */

/* ---------------------------------------------------------------- TODO 1
 * 组 CONNECT 报文。
 * 目标：把"我是谁、我要连你、心跳多久"打包成 MQTT 规定的字节。
 *
 * 参考成品（ClientID = "zaojun"，keepalive = 60，CleanSession = 1）：
 *   10 12 00 04 4D 51 54 54 04 02 00 3C 00 06 7A 61 6F 6A 75 6E
 *   └┬─┘ └┬┘ └────┬────┘ └┬┘ └┬┘ └──┬──┘ └──────┬──────┘
 *    │    │       │        │   │     │           └ ClientID: pb_str("zaojun")
 *    │    │       │        │   │     └ KeepAlive 60 秒: pb_u16(60)
 *    │    │       │        │   └ 连接标志 0x02（bit1 = CleanSession）
 *    │    │       │        └ 协议级别 0x04（代表 MQTT 3.1.1）
 *    │    │       └ 协议名 "MQTT": pb_str("MQTT")（会写成 00 04 'M''Q''T''T'）
 *    │    └ 剩余长度 = 可变头 + 载荷的字节数，用 pb_remaining_length()
 *    └ 固定头第 1 字节 = 0x10（类型 1<<4）
 *
 * 实现建议（避免手算剩余长度，用"先拼 body、再拼固定头"的套路）：
 *   PacketBuf_t body, pkt;  unsigned char bodybuf[MQTT_BUF_SIZE];
 * //PacketBuf_t body是什么？我刚刚看好像是一个结构体，看着名字，像是报文主体？然后前面的
 * 类型名称包缓冲t，意识是不是规定这个body的格式？但是body不是长长一串吗，为什么用结构体
 * pkt又是什么，固定头吗
 * bodybuf看名字像缓冲区，大小是mqtt缓冲区大小，有什么作用？
 * 
 *   1) pb_init(&body, bodybuf, ...); 依次写入：协议名、协议级别、连接标志、KeepAlive、ClientID
 * //pbinit的作用是什么，我看他好像不用写入这么多参数啊
 *   2) pb_init(&pkt, out, ...); 写固定头 0x10；pb_remaining_length(&pkt, body.len)；
    //这里也有init，说明固定头和主体要分别init？
    remaining_length又是干什么的，我猜是把固定头长度和body长度加起来得到总长度？
 *      再 pb_raw(&pkt, bodybuf, body.len) 把 body 追加进来
    不懂，如果这里追加那我上面的推测就错了
 *   3) return pkt.len;
    最后返回值是长度，我明白了，看了下返回值是最后组好的包的总长度，然后这个函数的作用
    就是组包，组的包存放在out里。但是我看上面只出现了一次把固定头写进out，body写进了缓存区，
    是后面要自己从缓存区再写入out吗
 */
static int build_connect(unsigned char *out, const char *client_id, int keepalive)
{
    /* ===== 在这里实现 CONNECT 组包（TODO 1）===== */
    /* 实现建议（避免手算剩余长度，用"先拼 body、再拼固定头"的套路）：
 *   PacketBuf_t body, pkt;  unsigned char bodybuf[MQTT_BUF_SIZE];
 *   1) pb_init(&body, bodybuf, ...); 依次写入：协议名、协议级别、连接标志、KeepAlive、ClientID
 *   2) pb_init(&pkt, out, ...); 写固定头 0x10；pb_remaining_length(&pkt, body.len)；
 *      再 pb_raw(&pkt, bodybuf, body.len) 把 body 追加进来
 *   3) return pkt.len;
    */
/* 第 1 步：在草稿纸 bodybuf 上拼 body（可变头 + 载荷）*/
    PacketBuf_t body, pkt;  
    unsigned char bodybuf[MQTT_BUF_SIZE];
    pb_init(&body, bodybuf, sizeof(bodybuf));
    //body里面有数据，数组容量和已写入字节数，init把bodybuf缓存区的地址作为bodydata地址
    //sizeof作为数组长度，已写入字节数从0开始
    pb_str (&body, "MQTT");     /* 协议名     → 00 04 'M''Q''T''T' */
    //str函数在bodydata写入“MQTT”，具体怎么转成字节由u8等函数负责
    pb_u8  (&body, 0x04);       /* 协议级别   → 04 */
    pb_u8  (&body, 0x02);       /* 连接标志   → 02 */
    pb_u16 (&body, keepalive);  /* KeepAlive  → 00 3C */
    pb_str (&body, client_id);  /* ClientID   → 00 06 'zaojun' */
/* 此时 body.len == 18 */

/* 第 2 步：在最终答卷 out 上写"固定头 + body" */
    pb_init(&pkt, out, sizeof(out));           /* 换一支笔，绑到 out */
    pb_u8  (&pkt, 0x10);                       /* 固定头第1字节 */
    pb_remaining_length(&pkt, body.len);       /* 剩余长度，自动变长编码 → 1A */
    pb_raw (&pkt, bodybuf, body.len);          /* ← 把草稿纸的 18 字节搬过来 */
//全部存在out里面
/* 第 3 步：交出总长度 */
    return pkt.len;    /* = 1 + 1 + 18 = 20，正好是那条完整的 20 字节 CONNECT */
}

/* ---------------------------------------------------------------- TODO 2
 * 组 PUBLISH 报文。
 * 目标：把"往哪个主题、发什么内容、要不要保留"打包成字节。
 *
 * 参考成品（topic = "home/zaojun/status/led"，payload = "on"，QoS 0，retain 1）：
 *   31 1A 00 16 <22 字节 topic> 6F 6E
 *   └┬┘ └┬┘ └──┬──┘ └───┬────┘ └─┬┘
 *    │   │     │         │        └ 载荷原文: pb_raw(payload, strlen(payload))
 *    │   │     │         └ 主题: pb_str(topic)（自动写 2 字节长度 + 内容）
 *    │   │     └ 剩余长度 = 可变头 + 载荷 的长度
 *    │   └ 固定头第二字节（剩余长度，变长编码）
 *    └ 固定头第 1 字节 = 0x30 | (Retain?1:0) | (QoS<<1) | (DUP?8:0)
 *
 * 细节：
 *   - 固定头低 4 位的标志：bit0=Retain，bit2-1=QoS，bit3=DUP。QoS 0 时这部分是 0。
 *   - 可变头 = 主题。若 qos > 0，还要在主题后面再写 2 字节"报文标识符"（用 g_pkt_id++）。
 *   - 载荷 = payload 的原始字节（不含结尾 '\0'）。
 */
static int build_publish(unsigned char *out, const char *topic,
                         const char *payload, int qos, int retain)
{
    /* ===== 在这里实现 PUBLISH 组包（TODO 2）===== */
    (void)out; (void)topic; (void)payload; (void)qos; (void)retain;
    return -1;
}

/* ---------------------------------------------------------------- TODO 3
 * 组 SUBSCRIBE 报文。
 * 目标：告诉 Broker"我要订阅这个主题"。
 *
 * 参考成品（topic = "home/zaojun/cmd/#"，请求 QoS 0，报文标识符 = 1）：
 *   82 16 00 01 00 11 <17 字节 topic> 00
 *   └┬┘ └┬┘ └──┬──┘ └──┬──┘ └───┬────┘ └┬┘
 *    │   │     │        │         │       └ 请求的 QoS（1 字节）
 *    │   │     │        │         └ 主题过滤器: pb_str(topic)
 *    │   │     │        └ 主题长度（pb_str 自动写）
 *    │   │     └ 报文标识符（2 字节，用一个自增值，如 g_pkt_id++）
 *    │   └ 剩余长度
 *    └ 固定头第 1 字节 = 0x82（类型 8<<4 | 0x02）
 *      注意：低 4 位的 0x02 是协议"强制规定"的固定标志，写别的值 Broker 会拒绝。
 */
static int build_subscribe(unsigned char *out, const char *topic, int qos)
{
    /* ===== 在这里实现 SUBSCRIBE 组包（TODO 3）===== */
    (void)out; (void)topic; (void)qos;
    return -1;
}

/* ==================================================================================
 * 第 3 层：建连（net_connect 是 TODO 10；MQTT 握手是 TODO 4）
 * ================================================================================== */

/* ---------------------------------------------------------------- TODO 10
 * 建立到 Broker 的 TCP 连接，成功返回 fd，失败返回 -1。
 * 这是"标准四步套路"，和 MQTT 协议无关，但必须写对（注意释放资源）。
 *
 * 四步：
 *   1) 解析域名 → 地址
 *        struct addrinfo hints, *res = NULL;//
 *          这是先定义结构体变量，hints和res是同一个类型不同角色
 *          hints是你的输入， res是等等getaddrinfo的输出的地址
 *          hints是说，你要什么样的地址；res是getaddrinfo给你的地址
 *          res是链表头，用第一个就好
 *        memset(&hints, 0, sizeof(hints));清空hints地址的空间
 *        hints.ai_family   = AF_INET;      // 告诉系统我们要的地址族是ipv4协议
 *        hints.ai_socktype = SOCK_STREAM;  // 告诉系统我们要建立TCP连接
 *        char portstr[8];这是一个用来放端口号字符串的小数组
 *              端口号最大65535，8足够放5+1（\0）的，留一点富余空间
 *        snprintf(portstr, sizeof(portstr), "%d", port);把port拼到portstr？
 *              因为我们传入的端口好是数值，所以要转成文本形式，所以用snprintf方法转
 *        if (getaddrinfo(host, portstr, &hints, &res) != 0) return -1;//get这个函数可以把域名转成IP地址。
 *          //将主机名+端口号按hints要求的协议格式，输出地址到res变量里。
 *          //getaddrinfo的各个参数分别是什么作用？
 *          getaddrinfo 会把解析结果写满整个 res 结构
 *          （包括 ai_family、ai_addr、ai_addrlen 等），
 *          你只需读，不用自己填。你唯一要填的是 hints（告诉它"我想要什么"）。
 *          
 *   2) 创建套接字
 *        int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
 *          套接字是什么？为什么要创建套接字？
 *          套接字是一个通信端点的抽象，内核用文件描述符统一管理“所有能读写的东西”
 *          ——文件、管道、socket都是。所以socket返回的确实是fd
 *          但是socket只是创建这个端点，还没有连接。
 *          要先创建端点，后面的操作才有对象。没有端点就没法connect
 *             我知道family是族，应该是ipv4，其他两个是字节流/报文段，最后一个可以直接0  
 * if (fd < 0) { freeaddrinfo(res); return -1; }如果fd<0说明socket创建失败，返回-1并free
 *   3) 连接
 *        if (connect(fd, res->ai_addr, res->ai_addrlen) < 0) {connect的各个参数是什么意思
 *            //fd-用哪个端点连，res->ai_addr是解析域名出来的地址，表示连到哪，len是地址长度
 *            close(fd); freeaddrinfo(res); return -1;   // connect返回值为-1说明失败，要清理 
 *        }
 *        freeaddrinfo(res);                              // 成功后也要释放
 *   4) 可选优化：关闭 Nagle 算法，让小包立即发出
 *        int on = 1;
 *        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
 *   最后 return fd;
 *
 * 提醒：getaddrinfo 成功后就一定要 freeaddrinfo，失败路径也别漏，否则内存泄漏。
 */
static int net_connect(const char *host, int port)
{
    /* ===== 在这里实现 TCP 建连（TODO 10）===== */
    /*
思路：
1.先把host按照我们的要求解析成地址-getaddrinfo，传入res指向的内存。


3.关闭和free

    */

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    struct addrinfo *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char poststr[8];
    snprintf(poststr,sizeof(poststr),"%d",port);
    if(getaddrinfo (host,poststr,&hints,&res ) !=0){
        return -1;
    }


    //2.创建套接字作为端点，用这个端点和地址连接起来（connect）
    int fd = socket(res->ai_family,res->ai_socktype,0);
    if (fd < 0){
        freeaddrinfo(res);
        return -1;
    }
    
    //3.连接
    if (connect(fd,res->ai_addr,res->ai_addrlen) < 0){
        close(fd);
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return fd;   
}

/* ---------------------------------------------------------------- TODO 4
 * MQTT 层握手：在已建立的 TCP 连接上，完成 MQTT 的"自报家门"。
 *
 * 要做三步：
 *   1) 组 CONNECT 包
 *        unsigned char buf[MQTT_BUF_SIZE];
 *        int len = build_connect(buf, "zaojun_board", 60);
 *        if (len < 0) return -1;
 *   2) 发送并收确认
 *        send_packet(buf, len);
 *        unsigned char ack[4];
 *        recv_n(g_fd, ack, 4);
 *      这 4 字节就是 CONNACK：20 02 00 00
 *        ack[0] = 0x20  类型 2(CONNACK)
 *        ack[1] = 0x02  剩余长度
 *        ack[2] = 0x00  连接确认标志
 *        ack[3] = 0x00  返回码：0=成功；非 0 表示被拒绝（如 ClientID 重复/密码错）
 *   3) 判断
 *        ack[3] == 0 -> 打印"连接成功"并 return 0
 *        否则       -> 打印返回码并 return -1
 *
 * 说明：ClientID 建议用唯一值（如再拼上时间戳），否则多个客户端用同一 ID 会互相顶掉。
 */
static int mqtt_handshake(void)
{
    /* ===== 在这里实现 MQTT 握手（TODO 4）===== */
    return -1;
}

/* ==================================================================================
 * 第 4 层：接收（解析与分帧是 TODO 5、TODO 6）
 * ================================================================================== */

/* ---------------------------------------------------------------- TODO 5
 * 处理一条收到的 PUBLISH 报文的"body"（body = 可变头 + 载荷，不含固定头）。
 *
 * 需要做：
 *   1) body 开头 2 字节是"主题长度"（大端：主题长度 = body[0]<<8 | body[1]）
 *   2) 其后的"主题长度"个字节是主题字符串 -> 拷进一个 char 数组并补 '\0'
 *   3) 若该消息 QoS > 0，主题后面还有 2 字节"报文标识符"要跳过
 *      （本轮你只用 QoS0 订阅，可以先不处理，留个 TODO 注释即可）
 *   4) 剩下的所有字节就是载荷 -> 拷进 char 数组并补 '\0'
 *   5) 调用 g_msg_cb(topic, payload)（要先判断 g_msg_cb != NULL）
 *
 * 重要：body 是二进制，中间可能有 0x00，不能直接 strcpy/printf 当字符串用，
 *      必须用 memcpy 按长度拷贝，再手动追加 '\0'。
 * 提示：调试时可以先把 body 按十六进制打印出来对照报文格式。
 */
static void handle_publish(const unsigned char *body, int body_len)
{
    /* ===== 在这里实现 PUBLISH 解析（TODO 5）===== */
    (void)body; (void)body_len;
}

/* ---------------------------------------------------------------- TODO 6
 * 接收线程主循环：把 TCP 的字节流，按 MQTT 的"分帧"规则切回一条条报文。
 *
 * 每一轮要做（这就是"解包 / 分帧"的核心）：
 *   1) 读固定头第 1 字节：
 *        recv_n(g_fd, header, 1);
 *        type  = header[0] >> 4;     // 高 4 位 = 报文类型
 *        flags = header[0] & 0x0F;   // 低 4 位 = 标志（PUBLISH 才用得上）
 *   2) 读"剩余长度"（变长编码，1~4 字节）：
 *        循环 recv_n(g_fd, &b, 1); 把字节存入 lenbuf，直到某字节最高位为 0 停止；
 *        然后用 pb_decode_length(lenbuf, &used) 得到数值。
 *        （因为 TCP 是流，剩余长度可能跨多次收，所以要一字节一字节读）
 *   3) 读满 body：
 *        recv_n(g_fd, body, remaining);   // remaining 是上一步解出的值
 *   4) 按 type 分发：
 *        3  (PUBLISH) -> handle_publish(body, remaining);
 *        9  (SUBACK)  -> printf 订阅成功（剩余长度>=3，最后一个字节是授予的 QoS）
 *        13 (PINGRESP)-> 心跳回复，忽略
 *        其他          -> 忽略（或打印类型号便于调试）
 *
 * 出错处理：recv_n() 返回 -1 说明连接断了，用 break 退出循环。
 *
 * 【进阶，等基本收发跑通后再加】心跳：若距离上次发送超过 60 秒，
 *   发一个 PINGREQ（就 2 字节：{0xC0, 0x00}），否则公共 Broker 会在
 *   1.5 倍 KeepAlive 后把你断开。可以用 time() 记"上次发送时间"来判断。
 *   要能在没有数据时也定期醒来，需要给 socket 设 SO_RCVTIMEO（目前没设）。
 */
static void *mqtt_recv_thread(void *arg)
{
    unsigned char header[1];
    unsigned char lenbuf[4];
    unsigned char body[MQTT_BUF_SIZE];

    (void)arg;

    while (g_running) {
        /* ===== 在这里实现接收主循环（TODO 6）===== */
        break;   /* 占位：实现后请删掉这一行 */
    }

    (void)header; (void)lenbuf; (void)body;
    return NULL;
}

/* ==================================================================================
 * 对外接口（负责把上面的函数串起来；其中线程管理是 TODO 11、TODO 12）
 * ================================================================================== */

int mqtt_publish(const char *topic, const char *payload, int qos, int retain)
{
    unsigned char buf[MQTT_BUF_SIZE];
    int len = build_publish(buf, topic, payload, qos, retain);

    if (len < 0) {
        return -1;
    }
    return send_packet(buf, len);
}

int mqtt_subscribe(const char *topic, int qos)
{
    unsigned char buf[MQTT_BUF_SIZE];
    int len = build_subscribe(buf, topic, qos);

    if (len < 0) {
        return -1;
    }
    return send_packet(buf, len);
}

int mqtt_start(const char *host, int port, const char *client_id, mqtt_msg_cb_t cb)
{
    /* 向已关闭的 socket 发送会让进程收到 SIGPIPE 而直接被杀，这里全局忽略 */
    signal(SIGPIPE, SIG_IGN);

    g_msg_cb = cb;

    printf("mqtt: 正在连接 %s:%d ...\n", host, port);
    g_fd = net_connect(host, port);
    if (g_fd < 0) {
        return -1;
    }

    if (mqtt_handshake() != 0) {
        printf("mqtt: MQTT 握手失败\n");
        close(g_fd);
        g_fd = -1;
        return -1;
    }

    g_running = 1;

    /* ===== 在这里创建接收线程（TODO 11）=====
     * 1) 用 pthread_create 启动接收线程：
     *        pthread_create(&g_recv_tid, NULL, mqtt_recv_thread, NULL)
     *    参数依次：线程 id 出参、线程属性(默认 NULL)、线程函数、传给它的参数
     *    返回 0 表示创建成功
     * 2) 失败时回滚并返回 -1：
     *        printf("mqtt: 创建接收线程失败\n");
     *        g_running = 0; close(g_fd); g_fd = -1; return -1;
     * 3) 成功后把 g_thread_started 置 1（mqtt_stop 靠它判断要不要 join）
     */

    /* 订阅控制主题，让 Broker 把发往该主题的指令推给我们 */
    mqtt_subscribe(MQTT_CMD_TOPIC, 0);

    printf("mqtt: 连接成功，已订阅 %s\n", MQTT_CMD_TOPIC);
    return 0;
}

void mqtt_stop(void)
{
    /* ===== 在这里实现停止（TODO 12）=====
     * 顺序很讲究，不要颠倒：
     *   1) g_running = 0;                    // 让接收线程的 while 循环能退出
     *   2) if (g_fd >= 0) shutdown(g_fd, SHUT_RDWR);
     *        // 关键！此时接收线程正阻塞在 recv()，光改 g_running 叫不醒它；
     *        // shutdown 会让 recv() 立刻返回，线程才能走到 while 判断并退出
     *   3) if (g_thread_started) {
     *          pthread_join(g_recv_tid, NULL);  // 等线程真正结束
     *          g_thread_started = 0;            // 避免它还在用 g_fd 就被关掉
     *      }
     *   4) if (g_fd >= 0) { close(g_fd); g_fd = -1; }
     */
}
