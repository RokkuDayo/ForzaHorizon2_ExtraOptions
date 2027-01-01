#pragma once
#include "shared/support.h"
void addon_xml_reset(void);
void addon_xml_database_ready(void);
int addon_xml_early_audio(unsigned mod);
wchar_t *addon_xml_path(unsigned mod, const wchar_t *relative);

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
unsigned char *addon_zip_read(const wchar_t *path, const wchar_t *member, unsigned *bytes);

// Register missing catalog names using the supplied install templates.
typedef struct {
    const wchar_t *type, *template_xml, *name;
    unsigned length;
    int present;
} AddonContent;
int addon_xml_catalog(const wchar_t *base, AddonContent *items, unsigned count, wchar_t **output);
