#ifndef FM5_BADGE_H
#define FM5_BADGE_H
#include "fm5/patch.h"
unsigned fm5_badge_prepare(unsigned char *, Fm5Site *, const wchar_t *);
void fm5_badge_database(void *);
wchar_t *fm5_badge_alias(const wchar_t *);
int fm5_picture_path(const wchar_t *);
void fm5_badge_files(void *);
#endif
