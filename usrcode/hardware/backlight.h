#ifndef BACKLIGHT_H
#define BACKLIGHT_H

/* 屏幕背光控制
 *
 * 板子的 LCD 背光由 PWM1(2080000.pwm, 1MHz) 驱动，内核已把它注册成标准的
 * backlight 设备，所以不用碰裸 PWM 寄存器，直接读写：
 *     /sys/class/backlight/backlight/brightness
 * 就行。实测该节点值域 0~8（max_brightness=8 ，只读），写 N 会让 PWM duty
 * 变成 N/8 × 周期，屏幕亮度随之变化（写 4 → duty 1000ns 变 400ns）。
 *
 * 上层只关心“第几档”，路径、钳位这些细节都封在本模块里。
 */

/* 档位下限。
 * 硬件本身允许 0（duty=0，背光全灭），但那样屏幕上就看不到滑块了，
 * 用户没法自己调回来，所以这里把下限锁在 1。这是产品上的取舍。*/
#define BACKLIGHT_LEVEL_MIN 1

/* 打开背光节点并读出档位上限；成功返回 0，失败返回 -1。
 * 失败不影响其它功能，只是亮度调节不可用。*/
int backlight_init(void);

/* 档位上限，即 max_brightness（本板为 8）；未初始化成功时返回 -1 */
int backlight_get_max(void);

/* 读当前档位；失败返回 -1 */
int backlight_get_level(void);

/* 设置档位，内部钳到 [BACKLIGHT_LEVEL_MIN, max]。
 * 成功返回实际生效的档位，失败返回 -1。*/
int backlight_set_level(int level);

#endif /* BACKLIGHT_H */
