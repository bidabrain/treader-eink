/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：番茄主机测试用的默认服务器，地址 "http://def.test"、密码 "pw"，异或 1。
 * English: The default server for the Fanqie host test: address "http://def.test", password "pw", XORed with 1.
 */
#pragma once
#include <stdint.h>
#define X(c) ((c) ^ 1)
#define FQ_DEFAULT_URL_LEN 15
#define FQ_DEFAULT_PASS_LEN 2
#define FQ_DEFAULT_STORE "https://who.github.io/Ranks"
static const uint8_t FQ_DEFAULT_KEY[32] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
static const uint8_t FQ_DEFAULT_URL[] = {X('h'), X('t'), X('t'), X('p'), X(':'), X('/'), X('/'), X('d'),
                                         X('e'), X('f'), X('.'), X('t'), X('e'), X('s'), X('t'), 0};
static const uint8_t FQ_DEFAULT_PASS[] = {X('p'), X('w'), 0};
#undef X
