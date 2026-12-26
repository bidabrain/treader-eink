# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
# 番茄版的默认服务器：项目根目录 local.properties（不入库）或同名环境变量里的 DOWNLOADER_URL、DOWNLOADER_PASSWORD 和
# STORE_URL，都没有就编出没有默认下载器的固件。前两个异或混淆后写进构建目录的 fanqie_default.h，固件里没有明文；这只防
# 顺手翻看，不是加密。
# The Fanqie edition's default servers: DOWNLOADER_URL, DOWNLOADER_PASSWORD and STORE_URL from local.properties in the
# project root (untracked) or environment variables of the same names; with none the firmware has no default downloader.
# The first two are XOR-obfuscated into fanqie_default.h in the build directory so no plain text sits in the firmware;
# that only stops casual reading and is not encryption.
#
# treader_fanqie_default(<项目根目录 / project root> <输出目录 / output directory>)

function(treader_fanqie_bytes text key out_var)
    string(HEX "${text}" hex)
    string(LENGTH "${hex}" len)
    set(bytes "")
    set(i 0)
    while(i LESS len)
        string(SUBSTRING "${hex}" ${i} 2 byte)
        math(EXPR at "${i} % 64")
        string(SUBSTRING "${key}" ${at} 2 k)
        math(EXPR v "0x${byte} ^ 0x${k}")
        string(APPEND bytes "${v},")
        math(EXPR i "${i} + 2")
    endwhile()
    math(EXPR n "${len} / 2")
    set(${out_var} "${bytes}" PARENT_SCOPE)
    set(${out_var}_len ${n} PARENT_SCOPE)
endfunction()

function(treader_fanqie_default root out_dir)
    set(props "${root}/local.properties")
    set(text "")
    if(EXISTS "${props}")
        file(READ "${props}" text)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${props}")
    endif()
    foreach(name DOWNLOADER_URL DOWNLOADER_PASSWORD STORE_URL)
        set(value "$ENV{${name}}")
        if(text MATCHES "(^|\n)[ \t]*${name}[ \t]*[=:][ \t]*([^\r\n]*)")
            set(value "${CMAKE_MATCH_2}")
            # properties 转义：\: \= \\ / Properties escapes
            string(REPLACE [=[\:]=] ":" value "${value}")
            string(REPLACE [=[\=]=] "=" value "${value}")
            string(REPLACE [=[\\]=] [=[\]=] value "${value}")
        endif()
        string(STRIP "${value}" value)
        set(${name} "${value}")
    endforeach()
    # 地址和设备上填的一样整理：去掉末尾斜杠，没写协议的补 https://，榜单地址截到站点根。/ Tidied like addresses entered on
    # the device: no trailing slash, https:// when no scheme is given, and the rank address cut to the site root.
    foreach(name DOWNLOADER_URL STORE_URL)
        string(REGEX REPLACE "/+$" "" ${name} "${${name}}")
        if(${name} AND NOT ${name} MATCHES "^https?://")
            set(${name} "https://${${name}}")
        endif()
    endforeach()
    string(REGEX REPLACE "/api/.*$" "" STORE_URL "${STORE_URL}")
    if(NOT STORE_URL)
        set(STORE_URL "https://bidabrain.github.io/FanqieRankTracker")
    endif()
    # 钥匙由内容推出：内容不变文件就不变，不会每次都重编。/ The key derives from the content, so an unchanged content leaves
    # the file unchanged and nothing rebuilds.
    string(SHA256 key "treader|${DOWNLOADER_URL}|${DOWNLOADER_PASSWORD}")
    treader_fanqie_bytes("${DOWNLOADER_URL}" "${key}" url)
    treader_fanqie_bytes("${DOWNLOADER_PASSWORD}" "${key}" pass)
    set(key_bytes "")
    foreach(i RANGE 0 62 2)
        string(SUBSTRING "${key}" ${i} 2 k)
        string(APPEND key_bytes "0x${k},")
    endforeach()
    set(unused "__attribute__((unused))")
    set(body "// 构建时生成，勿入库。/ Generated at build time; do not commit.\n#pragma once\n#include <stdint.h>\n")
    string(APPEND body "#define FQ_DEFAULT_URL_LEN ${url_len}\n#define FQ_DEFAULT_PASS_LEN ${pass_len}\n")
    string(APPEND body "#define FQ_DEFAULT_STORE \"${STORE_URL}\"\n")
    string(APPEND body "static const uint8_t FQ_DEFAULT_KEY[32] ${unused} = {${key_bytes}};\n")
    string(APPEND body "static const uint8_t FQ_DEFAULT_URL[] ${unused} = {${url}0};\n")
    string(APPEND body "static const uint8_t FQ_DEFAULT_PASS[] ${unused} = {${pass}0};\n")
    file(CONFIGURE OUTPUT "${out_dir}/fanqie_default.h" CONTENT "${body}" @ONLY)
    # 只说有没有，不打内容。/ Say only whether there is one, never its content.
    if(url_len GREATER 0)
        message(STATUS "Fanqie edition: default downloader built in")
    else()
        message(STATUS "Fanqie edition: no default downloader")
    endif()
endfunction()
