#include "include.h"
#include "led_ctrl.h"

// ============================================================
// 旧板（测试板）LED 定义
//   PA4 (J11) → 蓝灯   = 暖色光
//   PA7 (J9)  → 绿灯   = 白色光
//   暖色+白色 = 自然光
// ============================================================

#define LED_FLASH_TIMES     240

#define LED_BLUE            IO_PA4   // 蓝灯 / 暖色
#define LED_GREEN           IO_PA7   // 绿灯 / 白色

#define BLUE_CH             0        // timer_pwm_init 第1路
#define GREEN_CH            1        // timer_pwm_init 第2路

#define TIMER_FREC          25000

extern void timer_pwm_init(u8 io1, u8 io2, u8 io3, u8 io4, u32 fre, u32 duty);
extern void set_timer_pwm_duty(u8 num, u32 duty);

enum BIIGHTNESS_LEVEL {
    BRIGHTNESS_OFF = 0,
    BRIGHTNESS_LEVEL_1,   // 20%
    BRIGHTNESS_LEVEL_2,   // 40%
    BRIGHTNESS_LEVEL_3,   // 60% 中等亮度
    BRIGHTNESS_LEVEL_4,   // 80%
    BRIGHTNESS_LEVEL_5,   // 100% 最高
    BRIGHTNESS_MAX
};

#if (LED_LIGHT_MODE == LED_LOW_LEVEL_LIGHT)
static const int brightness_level_arr[BRIGHTNESS_MAX] = {100, 80, 60, 40, 20, 0};
#else
static const int brightness_level_arr[BRIGHTNESS_MAX] = {0, 20, 40, 60, 80, 100};
#endif

enum COLOR_INDEX {
    COLOR_NONE = 0,
    COLOR_WARM,           // 暖色光 = 蓝灯
    COLOR_COOL,           // 白色光 = 绿灯
    COLOR_NATURAL,        // 自然光 = 蓝+绿
};

typedef struct {
    bool on;
    uint8_t color_index;
    uint8_t brightness_level;
    int brightness_val;
    bool music_beat_mode;        /* 音乐律动模式 */
} led_handle_t;

typedef enum {
    LED_TIMER_DEFAULT = 0,
    LED_TIMER_10MIN,
    LED_TIMER_30MIN,
    LED_TIMER_60S,          /* 睡眠模式: 60s 自动关灯 */
} led_timer_status;

static led_timer_status led_status = LED_TIMER_DEFAULT;
volatile bool time_set_flag = false;
static led_handle_t led_handle = {0};

int led_tick = 0;
static u16 beat_step = 0;          /* 音乐律动步进计数（led_loop 每调用一次推进一步） */

static int duty_half(int val)
{
    return val / 2;
}

static void pwm_apply_color(led_handle_t *handle, int duty)
{
    int off = brightness_level_arr[BRIGHTNESS_OFF];

    if (!handle->on || duty <= 0) {
        set_timer_pwm_duty(BLUE_CH, off);
        set_timer_pwm_duty(GREEN_CH, off);
        return;
    }

    if (handle->color_index == COLOR_NATURAL) {
        int half = duty_half(duty);
        set_timer_pwm_duty(BLUE_CH, half);
        set_timer_pwm_duty(GREEN_CH, half);
    } else if (handle->color_index == COLOR_WARM) {
        set_timer_pwm_duty(BLUE_CH, duty);
        set_timer_pwm_duty(GREEN_CH, off);
    } else if (handle->color_index == COLOR_COOL) {
        set_timer_pwm_duty(BLUE_CH, off);
        set_timer_pwm_duty(GREEN_CH, duty);
    } else {
        set_timer_pwm_duty(BLUE_CH, off);
        set_timer_pwm_duty(GREEN_CH, off);
    }
}

static int led_update(led_handle_t *handle)
{
    if ((handle == NULL) || (handle->brightness_level >= BRIGHTNESS_MAX)) {
        return 1;
    }

    handle->brightness_val = brightness_level_arr[handle->brightness_level];
    if (handle->on) {
        pwm_apply_color(handle, handle->brightness_val);
    } else {
        pwm_apply_color(handle, 0);
    }
    return 0;
}

/* 上电首次开灯默认：白光(绿通道) + 最大亮度(5档=100%)。
 * 之后开灯恢复关灯前状态(颜色+亮度)，不重置 */
static void led_apply_poweron_default(led_handle_t *handle)
{
    handle->color_index = COLOR_COOL;
    handle->brightness_level = BRIGHTNESS_LEVEL_5;
    handle->brightness_val = brightness_level_arr[BRIGHTNESS_LEVEL_5];
}

