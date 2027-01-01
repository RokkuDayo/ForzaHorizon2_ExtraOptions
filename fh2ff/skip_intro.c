#include "fh2ff/internal.h"

/* Follow all four DisableSplashIntro checks in the July 2015 build.
   The renderer selects its disclaimer before the parade is constructed. */
static int start(void) {
    if (!fh2ff_ini_int(L"Frontend", L"SkipIntro", 1)) return 1;

    static const struct {
        unsigned rva, offset, length;
        unsigned char original[13], jump[6];
    } sites[] = {
        {0x224529,
         7,
         6,
         {0x80, 0xb8, 0x9b, 0x31, 0, 0, 0, 0x0f, 0x85, 0x46, 1, 0, 0},
         {0xe9, 0x47, 1, 0, 0, 0x90}},
        {0x225655, 8, 2, {0x41, 0x80, 0xbd, 0x9b, 0x31, 0, 0, 0, 0x75, 0x0b}, {0xeb, 0x0b}},
        {0x227089, 8, 2, {0x41, 0x80, 0xbd, 0x9b, 0x31, 0, 0, 0, 0x75, 0x0a}, {0xeb, 0x0a}},
        {0x2282b9,
         7,
         6,
         {0x44, 0x38, 0xb8, 0x9b, 0x31, 0, 0, 0x0f, 0x85, 0x8c, 0, 0, 0},
         {0xe9, 0x8d, 0, 0, 0, 0x90}},
    };
    unsigned count = sizeof(sites) / sizeof(sites[0]);
    for (unsigned i = 0; i < count; ++i)
        if (!fh2ff_code_is(sites[i].rva, sites[i].original, sites[i].offset + sites[i].length)) return 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!fh2ff_patch_bytes(sites[i].rva + sites[i].offset, sites[i].original + sites[i].offset,
                               sites[i].jump, sites[i].length)) {
            while (i) {
                --i;
                fh2ff_write_bytes(sites[i].rva + sites[i].offset, sites[i].original + sites[i].offset,
                                  sites[i].length);
            }
            return 0;
        }
    }
    fh2ff_log("INTRO: skip enabled.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_skip_intro = {"skip intro", start};
