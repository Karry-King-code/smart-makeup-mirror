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
} led_timer_status;

static led_timer_status led_status = LED_TIMER_DEFAULT;
volatile bool time_set_flag = false;
static led_handle_t led_handle = {0};

int led_tick = 0;

/* 音乐律动专用：直接控制 GPIO 而不走 PWM */
static void music_set_blue(int on)
{
    if (on) { GPIOASET = BIT(4); } else { GPIOACLR = BIT(4); }
}
static void music_set_green(int on)
{
    if (on) { GPIOASET = BIT(7); } else { GPIOACLR = BIT(7); }
}
static void music_init(void)
{
    GPIOAFEN &= ~BIT(4);
    GPIOAFEN &= ~BIT(7);
    GPIOADE  |=  BIT(4);
    GPIOADE  |=  BIT(7);
    GPIOADIR &= ~BIT(4);
    GPIOADIR &= ~BIT(7);
    GPIOADRV |=  BIT(4);
    GPIOADRV |=  BIT(7);
    music_set_blue(0);
    music_set_green(0);
}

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

/* 开灯默认：自然光 + 4档 */
static void led_apply_poweron_default(led_handle_t *handle)
{
    handle->color_index = COLOR_NATURAL;
    handle->brightness_level = BRIGHTNESS_LEVEL_4;
    handle->brightness_val = brightness_level_arr[BRIGHTNESS_LEVEL_4];
}

static int led_yw_on(led_handle_t *handle)
{
    if (handle == NULL) {
        return 1;
    }
    led_apply_poweron_default(handle);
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
    led_apply_poweron_default(&led_handle);
    led_handle.on = true;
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

    case 21:  /* "音乐律动" → 进入律动循环 */
        led_handle.music_beat_mode = true;
        led_handle.on = true;
        led_tick = 0;
        music_init();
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
        }
    }

    /* 音乐律动循环 (3秒一轮)
     *   [0~500ms]   蓝亮 绿灭
     *   [500~1000]  蓝灭 绿亮
     *   [1000~3000] 蓝绿同时闪4次 (亮250ms / 灭250ms)
     */
    if (led_handle.music_beat_mode && led_handle.on) {
        u32 phase = led_tick % 3000;
        if (phase < 500) {
            music_set_blue(1);  music_set_green(0);
        } else if (phase < 1000) {
            music_set_blue(0);  music_set_green(1);
        } else {
            u32 sub = (phase - 1000) / 500;
            u32 sub_phase = (phase - 1000) % 500;
            if (sub_phase < 250) {
                music_set_blue(1);  music_set_green(1);
            } else {
                music_set_blue(0);  music_set_green(0);
            }
            (void)sub;
        }
    }
}

// TEMP_DISABLED_FOR_DEBUG: key control functions
// void key1_shortpress_ctrl(void) { }
// void key2_shortpress_ctrl(void) { }