static int led_yw_on(led_handle_t *handle)
{
    if (handle == NULL) {
        return 1;
    }
    /* 开灯恢复关灯前状态: led_yw_off 只清 on 标志,颜色/亮度保留在
     * handle 中; 上电首次的状态由 led_ctrl_init 预设(白光+100%) */
    handle->on = true;
    return led_update(handle);
}

static int led_yw_off(led_handle_t *handle)
{
    if (handle == NULL) {
        return 1;
    }
    handle->on = false;
    handle->music_beat_mode = false;
    return led_update(handle);
}

static int led_change_color(led_handle_t *handle)
{
    if ((handle == NULL) || (!handle->on)) {
        return 1;
    }

    if (handle->color_index == COLOR_NATURAL) {
        handle->color_index = COLOR_WARM;
    } else if (handle->color_index == COLOR_WARM) {
        handle->color_index = COLOR_COOL;
    } else {
        handle->color_index = COLOR_NATURAL;
    }
    return led_update(handle);
}

static int led_set_color(led_handle_t *handle, uint8_t color)
{
    if ((handle == NULL) || (!handle->on)) {
        return 1;
    }
    handle->color_index = color;
    return led_update(handle);
}

static int led_set_level(led_handle_t *handle, uint8_t level)
{
    if ((handle == NULL) || (!handle->on)) {
        return 1;
    }
    if (level < BRIGHTNESS_LEVEL_1) {
        level = BRIGHTNESS_LEVEL_1;
    }
    if (level > BRIGHTNESS_LEVEL_5) {
        level = BRIGHTNESS_LEVEL_5;
    }
    handle->brightness_level = level;
    return led_update(handle);
}

static void led_limit_flash(led_handle_t *handle)
{
    int cur = handle->brightness_val;
    delay_ms(LED_FLASH_TIMES);
    pwm_apply_color(handle, 0);
    delay_ms(LED_FLASH_TIMES);
    pwm_apply_color(handle, cur);
}

static int led_dec_bright(led_handle_t *handle)
{
    if (!handle->on) {
        return 1;
    }

    if (handle->brightness_level > BRIGHTNESS_LEVEL_1) {
        handle->brightness_level--;
        return led_update(handle);
    }

    handle->brightness_level = BRIGHTNESS_LEVEL_1;
    handle->brightness_val = brightness_level_arr[BRIGHTNESS_LEVEL_1];
    led_limit_flash(handle);
    return 0;
}

static int led_inc_bright(led_handle_t *handle)
{
    if (!handle->on) {
        return 1;
    }

    if (handle->brightness_level < BRIGHTNESS_LEVEL_5) {
        handle->brightness_level++;
        return led_update(handle);
    }

    handle->brightness_level = BRIGHTNESS_LEVEL_5;
    handle->brightness_val = brightness_level_arr[BRIGHTNESS_LEVEL_5];
    led_limit_flash(handle);
    return 0;
}

static int led_warn_flash(led_handle_t *handle, int flash_num)
{
    int i;
    int cur;

    if (!handle->on) {
        return 1;
    }

    cur = handle->brightness_val;
    for (i = 0; i < flash_num; i++) {
        delay_ms(LED_FLASH_TIMES);
        pwm_apply_color(handle, 0);
        delay_ms(LED_FLASH_TIMES);
        pwm_apply_color(handle, cur);
    }
    return 0;
}

static void led_clear_timer(void)
{
    led_status = LED_TIMER_DEFAULT;
    time_set_flag = false;
    led_tick = 0;
}

void led_ctrl_init(void)
{
    /* 保留开灯默认参数(唤醒后"打开灯光"用),但初始状态为灭:
     * 烧录上电后蓝绿灯全灭,只有唤醒成功后才能通过命令点亮 */
    led_apply_poweron_default(&led_handle);
    led_handle.on = false;
    led_tick = 0;
    led_clear_timer();

    /* io3/io4=0：跳过第3/4路 PWM 映射 */
    timer_pwm_init(LED_BLUE, LED_GREEN, 0, 0, TIMER_FREC, led_handle.brightness_val);

    GPIOADRV |= BIT(LED_BLUE - 1);
    GPIOADRV |= BIT(LED_GREEN - 1);

    led_update(&led_handle);
    my_printf("led_init: BLUE=PA4 GREEN=PA7\n");
}

