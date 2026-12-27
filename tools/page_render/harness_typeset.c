/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 中文：正文排版的渲染测试：中文（避头尾、两端对齐）、英文和韩文（在空格处断）的段落，用真实字体画。
 * English: Render bench for body typesetting: Chinese (line-start and line-end rules, justification), English and
 * Korean (breaking at spaces) paragraphs drawn with the real font.
 * 冻结：只在电脑上跑。/ Frozen: host-only.
 */
#include <stdio.h>
#include <stdlib.h>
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

static const char CSS[] =
    "<style>h2{text-align:center;margin-bottom:1em} p{text-indent:2em;margin:0} p.note{text-align:right;font-size:85%}"
    " .quote{font-style:italic} ol{margin-top:0.5em}</style>";
static const char ZH_HTML[] =
    "<h2>第一章 雪夜</h2><p>他抬起头，看见窗外的雪<b>已经停了</b>。“你还记得吗？”她问，“那年冬天，我们在湖边走了一整夜。”</p>"
    "<blockquote><p class='quote'>有些事情，本来就不需要记得。</p></blockquote>"
    "<p>书页间夹着一片<em>早已干枯</em>的银杏叶<sup>1</sup>，那是她送他的第一件礼物。</p>"
    "<ul><li>第一件礼物</li><li>最后一封信</li></ul><hr/><p class='note'>——写于冬至</p>";
static const char EN_HTML[] =
    "<h2>Chapter One: Snow</h2><p>He looked up and saw that the snow <b>had stopped</b>. \u201cDo you remember?\u201d she "
    "asked. \u201cThat winter we walked by the lake all night.\u201d</p>"
    "<blockquote><p class='quote'>Some things were never meant to be remembered.</p></blockquote>"
    "<p>Between the pages lay a <em>long-dried</em> ginkgo leaf<sup>1</sup>, the first gift she ever gave him.</p>"
    "<ol><li>The first gift</li><li>The last letter</li></ol><hr/><p class='note'>\u2014 Written at midwinter</p>";
static const char KO_HTML[] =
    "<h2>제1장 눈 내리는 밤</h2><p>그는 고개를 들어 창밖의 눈이 <b>이미 그쳤다는</b> 것을 보았다. “기억나요?” 그녀가 "
    "물었다. “그해 겨울, 우리는 호숫가를 밤새 걸었잖아요.”</p>"
    "<blockquote><p class='quote'>어떤 일들은 원래 기억할 필요가 없는 거예요.</p></blockquote>"
    "<p>책장 사이에는 <em>오래전에 말라 버린</em> 은행잎<sup>1</sup>이 끼워져 있었다.</p>"
    "<ul><li>첫 번째 선물</li><li>마지막 편지</li></ul><hr/><p class='note'>— 동짓날에 쓰다</p>";

// 图片环绕：靠右、靠左的浮动图和句中的小图标。/ Image wrap: right and left floats and a small icon mid-sentence.
static const char ZH_FLOAT[] =
    "<h2>第二章 湖边</h2><p><img style='float:right' src='w200h260'/>湖面结了一层薄冰，月光落在上面，像一块没有边的镜子。"
    "他们沿着湖岸慢慢地走，谁也没有先开口。远处的灯一盏一盏熄了，只剩下风吹过枯苇的声音。她忽然停下来，指着冰面下的一尾鱼，"
    "说它大概也在等春天。</p><p>他想起小时候，祖父总在这样的夜里点一盏<img src='w32h32'/>灯，坐在门口听雪。"
    "<img style='float:left' src='w170h170'/>那盏灯后来不知去了哪里，可是灯下的影子，他一直记得：佝偻的背，"
    "手里转着的两颗核桃，还有偶尔一声很轻的咳嗽。那时他以为冬天永远不会结束。</p>";
static const char EN_FLOAT[] =
    "<h2>Chapter Two: The Lake</h2><p><img style='float:right' src='w200h260'/>A thin sheet of ice covered the lake, "
    "and the moonlight lay on it like a mirror without edges. They walked slowly along the shore, neither of them "
    "speaking first. One by one the distant lamps went out, until only the wind in the dry reeds remained.</p>"
    "<p>He remembered how his grandfather lit a small <img src='w32h32'/> lamp on nights like this and sat by the door "
    "listening to the snow. <img style='float:left' src='w170h170'/>Where that lamp went he never learned, but he "
    "always remembered the shadow beneath it: the bent back, two walnuts turning in one hand, and now and then a very "
    "quiet cough.</p>";
