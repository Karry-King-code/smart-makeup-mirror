#include <stdint.h>

#define LED_LOW_LEVEL_LIGHT     0   // default
#define LED_HIGH_LEVEL_LIGHT    1

#define LED_LIGHT_MODE      LED_HIGH_LEVEL_LIGHT

void led_ctrl_init(void);
int led_ctrl(uint16_t cmd);
void led_loop(void);
