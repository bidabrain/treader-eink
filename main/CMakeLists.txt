# 硬件只经板级接口 tr_board（实现是这块板的 board 组件）。/ Hardware only through the board interface tr_board
# (implemented by this board's board component).
set(main_requires
    tr_board
    board
    read_pico_transfer
    read_pico_search
    read_pico_wifi_vault
    treader_net
    tr_i18n
    pinyin_ime
    hangul_ime
    espressif__qrcode
    epdiy
    fatfs
    wear_levelling
    bootloader_support
    spi_flash
    heap
    nvs_flash
    esp_hw_support
    esp_rom
    esp_driver_gpio
    esp_driver_usb_serial_jtag
    esp_app_format
    app_update
    mbedtls
    esp_wifi
)
# 小纸 Pico 自己的出厂和设备页（main/pico/：关于本机、设备自检、出厂 VCOM 标定）直接用它的板级头文件，只在这块板上编；
# 别的板编 board_pages_none.c（没有这些页）。/ Read Pico's own factory and device pages (main/pico/: the device page,
# the self-test and factory VCOM calibration) use its board headers directly and build on that board only; other
# boards build board_pages_none.c (no such pages).
idf_build_get_property(treader_board TREADER_BOARD)
if(treader_board STREQUAL "read-pico")
    set(board_srcs
        "pico/pico_pages.c"
        "pico/app_home.c"
        "pico/app_selftest.c"
        "pico/pmu_selftest.c"
        "pico/vcom_setup.c"
    )
    set(board_dirs "pico")
    list(APPEND main_requires read_pico read_pico_pmu e0470_epaper_waveform cst836u sc7a20h)
else()
    set(board_srcs "board_pages_none.c")
    set(board_dirs)
endif()
# 番茄版多编的部分；普通版里没有这些文件，也没有它们的代码。/ What the Fanqie edition adds; the regular edition has neither
# these files nor their code.
idf_build_get_property(treader_fanqie TREADER_FANQIE)
if(treader_fanqie)
    set(edition_srcs "fanqie/fanqie_store.c" "fanqie/fanqie_net.c" "fanqie/fanqie_sync.c" "fanqie/fanqie_account.c"
        "apps/app_fanqie.c")
    set(edition_dirs "fanqie")
    list(APPEND main_requires espressif__cjson)
else()
    set(edition_srcs)
    set(edition_dirs)
endif()
idf_component_register(
    SRCS
        "app_main.c"
        "display.c"
        "heap_diag.c"
        "perf_diag.c"
        "mem_reclaim.c"
        "mem_pool.c"
        "sleep.c"
        "settings.c"
        "app/app_loop.c"
        "app/app_touch.c"
        "app/app_registry.c"
        "ui/ui_kit.c"
        "ui/ui_gesture.c"
        "ui/ui_wifi_qr.c"
        "ui/datamatrix.c"
        "ui/ui_menu.c"
        "ui/tr_ui.c"
        "ui/tr_kbd.c"
        "app/tr_nav.c"
        "app/tr_time.c"
        "app/tr_wifi.c"
        "app/tr_dict.c"
        "app/tr_reset.c"
        "book/card_wipe.c"
        "app/auto_turn.c"
        "apps/app_tr_settings.c"
        "apps/app_guide.c"
        "apps/app_lang.c"
        "apps/app_tr_home.c"
        "apps/app_tr_stats.c"
        "apps/app_tr_wall.c"
        "apps/app_tr_card.c"
        "apps/app_dict.c"
        "apps/app_tr_files.c"
        "apps/app_opds.c"
        "apps/app_tr_update.c"
        "apps/tr_pin.c"
        "apps/tr_lock.c"
        "apps/tr_tarot.c"
        "apps/app_book.c"
        "apps/app_transfer.c"
        "apps/app_usb.c"
        "apps/app_comic.c"
        "book/book_store.c"
        "book/comic_store.c"
        "book/book_progress.c"
        "book/recent_reads.c"
        "book/page_cache.c"
        "book/opds.c"
        "book/reading_stats.c"
        "book/book_source.c"
        "book/book_txt.c"
        "book/txt_index.c"
        "book/book_epub.c"
        "book/toc_detect.c"
        "book/book_mobi.c"
        "book/book_image.c"
        "book/book_cover.c"
        "book/book_jpegdec.c"
        "book/vendor/tjpgd.c"
        "book/vendor/jpegdec/jpegdec.c"
        "book/zip_reader.c"
        "book/dict.c"
        "book/html_text.c"
        "book/html_css.c"
        "book/book_layout.c"
        "book/hyphen_en.c"
        "book/gbk.c"
        "book/text_enc.c"
        "apps/app_font_pick.c"
        "apps/app_sleep.c"
        "font/ttf_font.c"
        ${board_srcs}
        ${edition_srcs}
    REQUIRES ${main_requires}
    INCLUDE_DIRS "." "app" "apps" "font" "ui" "book" ${board_dirs} ${edition_dirs}
    EMBED_FILES
        "assets/lock_4bpp.bin"
        "assets/logo_v.bin"
        "assets/logo_h.bin"
        "assets/builtin.ttf"
        "assets/builtin_ko.ttf"
    EMBED_TXTFILES
        "apps/wall_upload.html"
        "apps/wall_upload_en.html"
        "apps/wall_upload_ko.html"
)

if(treader_fanqie)
    include("${CMAKE_CURRENT_LIST_DIR}/fanqie/default_server.cmake")
    idf_build_get_property(treader_root PROJECT_DIR)
    treader_fanqie_default("${treader_root}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endif()

# 图片解码器碰到损坏的图会让有符号整数溢出，用 -fwrapv 把它定义为回绕（与原来生成的结果一致）。
# 上游 JPEGDEC 不按本仓库的告警标准写，只对它关掉告警。
# Image decoders overflow signed integers on corrupt images; -fwrapv defines that as wraparound (the same result as
# before). Upstream JPEGDEC is not written to this repo's warning bar, so its warnings are silenced.
set_source_files_properties("book/book_image.c" "book/vendor/tjpgd.c" PROPERTIES COMPILE_OPTIONS "-fwrapv")
set_source_files_properties("book/vendor/jpegdec/jpegdec.c" PROPERTIES COMPILE_OPTIONS "-w;-fwrapv")

# 静态分析构建：idf.py -B build-analyze -DTREADER_ANALYZE=1 build
# Static-analysis build: idf.py -B build-analyze -DTREADER_ANALYZE=1 build
if(TREADER_ANALYZE)
    target_compile_options(${COMPONENT_LIB} PRIVATE -fanalyzer -fstack-usage -Wno-error)
endif()

# PSRAM 占用诊断固件：idf.py -B build-diag -DTREADER_HEAP_DIAG=1 build，每分钟在串口打一次 PSRAM 清单（heap_diag.c）。
# PSRAM usage diagnostic build: idf.py -B build-diag -DTREADER_HEAP_DIAG=1 build prints a PSRAM report on the serial
# port every minute (heap_diag.c).
if(TREADER_HEAP_DIAG)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TREADER_HEAP_DIAG=1)
endif()

# 耗时诊断固件：idf.py -B build-perf -DTREADER_PERF_DIAG=1 build，串口 perf 标签打读卡、解压、解图、光栅化和刷屏耗时（perf_diag.h）。
# Timing diagnostic build: idf.py -B build-perf -DTREADER_PERF_DIAG=1 build prints card read, inflate, decode, raster
# and refresh times under the perf tag (perf_diag.h).
if(TREADER_PERF_DIAG)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TREADER_PERF_DIAG=1)
endif()
