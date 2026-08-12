#include "include.h"
#include "wake_ctrl.h"

/* ============================================================
 * 唤醒状态机
 *   WAKE_OFF   : 未唤醒,红灯灭,命令词不执行
 *   WAKE_FLASH : 唤醒成功,红灯闪烁两下(亮灭亮灭)
 *   WAKE_ON    : 唤醒保持,红灯常亮,10秒超时退出
 * ============================================================ */
typedef enum {
    WAKE_OFF = 0,
    WAKE_FLASH,
    WAKE_ON,
} wake_state_t;

static wake_state_t wake_state = WAKE_OFF;
static int16_t state_cnt = 0;        /* 当前状态帧计数(每帧约48ms) */
static int32_t frame_cnt = 0;        /* 全局帧计数(时间戳基准,溢出需2^31帧≈1240天) */
static int32_t hello_tick = -1;      /* 最近"你好"(idx=0)命中的帧计数 */
static int32_t xiaojing_tick = -1;   /* 最近"小镜"(idx=1)命中的帧计数 */

/* ---------------- 红灯 GPIO ---------------- */

static void red_led_write(bool on)
{
    /* 极性宏: RED_LED_ON_LEVEL=0 低电平点亮; =1 高电平点亮 */
    if (on == RED_LED_ON_LEVEL) {
        GPIOASET = RED_LED_IO_MASK;
    } else {
        GPIOACLR = RED_LED_IO_MASK;
    }
}

static void red_led_init(void)
{
    /* 本芯片寄存器语义: GPIOADE=数字功能使能(须置1),
     * GPIOADIR: 1=输入, 0=输出; GPIOAFEN=外设功能复用(纯GPIO须清零) */
    GPIOAFEN &= ~RED_LED_IO_MASK;    /* 关闭外设功能复用 */
    GPIOADE  |= RED_LED_IO_MASK;     /* 使能数字功能 */
    GPIOADIR &= ~RED_LED_IO_MASK;    /* 方向=输出 */
    red_led_write(false);            /* 初始灭 */
}

/* ---------------- 唤醒触发 ---------------- */

static void wakeup_start(void)
{
    if (wake_state == WAKE_OFF) {
        wake_state = WAKE_FLASH;     /* 红灯闪烁两下 */
        state_cnt = 0;
    }
    /* WAKE_ON 状态下由调用方刷新计时,不重新闪烁 */
}

/* ---------------- 公共接口 ---------------- */

void wake_ctrl_init(void)
{
    wake_state = WAKE_OFF;
    state_cnt = 0;
    frame_cnt = 0;
    hello_tick = -1;
    xiaojing_tick = -1;
    red_led_init();
}

bool wake_ctrl_process(int16_t top)
{
    /* 唤醒词 (0=你好, 1=小镜, 2=小镜小镜) */
    if (top >= 0 && top <= 2) {
        /* 唤醒保持中: 保持唤醒,刷新10秒计时,不闪烁 */
        if (wake_state == WAKE_ON) {
            state_cnt = 0;
            return false;
        }
        /* 未唤醒: 组合判定 */
        if (wake_state == WAKE_OFF) {
            switch (top) {
            case 0:  /* "你好": 记录时间戳,等待后续"小镜" */
                hello_tick = frame_cnt;
                break;
            case 1:  /* "小镜": 需要组合 */
                if ((hello_tick >= 0) &&
                    (frame_cnt - hello_tick <= WAKE_HELLO_WIN_FRAMES)) {
                    /* "你好"+"小镜" 组合唤醒 (缺一不可) */
                    wakeup_start();
                } else if ((xiaojing_tick >= 0) &&
                           (frame_cnt - xiaojing_tick <= WAKE_XJ2_WIN_FRAMES)) {
                    /* "小镜"+"小镜" 连续两次组合唤醒
                     * (识别器把"小镜小镜"解析为两次"小镜"的情况) */
                    wakeup_start();
                }
                xiaojing_tick = frame_cnt;
                break;
            case 2:  /* "小镜小镜" 独立词条: 直接唤醒 */
                wakeup_start();
                break;
            default:
                break;
            }
        }
        return false;                /* 唤醒词不执行命令 */
    }

    /* 命令词 (3-27): 仅唤醒状态可执行; 唤醒状态下每识别到一条
     * 指令都刷新10秒计时,连续10秒无任何词才退出唤醒 */
    if (wake_state == WAKE_ON) {
        state_cnt = 0;
        return true;
    }
    return false;
}

void wake_ctrl_loop(void)
{
    frame_cnt++;                     /* 全局帧计数,时间戳基准 */

    switch (wake_state) {
    case WAKE_OFF:
        break;

    case WAKE_FLASH:
        /* 闪烁两下: 亮-灭-亮-灭, 每个半周期 WAKE_FLASH_HALF_FRAMES 帧 */
        if (state_cnt >= (WAKE_FLASH_HALF_FRAMES * 4)) {
            wake_state = WAKE_ON;    /* 闪烁完成,红灯常亮 */
            red_led_write(true);
            state_cnt = 0;
        } else {
            int half = state_cnt / WAKE_FLASH_HALF_FRAMES;
            red_led_write((half % 2) == 0);   /* 亮-灭-亮-灭 */
            state_cnt++;
        }
        break;

    case WAKE_ON:
        /* 10秒保持: 无任何词刷新则超时熄灭 */
        if (state_cnt >= WAKE_HOLD_FRAMES) {
            wake_state = WAKE_OFF;
            red_led_write(false);
            hello_tick = -1;
            xiaojing_tick = -1;
            state_cnt = 0;
        } else {
            state_cnt++;
        }
        break;

    default:
        break;
    }
}
