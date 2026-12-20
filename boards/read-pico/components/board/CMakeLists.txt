# 小纸 Pico 的板级实现（tr_board.h）。include/pico_board.h 只给 main/pico/ 的出厂和设备页用。
# Read Pico's board implementation (tr_board.h). include/pico_board.h is for the factory and device pages in
# main/pico/ only.
idf_component_register(
    SRCS
        "board.c"
        "keys.c"
        "panel.c"
        "power.c"
    INCLUDE_DIRS "include"
    REQUIRES
        tr_board
        read_pico
    PRIV_REQUIRES
        read_pico_pmu
        read_pico_usb
        cst836u
        sc7a20h
        e0470_epaper_waveform
        epdiy
        esp_driver_gpio
        esp_hw_support
        esp_timer
        freertos
        log
)
