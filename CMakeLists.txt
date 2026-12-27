# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

# Treader 版本号，显示在“关于 Treader”和概览页。/ Treader version shown on About and Overview.
set(PROJECT_VER "2.0.12")

# 板型：idf.py -DBOARD=<板型>（boards/ 下的目录名），或环境变量 TREADER_BOARD；都没给时是 read-pico，照旧
# idf.py build 编出来的还是小纸 Pico。用 tools/build_board.py 每块板各用一个构建目录。
# Board: idf.py -DBOARD=<board> (a directory under boards/) or the TREADER_BOARD environment variable; with neither it
# is read-pico, so a plain idf.py build still builds Read Pico. tools/build_board.py gives each board its own build
# directory.
if(NOT DEFINED BOARD)
    if(DEFINED ENV{TREADER_BOARD})
        set(BOARD $ENV{TREADER_BOARD})
    else()
        set(BOARD read-pico)
    endif()
endif()
set(BOARD_DIR "${CMAKE_CURRENT_LIST_DIR}/boards/${BOARD}")
if(NOT EXISTS "${BOARD_DIR}/board.cmake")
    message(FATAL_ERROR "unknown board '${BOARD}': no boards/${BOARD}/board.cmake")
endif()
# board.cmake 给出 BOARD_TARGET（目标芯片）。/ board.cmake sets BOARD_TARGET (the chip).
include("${BOARD_DIR}/board.cmake")
set(IDF_TARGET ${BOARD_TARGET})

# 组件：系统在 components/（自动找到），芯片驱动在 drivers/，板子自己的在 boards/<板型>/components/。只编 main 用到的
# 组件（下面的 MINIMAL_BUILD），drivers/ 里这块板没用的驱动不进固件。/ Components: the system in components/ (found
# automatically), chip drivers in drivers/, the board's own in boards/<board>/components/. Only what main needs is built
# (MINIMAL_BUILD below), so drivers this board does not use stay out of the firmware.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/drivers" "${BOARD_DIR}/components")

# 配置：共用的 sdkconfig.defaults 加上板子的。命令行给了 -DSDKCONFIG_DEFAULTS（比如 sdkconfig.ci）就用命令行的。
# Configuration: the shared sdkconfig.defaults plus the board's. A -DSDKCONFIG_DEFAULTS on the command line (such as
# sdkconfig.ci) wins.
if(NOT SDKCONFIG_DEFAULTS)
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults" "${BOARD_DIR}/sdkconfig.defaults")
    # 耗时诊断固件再叠上任务运行统计（sdkconfig.perf）。/ The timing diagnostic build adds task run-time statistics
    # (sdkconfig.perf) on top.
    if(TREADER_PERF_DIAG)
        list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.perf")
    endif()
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# "Trim" the build. Include the minimal set of components, main, and anything it depends on.
idf_build_set_property(MINIMAL_BUILD ON)
# 组件在早期展开依赖时看不到上面的普通变量，板型经构建属性交给 main（main/CMakeLists.txt 按它决定编不编 main/pico/）。
# Components cannot see the plain variables above while their requirements expand early, so the board reaches main as
# a build property (main/CMakeLists.txt uses it to decide whether main/pico/ is built).
idf_build_set_property(TREADER_BOARD ${BOARD})
# 板子自己的高压轨空闲保持时间（board.cmake 的 BOARD_RAILS_IDLE_MS，见 main/display.c）。/ The board's own rail idle
# hold time (BOARD_RAILS_IDLE_MS in board.cmake; see main/display.c).
if(DEFINED BOARD_RAILS_IDLE_MS)
    idf_build_set_property(COMPILE_DEFINITIONS "BOARD_RAILS_IDLE_MS=${BOARD_RAILS_IDLE_MS}" APPEND)
endif()
# 板子自己的 GC16 升级间隔（board.cmake 的 BOARD_GC16_EVERY，见 main/app/app_config.h）。/ The board's own GC16
# promotion interval (BOARD_GC16_EVERY in board.cmake; see main/app/app_config.h).
if(DEFINED BOARD_GC16_EVERY)
    idf_build_set_property(COMPILE_DEFINITIONS "BOARD_GC16_EVERY=${BOARD_GC16_EVERY}" APPEND)
endif()
# 板子自己的图片色调伽马（board.cmake 的 BOARD_IMAGE_GAMMA，见 main/book/book_image.c）；不设就不调。/ The board's own
# picture tone gamma (BOARD_IMAGE_GAMMA in board.cmake; see main/book/book_image.c); unset means no change.
if(DEFINED BOARD_IMAGE_GAMMA)
    idf_build_set_property(COMPILE_DEFINITIONS "BOARD_IMAGE_GAMMA=${BOARD_IMAGE_GAMMA}" APPEND)
endif()
# 板子在发布文件名里的标记（board.cmake 的 BOARD_OTA_TAG，见 components/treader_net/include/treader_net.h）。/ The
# board's tag in release file names (BOARD_OTA_TAG in board.cmake; see components/treader_net/include/treader_net.h).
if(DEFINED BOARD_OTA_TAG)
    idf_build_set_property(COMPILE_DEFINITIONS "BOARD_OTA_TAG=${BOARD_OTA_TAG}" APPEND)
endif()
# 番茄版：-DTREADER_FANQIE=1（tools/build_board.py 的 --fanqie）。和普通版同一份代码、同一个版本号，只多编进番茄小说
# （main/fanqie/）；发布文件名多一段 fanqie-，在线升级只找自己这一版的包。
# The Fanqie edition: -DTREADER_FANQIE=1 (--fanqie in tools/build_board.py). The same code and version as the regular
# edition, with Fanqie novels (main/fanqie/) built in on top; its release file names carry an extra fanqie- and the
# online upgrade only looks for its own edition.
idf_build_set_property(TREADER_FANQIE "${TREADER_FANQIE}")
# 项目名和输出文件名（Read_Pico.bin）照旧：发布和升级都认这个名字。番茄版用另一个项目名，TF 卡升级和网页刷机据此分得清，
# 已经发布的普通版也会拒绝它。
# The project and output names (Read_Pico.bin) stay as they were: releases and upgrades look for that name. The Fanqie
# edition has its own project name, which tells the two apart for TF card upgrades and the web flasher; regular
# firmware already released refuses it too.
if(TREADER_FANQIE)
    idf_build_set_property(COMPILE_DEFINITIONS "TREADER_FANQIE=1" APPEND)
    project(Read_Pico_Fanqie)
else()
    project(Read_Pico)
endif()

# 固件描述时间统一为 UTC，与概览页标识一致；保留已有编译缓存启动器。
# Compile app-description timestamps in UTC to match Overview; preserve any compiler-cache launcher.
idf_component_get_property(app_desc_lib esp_app_format COMPONENT_LIB)
get_target_property(app_desc_launcher ${app_desc_lib} C_COMPILER_LAUNCHER)
if(NOT app_desc_launcher)
    set(app_desc_launcher "")
endif()
set(app_desc_utc_launcher "${CMAKE_COMMAND}" -E env TZ=UTC)
if(app_desc_launcher)
    list(APPEND app_desc_utc_launcher ${app_desc_launcher})
endif()
set_property(TARGET ${app_desc_lib} PROPERTY C_COMPILER_LAUNCHER "${app_desc_utc_launcher}")
