/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：正文排版的渲染测试：中文（避头尾、两端对齐）、英文和韩文（在空格处断）的段落，用真实字体画。
 * English: Render bench for body typesetting: Chinese (line-start and line-end rules, justification), English and
 * Korean (breaking at spaces) paragraphs drawn with the real font.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include <string.h>

#include "book_layout.h"
#include "page_render.h"
#include "tr_ui.h"
#include "ui_kit.h"

const char* hr_page = "typeset";

static const char ZH[] =
    "　　他抬起头，看见窗外的雪已经停了。“你还记得吗？”她问，“那年冬天，我们在湖边走了一整夜。”\n"
    "　　他没有回答，只是把手里的书合上——书页间夹着一片早已干枯的银杏叶（那是她送他的第一件礼物）。"
    "远处传来钟声，一下，两下，三下……直到整座城市都安静下来。\n"
    "　　「也许，」他终于开口，「有些事情，本来就不需要记得。」";
static const char EN[] =
    "It was the best of times, it was the worst of times, it was the age of wisdom, it was the age of foolishness, "
    "it was the epoch of belief, it was the epoch of incredulity, it was the season of Light, it was the season of "
    "Darkness.\nThere were a king with a large jaw and a queen with a plain face, on the throne of England; there "
    "were a king with a large jaw and a queen with a fair face, on the throne of France. Extraordinarily-long-"
    "hyphenated-words should still break somewhere sensible.";
static const char KO[] =
    "어느 날 아침 그레고르 잠자가 불안한 꿈에서 깨어났을 때, 그는 침대 속에서 한 마리의 흉측한 벌레로 변해 있는 "
    "자신을 발견했다. 그는 철갑처럼 딱딱한 등을 대고 누워 있었는데, 고개를 약간 들자 둥글게 부풀어 오른 갈색의 "
    "배가 보였다.\n창밖에서는 빗방울이 창틀의 함석판을 두드리는 소리가 들려왔고, 그것이 그를 몹시 우울하게 만들었다.";

static void shot(const char* name, const char* text) {
    hr_no_bar_check();
    hr_allow_fit();
    ui_clear_page(hr_fb);
    const EpdRect body = {TR_MARGIN, TR_S(60), TR_W - 2 * TR_MARGIN, TR_H - TR_S(120)};
    const int px = TR_S(34);
    book_layout_set_style(160, 1, false, false, false);
    if (book_layout_build(text, strlen(text), body, px)) book_layout_draw_page(hr_fb, 0, body, px);
    hr_shot(name);
}

void hr_scenes(void) {
    shot("chinese", ZH);
    shot("english", EN);
    shot("korean", KO);
}
