# Metalio E-Ink4-Plus 的板级实现（tr_board.h）。代码照搬 TreaderOS 的 boards/metalio-e-ink4-plus（实机验过）。
# Metalio E-Ink4-Plus board implementation (tr_board.h). The code is taken from TreaderOS boards/metalio-e-ink4-plus
# (tested on hardware).
idf_component_register(
    SRCS
        "board.c"
        "metalio_sd.c"
        "metalio_sleep.c"
        "metalio_usb.c"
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
        frontlight_pwm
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

# 数 USB 传书的读写量：包住 sdmmc 读写（同小纸 Pico 的 read_pico_usb）。/ Count USB transfer bytes by wrapping sdmmc
# reads and writes (as Read Pico's read_pico_usb).
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=sdmmc_read_sectors"
    "-Wl,--wrap=sdmmc_write_sectors")
