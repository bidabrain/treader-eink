/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 * 韩文两步式组字测试：普通音节、复合元音、复合收音、收音移位、双辅音、单独字母、退格、键上字母。
 * Korean two-set composition tests: plain syllables, compound vowels, compound finals, moving finals, double
 * consonants, lone letters, backspace and key labels.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "hangul_ime.h"

// 按一串键，返回上屏加预编辑的结果。/ Type a key string; return committed text plus the preedit.
static const char* type(const char* keys) {
    static char out[256];
    hangul_ime_t h;
    hangul_ime_reset(&h);
    out[0] = 0;
    for (const char* k = keys; *k; k++) {
        char commit[32];
        if (*k == '<') {
            if (!hangul_ime_backspace(&h)) strcat(out, "[del]");
            continue;
        }
        assert(hangul_ime_key(&h, *k, commit, sizeof(commit)));
        strcat(out, commit);
    }
    char pre[32];
    hangul_ime_preedit(&h, pre, sizeof(pre));
    strcat(out, pre);
    return out;
}

static void check(const char* keys, const char* want) {
    const char* got = type(keys);
    if (strcmp(got, want)) {
        fprintf(stderr, "FAIL %s: got %s want %s\n", keys, got, want);
        assert(0);
    }
}

int main(void) {
    check("gks", "한");
    check("gksrmf", "한글");
    check("dkssudgktpdy", "안녕하세요");
    check("rkatkgkqslek", "감사합니다");
    check("dhks", "완");          // ㅘ
    check("rhkswhd", "관종");
    check("dmlwk", "의자");       // ㅢ
    check("dho", "왜");           // ㅙ
    check("ekfr", "닭");          // ㄺ
    check("ekfrdl", "닭이");      // ㄺ 后一半移位 / second half moves
    check("dlfrdj", "읽어");
    check("dkswdk", "앉아");
    check("rkqtdl", "값이");
    check("Rmf", "끌");
    check("Tkd", "쌍");
    check("dOrl", "얘기");
    check("dP", "예");
    check("dkQk", "아빠");        // ㅃ 不能做收音 / ㅃ cannot be a final
    check("rr", "ㄱㄱ");
    check("k", "ㅏ");
    check("kr", "ㅏㄱ");
    check("gksr<", "한");
    check("gks<<", "ㅎ");
    check("gks<<<<", "[del]");
    check("dkssud<", "안녀");
    check("ekfrdl<", "닭ㅇ");
    assert(!strcmp(hangul_ime_key_label('q'), "ㅂ"));
    assert(!strcmp(hangul_ime_key_label('Q'), "ㅃ"));
    assert(!strcmp(hangul_ime_key_label('P'), "ㅖ"));
    assert(!strcmp(hangul_ime_key_label('a'), "ㅁ"));
    assert(!hangul_ime_key_label('1'));
    assert(!hangul_ime_is_key(' '));
    printf("hangul ime: syllables, compound vowels and finals, moving finals, double consonants, lone letters, backspace, labels passed\n");
    return 0;
}
