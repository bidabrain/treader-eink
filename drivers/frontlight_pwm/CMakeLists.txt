# 冷暖两路前光的 PWM 驱动。/ Two-channel (cool / warm) frontlight PWM driver.
idf_component_register(SRCS "frontlight_pwm.c" INCLUDE_DIRS "include" REQUIRES esp_driver_ledc)
