# SPDX-License-Identifier: Apache-2.0
# 联网：Wi-Fi、HTTPS、局域网代理、在线升级、后台任务。/ Networking: Wi-Fi, HTTPS, LAN proxy, online upgrade, background job.
idf_component_register(
    SRCS "net.c" "http.c" "proxy.c" "ota.c" "notes.c" "job.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES tr_i18n espressif__cjson read_pico_transfer esp_wifi esp_netif lwip esp_event esp_http_client esp-tls mbedtls
                  heap fatfs nvs_flash esp_timer
)

# 局域网代理：链接时拦截 lwIP 的 connect 和 getaddrinfo，见 proxy.c；INTERFACE 让最终固件也带上这两个选项。
# LAN proxy: intercept lwIP's connect and getaddrinfo at link time, see proxy.c; INTERFACE carries the options to the
# final firmware link.
# -u 把 proxy.o 从静态库里拉进来：它只被 esp-tls 的（已改名的）引用用到，否则链接顺序一变就找不到。
# -u pulls proxy.o out of the static library: only esp-tls's (renamed) references need it, so it would go missing
# whenever the link order changes.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lwip_connect" "-Wl,--wrap=lwip_getaddrinfo"
                      "-Wl,-u,__wrap_lwip_connect" "-Wl,-u,__wrap_lwip_getaddrinfo")

# 静态分析构建：idf.py -B build-analyze -DTREADER_ANALYZE=1 build
# Static-analysis build: idf.py -B build-analyze -DTREADER_ANALYZE=1 build
if(TREADER_ANALYZE)
    target_compile_options(${COMPONENT_LIB} PRIVATE -fanalyzer -fstack-usage -Wno-error)
endif()