int led_ctrl(uint16_t cmd)
{
    int retval = 0;

    /* 548 库 kw_string2[] 索引 (28条)：
     * 0=你好(唤醒词) 1=小镜(唤醒词) 2=小镜小镜(唤醒词)
     * 3=我回来了 4=打开灯光 5=我出去了 6=关闭灯光
     * 7=白光灯 8=白色灯光 9=打开白光
     * 10=黄光灯 11=黄色灯光 12=打开黄光
     * 13=中性灯 14=中性光 15=打开中性光
     * 16=暗一点 17=调暗一点 18=亮一点 19=调亮一点
     * 20=最大亮度 21=灯光最亮 22=最小亮度 23=灯光最暗
     * 24=睡觉模式 25=睡眠模式 26=定时模式 27=开始定时
     */
    /* 本轮实现以下 11 组功能；其余词条识别到但暂不动作（default 忽略），
     * 后续按用户要求逐步添加 */

    /* 睡眠(60s)/定时(30min)倒计时内：其他命令词(除24/25睡眠、26/27定时命令外)
     * 取消自动关灯定时, 命令本身照常执行——重新说定时命令才重新计时。
     * 唤醒词(0/1/2)不会流到此函数,天然不影响定时 */
    if ((led_status == LED_TIMER_60S) || (led_status == LED_TIMER_30MIN)) {
        if ((cmd != 24) && (cmd != 25) && (cmd != 26) && (cmd != 27)) {
            led_clear_timer();
        }
    }

    switch (cmd) {
    case 3:   /* 我回来了 */
    case 4:   /* 打开灯光 */
        retval = led_yw_on(&led_handle);
        break;

    case 5:   /* 我出去了 */
    case 6:   /* 关闭灯光 */
        retval = led_yw_off(&led_handle);
        led_clear_timer();
        break;

    case 7:   /* 白光灯 */
    case 8:   /* 白色灯光 */
    case 9:   /* 打开白光 */
        if (!led_handle.on) {
            led_yw_on(&led_handle);          /* 灭灯: 先开灯(恢复上次亮度)再切色 */
        }
        retval = led_set_color(&led_handle, COLOR_COOL);   /* 切白光=绿通道,亮度不变 */
        break;

    case 10:  /* 黄光灯 */
    case 11:  /* 黄色灯光 */
    case 12:  /* 打开黄光 */
        if (!led_handle.on) {
            led_yw_on(&led_handle);          /* 灭灯: 先开灯(恢复上次亮度)再切色 */
        }
        retval = led_set_color(&led_handle, COLOR_WARM);   /* 切黄光=蓝通道,亮度不变 */
        break;

    case 13:  /* 中性灯 */
    case 14:  /* 中性光 */
    case 15:  /* 打开中性光 */
        if (!led_handle.on) {
            led_yw_on(&led_handle);          /* 灭灯: 先开灯(恢复上次亮度)再切色 */
        }
        retval = led_set_color(&led_handle, COLOR_NATURAL); /* 切中性光=蓝绿,亮度不变 */
        break;

    case 16:  /* 暗一点 */
    case 17:  /* 调暗一点 */
        retval = led_dec_bright(&led_handle);
        break;

    case 18:  /* 亮一点 */
    case 19:  /* 调亮一点 */
        retval = led_inc_bright(&led_handle);
        break;

    case 20:  /* 最大亮度 */
    case 21:  /* 灯光最亮（与最大亮度相同效果） */
        if (led_handle.on && led_handle.brightness_level >= BRIGHTNESS_LEVEL_5) {
            led_limit_flash(&led_handle);
        } else {
            retval = led_set_level(&led_handle, BRIGHTNESS_LEVEL_5);
        }
        break;
    case 22:  /* 最小亮度 */
    case 23:  /* 灯光最暗（与最小亮度相同效果） */
        if (led_handle.on && led_handle.brightness_level <= BRIGHTNESS_LEVEL_1) {
            led_limit_flash(&led_handle);
        } else {
            retval = led_set_level(&led_handle, BRIGHTNESS_LEVEL_1);
        }
        break;

    case 24:  /* 睡觉模式 */
    case 25:  /* 睡眠模式 */
        /* 睡眠模式: 绿光(同"打开黄光"=COLOR_WARM/PA4) + 20%亮度, 60s后自动关灯。
         * 仅唤醒状态下可执行(命令门控在 bsp_asr.c);
         * 睡眠倒计时内听到其他命令词 → 取消定时且命令照常执行, 需重说本命令重新计时 */
        if (!led_handle.on) {
            led_yw_on(&led_handle);              /* 灭灯时先开灯(恢复上次状态) */
        }
        led_set_color(&led_handle, COLOR_WARM);
        led_set_level(&led_handle, BRIGHTNESS_LEVEL_1);
        led_status = LED_TIMER_60S;
        time_set_flag = true;
        led_tick = 0;
        led_limit_flash(&led_handle);    /* 闪烁1下: 提示已听进去并进入睡眠 */
        break;

    case 26:  /* 定时模式 */
    case 27:  /* 开始定时 */
        /* 定时模式: 保持当前灯光状态不变, 30分钟后自动关灯。
         * 仅亮灯状态可执行(灭灯无反应);
         * 倒计时内其他命令词 → 取消定时且命令照常执行, 重说本命令重新计30分钟 */
        if (!led_handle.on) {
            break;                       /* 灭灯: 无反应 */
        }
        led_status = LED_TIMER_30MIN;
        time_set_flag = true;
        led_tick = 0;
        led_limit_flash(&led_handle);    /* 闪烁1下: 提示已听进去并进入定时 */
        break;

    /* 唤醒词(0/1/2)：识别到但不动作 */
    default:
        break;
    }

    return retval;
}

