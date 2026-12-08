#pragma once
using gpio_num_t = int;
constexpr int GPIO_MODE_OUTPUT = 1;
extern int outputLevel;
inline int gpio_reset_pin(gpio_num_t) { return 0; }
inline int gpio_set_direction(gpio_num_t, int) { return 0; }
inline int gpio_set_level(gpio_num_t, int level) { outputLevel=level; return 0; }