static const char KO_FLOAT[] =
    "<h2>제2장 호숫가</h2><p><img style='float:right' src='w200h260'/>호수 위에는 얇은 얼음이 덮여 있었고, 달빛은 그 위에 "
    "가장자리 없는 거울처럼 내려앉아 있었다. 두 사람은 호숫가를 따라 천천히 걸었고, 누구도 먼저 입을 열지 않았다. 먼 곳의 "
    "등불이 하나둘 꺼지고 마른 갈대를 스치는 바람 소리만 남았다.</p><p>그는 어린 시절 할아버지가 이런 밤이면 작은 "
    "<img src='w32h32'/> 등을 켜고 문가에 앉아 눈 소리를 듣던 일을 떠올렸다. <img style='float:left' src='w170h170'/>그 등이 "
    "어디로 갔는지는 끝내 알지 못했지만, 등 아래의 그림자는 늘 기억했다. 굽은 등, 손안에서 돌던 호두 두 알, 그리고 가끔 "
    "아주 작게 들리던 기침 소리.</p>";

// 假图：src 写成 wNNNhNNN，画一个带边框和对角渐变的灰图。/ Fake images: src reads wNNNhNNN; draw a framed gray
// gradient.
static void fake_pixels(html_text_t* t) {
    for (size_t b = 0; b < t->count; ++b)
        for (uint32_t r = 0; t->blocks[b].runs && r < t->blocks[b].run_count; ++r) {
            html_obj_t* o = t->blocks[b].runs[r].obj;
            unsigned w, h;
            if (!o || !o->src || sscanf(o->src, "w%uh%u", &w, &h) != 2) continue;
            o->pixels = malloc((size_t)w * h);
            if (!o->pixels) continue;
            o->width = (uint16_t)w;
            o->height = (uint16_t)h;
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x) {
                    const bool edge = x < 3 || y < 3 || x + 3 >= w || y + 3 >= h;
                    o->pixels[y * w + x] = edge ? 0x00 : (uint8_t)(0x60 + 0x90 * (x + y) / (w + h));
                }
        }
}

static void styled_shot(const char* name, const char* body) {
    hr_no_bar_check();
    hr_allow_fit();
    ui_clear_page(hr_fb);
    static char html[4096];
    snprintf(html, sizeof(html), "%s%s", CSS, body);
    html_text_t t = {0};
    const EpdRect rect = {TR_MARGIN, TR_S(60), TR_W - 2 * TR_MARGIN, TR_H - TR_S(120)};
    const int px = TR_S(34);
    book_layout_set_style(160, 1, false, false, false);
    if (html_to_blocks(html, strlen(html), &t) == ESP_OK && (fake_pixels(&t), true) &&
        book_layout_build_blocks(t.utf8, t.len, t.blocks, t.count, rect, px))
        book_layout_draw_page(hr_fb, 0, rect, px);
    book_layout_free();
    html_text_free(&t);
    hr_shot(name);
}

// 弯引号、弯撇号多的英文对话，大字号一行只有几个词：看引号宽窄、空格和断词。/ English dialogue full of curly quotes and
// apostrophes at a large size with few words a line: quote width, spaces and hyphenation.
static const char DIALOG[] =
    "“Don’t stop, and don’t worry if you can’t see the platform yet,” said the conductor. “That’s what the lanterns "
    "are for.”\n“Er — okay,” said Thomas.\nHe started to walk toward the gate. People jostled him on their way to "
    "platforms seven and eight, and he couldn’t remember which one they’d mentioned. It didn’t matter; everybody "
    "was travelling in the same direction.";

static int s_px_shot = 34;
static void shot(const char* name, const char* text) {
    hr_no_bar_check();
    hr_allow_fit();
    ui_clear_page(hr_fb);
    const EpdRect body = {TR_MARGIN, TR_S(60), TR_W - 2 * TR_MARGIN, TR_H - TR_S(120)};
    const int px = TR_S(s_px_shot);
    book_layout_set_style(160, 1, false, false, false);
    if (book_layout_build(text, strlen(text), body, px)) book_layout_draw_page(hr_fb, 0, body, px);
    hr_shot(name);
}

void hr_scenes(void) {
    shot("chinese", ZH);
    shot("english", EN);
    shot("korean", KO);
    s_px_shot = 46;
    shot("dialog", DIALOG);
#ifndef HR_BASELINE
    book_layout_set_hyphenate(false);
    shot("dialog_no_hyphen", DIALOG);
    book_layout_set_hyphenate(true);
#endif
    s_px_shot = 34;
    styled_shot("styled_chinese", ZH_HTML);
    styled_shot("styled_english", EN_HTML);
    styled_shot("styled_korean", KO_HTML);
    styled_shot("float_chinese", ZH_FLOAT);
    styled_shot("float_english", EN_FLOAT);
    styled_shot("float_korean", KO_FLOAT);
}