#if 0
/* ============================================================
 * 以下为 466 库（旧 35 词）时期的 led_ctrl() 原始 case 表，
 * 2026-08-12 因切换 548 库(28词)索引重写，此表已废弃。
 * 保留供回溯参考，不参与编译。
 * ============================================================ */
int led_ctrl_466_old(uint16_t cmd)
{
    int retval = 0;

    /* 466 库 kw_string2[] 索引 (35条)：
     * 0=小小(忽略) 1=开灯 2=打开电灯 3=打开小夜灯 4=回来了
     * 5=关灯 6=关闭电灯 7=关闭小夜灯 8=出去了 9=睡觉了
     * 10=变颜色 11=换颜色
     * 12=最大亮度 13=最小亮度 14=中等亮度
     * 15=设置定时 16=定时十分钟 17=定时半小时 18=定时一小时 19=取消定时
     * 20=音乐模式 21=音乐律动 22=七彩变色 23=呼吸变色
     * 24=白色 25=红色 26=蓝色 27=绿色 28=紫色 29=青色 30=黄色
     * 31=亮一点 32=暗一点 33=瓜灯 34=光灯
     */
    /* 任何非"音乐律动"命令都先退出律动模式（关灯/开灯/调色等立即生效，
     * 不需要新增中断——KWS 命令本身就在 SDADC 回调里即时分发） */
    if (cmd != 21) {
        led_handle.music_beat_mode = false;
    }

    switch (cmd) {
    case 1:   /* 开灯 */
    case 2:   /* 打开电灯 */
    case 3:   /* 打开小夜灯 */
    case 4:   /* 回来了 */
        retval = led_yw_on(&led_handle);
        break;

    case 5:   /* 关灯 */
    case 6:   /* 关闭电灯 */
    case 7:   /* 关闭小夜灯 */
    case 8:   /* 出去了 */
    case 9:   /* 睡觉了 */
    case 33:  /* 瓜灯 */
    case 34:  /* 光灯 */
        retval = led_yw_off(&led_handle);
        led_clear_timer();
        break;

    case 10:  /* 变颜色 */
    case 11:  /* 换颜色 */
    case 22:  /* 七彩变色 */
    case 23:  /* 呼吸变色 */
        retval = led_change_color(&led_handle);
        break;

    case 31:  /* 亮一点 */
        retval = led_inc_bright(&led_handle);
        break;
    case 32:  /* 暗一点 */
        retval = led_dec_bright(&led_handle);
        break;

    case 24:  /* 白色 = 冷色 */
        retval = led_set_color(&led_handle, COLOR_COOL);
        break;
    case 26:  /* 蓝色 = 暖色 */
    case 30:  /* 黄色 = 暖色 */
        retval = led_set_color(&led_handle, COLOR_WARM);
        break;
    case 14:  /* 中等亮度 = 3档 */
        retval = led_set_level(&led_handle, BRIGHTNESS_LEVEL_3);
        break;

    case 12:  /* 最大亮度 = 5档 */
        if (led_handle.on && led_handle.brightness_level >= BRIGHTNESS_LEVEL_5) {
            led_limit_flash(&led_handle);
        } else {
            retval = led_set_level(&led_handle, BRIGHTNESS_LEVEL_5);
        }
        break;
    case 13:  /* 最小亮度 = 1档 */
        if (led_handle.on && led_handle.brightness_level <= BRIGHTNESS_LEVEL_1) {
            led_limit_flash(&led_handle);
        } else {
            retval = led_set_level(&led_handle, BRIGHTNESS_LEVEL_1);
        }
        break;

    case 16:  /* 定时十分钟 */
        led_status = LED_TIMER_10MIN;
        time_set_flag = true;
        led_tick = 0;
        led_warn_flash(&led_handle, 1);
        break;
    case 17:  /* 定时半小时 */
        led_status = LED_TIMER_30MIN;
        time_set_flag = true;
        led_tick = 0;
        led_warn_flash(&led_handle, 2);
        break;
    case 18:  /* 定时一小时 (复用30分钟定时器) */
    case 15:  /* 设置定时 (复用30分钟定时器) */
        led_status = LED_TIMER_30MIN;
        time_set_flag = true;
        led_tick = 0;
        led_warn_flash(&led_handle, 2);
        break;

    case 21:  /* "音乐律动" → 进入律动模式 */
        led_handle.music_beat_mode = true;
        led_handle.on = true;
        beat_step = 0;                      /* 从头开始：先蓝灯 */
        break;

    case 19:  /* 取消定时 */
        led_clear_timer();
        led_warn_flash(&led_handle, 1);
        break;

    /* 暂不实现：0=小小(疑似) 20=音乐模式
     * 25=红色 27=绿色 28=紫色 29=青色
     */
    default:
        break;
    }

    return retval;
}
#endif

