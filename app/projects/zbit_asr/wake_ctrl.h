#ifndef WAKE_CTRL_H
#define WAKE_CTRL_H

#include <stdint.h>
#include <stdbool.h>

/* ============================================================
 * 唤醒机制控制模块
 * - 唤醒词："小镜小镜"(idx=2 单词) 或 "你好小镜"(idx=0+1 组合,缺一不可)
 *   或 "小镜"+"小镜" 连续两次组合(识别器将"小镜小镜"解析为两次"小镜"的情况)
 * - 唤醒成功：红灯(PA10/11)闪烁两下后常亮
 * - 唤醒保持：10秒内任何词(唤醒词/命令词)刷新计时;超时红灯熄灭退出唤醒
 * - 命令门控：仅唤醒状态下命令词(3-27)可执行
 * ============================================================ */

/* 红灯 IO：SOP8 pin1 = PA10/11 同键，两个位都驱动以覆盖封装映射 */
#define RED_LED_IO_MASK         (BIT(IO_PA10 - 1) | BIT(IO_PA11 - 1))

/* 红灯点亮极性：0=低电平点亮(灌电流), 1=高电平点亮(拉电流)
 * 2026-08-12 实测低电平不亮,已翻转为高电平点亮 */
#define RED_LED_ON_LEVEL        1

/* 帧周期约48ms(SDADC回调频率),以下参数以帧数计 */
#define WAKE_HELLO_WIN_FRAMES   63      /* "你好"→"小镜" 组合窗口 ~3s */
#define WAKE_XJ2_WIN_FRAMES     63      /* "小镜"+"小镜" 组合窗口 ~3s */
#define WAKE_HOLD_FRAMES        208     /* 唤醒保持 10s */
#define WAKE_FLASH_HALF_FRAMES  4       /* 闪烁半周期 ~200ms */

/* 初始化：红灯灭，状态复位 */
void wake_ctrl_init(void);

/* 每帧调用一次(仅在被识别词条命中时):
 * top=命中词条索引, 返回 true 表示该命令词可执行(唤醒状态下) */
bool wake_ctrl_process(int16_t top);

/* 每帧调用一次: 红灯闪烁/保持/超时状态机 */
void wake_ctrl_loop(void);

#endif /* WAKE_CTRL_H */
