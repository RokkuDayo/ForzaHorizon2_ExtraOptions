#pragma once
unsigned photo_render_lod(unsigned char *renderer, unsigned char *view, unsigned char *levels);
#include "shared/photo_part_rows.h"
void photo_parts_begin(void *page, int preview);
void photo_parts_end(void *page);
int photo_parts_input(void *page);
int photo_parts_blocked(void);
unsigned char photo_parts_flag(unsigned index);
void photo_parts_refresh(void *page);