void led_loop(void)
{
    static led_timer_status led_status_last = LED_TIMER_DEFAULT;

    if (!led_handle.on) {
        if (led_status != LED_TIMER_DEFAULT) {
            led_status = LED_TIMER_DEFAULT;
            led_status_last = led_status;
            led_tick = 0;
        }
        return;
    }

    if (led_status != led_status_last) {
        led_status_last = led_status;
        led_tick = 0;
    }

    if (led_status != LED_TIMER_DEFAULT) {
        if (LED_TIMER_10MIN == led_status) {
            if (led_tick >= 10 * 60 * 1000) {
                led_status = LED_TIMER_DEFAULT;
                time_set_flag = false;
                led_yw_off(&led_handle);
                led_tick = 0;
            }
        } else if (LED_TIMER_30MIN == led_status) {
            if (led_tick >= 30 * 60 * 1000) {
                led_status = LED_TIMER_DEFAULT;
                time_set_flag = false;
                led_yw_off(&led_handle);
                led_tick = 0;
            }
        } else if (LED_TIMER_60S == led_status) {
            /* 睡眠模式: 60s 到点自动关灯 */
            if (led_tick >= 60 * 1000) {
                led_status = LED_TIMER_DEFAULT;
                time_set_flag = false;
                led_yw_off(&led_handle);
                led_tick = 0;
            }
        }
    }

    /* 音乐律动：非阻塞步进状态机。
     * led_loop 由 asr_sdadc_process 以 SDADC 帧率(~24~48ms)周期调用，每次推进一步。
     * 注意：不能用 led_tick 做时间基准——它被 time_set_flag 门控，非定时状态下冻结，
     * 会导致相位永远停在 0（蓝灯常亮不动的 bug 根因）。
     * 64 步一个循环：0~11 蓝亮 → 12~23 绿亮 → 24~63 双闪（约 1.5~3 秒一轮） */
    if (led_handle.music_beat_mode && led_handle.on) {
        int v = led_handle.brightness_val;      /* 沿用当前亮度档位 */
        u16 phase = beat_step % 64;
        if (phase < 12) {                       /* 蓝亮 */
            set_timer_pwm_duty(BLUE_CH, v);
            set_timer_pwm_duty(GREEN_CH, 0);
        } else if (phase < 24) {                /* 绿亮 */
            set_timer_pwm_duty(BLUE_CH, 0);
            set_timer_pwm_duty(GREEN_CH, v);
        } else {                                /* 双闪：5步亮 / 5步灭 */
            u16 sub = (phase - 24) % 10;
            if (sub < 5) {
                set_timer_pwm_duty(BLUE_CH, v);
                set_timer_pwm_duty(GREEN_CH, v);
            } else {
                set_timer_pwm_duty(BLUE_CH, 0);
                set_timer_pwm_duty(GREEN_CH, 0);
            }
        }
        beat_step++;
    }
}

// TEMP_DISABLED_FOR_DEBUG: key control functions
// void key1_shortpress_ctrl(void) { }
// void key2_shortpress_ctrl(void) { }
