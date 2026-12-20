# Metalio E-Ink4-Plus 的板级实现（tr_board.h）。代码照搬 TreaderOS 的 boards/metalio-e-ink4-plus（实机验过）。
# Metalio E-Ink4-Plus board implementation (tr_board.h). The code is taken from TreaderOS boards/metalio-e-ink4-plus
# (tested on hardware).
idf_component_register(
    SRCS
        "board.c"
        "metalio_sd.c"
        "metalio_sleep.c"
        "metalio_vcom.c"
        "metalio_vcom_cache.c"
    REQUIRES
        tr_board
    PRIV_REQUIRES
        treader_net
        nvs_flash
        epdiy
        e0470_epaper_waveform
        tps65185
        ft6336u
        bq27220
        cx25601n
        fca9555
        sc7a20h
        pcf8563
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_uart
        esp_driver_sdmmc
        sdmmc
        fatfs
        esp_hw_support
        esp_timer
        freertos
        log
)
