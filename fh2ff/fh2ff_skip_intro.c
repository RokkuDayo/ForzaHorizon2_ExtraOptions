#include "fh2ff/fh2ff_internal.h"

/* Skip the intro: the game starts at PRESS (A) TO START, without its "logo parade" (a still screen, then
   Universal_Sting.bk2 and T10_MS_Combined.bk2, about a minute in all), as Extra Options' "skip the developer opening
   videos" does in FH2.

   The parade is built at game+0x227DA0 as a list of up to 8 entries, and its length is stored at game+0x22814A
   (mov [rbp+0x880], ebx) before the list goes to the player. That store is hooked and the length changed as it's
   stored, so the videos are never queued; nothing in the game's files is changed.

   FH2FF_ExtraOptions.ini [SkipIntro]: On=1, Keep=0 (how many of the parade's entries are left, 0 to 8: 1 keeps the still
   screen). */

enum { STORE_COUNT = 0x22814a, THREE_AT = 0x228133 };
static const unsigned char store_bytes[] = {0x89, 0x9d, 0x80, 0x08, 0x00, 0x00}; /* mov [rbp+0x880], ebx */
static const unsigned char three_bytes[] = {0xbb, 0x03, 0x00, 0x00, 0x00};       /* mov ebx, 3 */
static unsigned keep;

static void on_store(Fh2ffContext *context) {
    unsigned long long was = context->rbx & 0xffffffffull;
    if (was > keep) context->rbx = (context->rbx & ~0xffffffffull) | keep;
    fh2ff_log_int("INTRO: the intro had ", (long long)was);
    fh2ff_log_int("INTRO: entries left ", was > keep ? keep : was);
}

static int start(void) {
    if (!fh2ff_ini_int(L"SkipIntro", L"On", 1)) return 1;
    int wanted = fh2ff_ini_int(L"SkipIntro", L"Keep", 0);
    keep = wanted < 0 ? 0 : wanted > 8 ? 8 : (unsigned)wanted;
    if (!fh2ff_code_is(THREE_AT, three_bytes, sizeof(three_bytes)) ||
        !fh2ff_hook_instruction(STORE_COUNT, store_bytes, sizeof(store_bytes), -1, on_store)) {
        fh2ff_log("INTRO: the game's intro code isn't the 27 Jul 2015 exe's; the intro plays as usual.\r\n");
        return 0;
    }
    fh2ff_log("INTRO: the intro's length is changed as it's stored.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_skip_intro = {"skip intro", start};
