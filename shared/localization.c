#include "shared/localization.h"
#include "fh2/game_addresses.h"
#include "shared/support.h"

#define PAIR(name,white,black) name L" - " white, name L" - " black
#define GRIDS(title,a,b,c,d,e,f,g,white,black) \
    {title,{PAIR(a,white,black), \
        PAIR(a L" H",white,black), \
        PAIR(b,white,black), \
        PAIR(b L" H",white,black), \
        PAIR(b L" V",white,black), \
        PAIR(b L" HV",white,black), \
        PAIR(c,white,black), \
        PAIR(c L" H",white,black), \
        PAIR(d,white,black), \
        PAIR(e,white,black), \
        PAIR(f,white,black), \
        PAIR(f L" H",white,black), \
        PAIR(f L" V",white,black), \
        PAIR(f L" HV",white,black), \
        PAIR(g,white,black), \
        PAIR(g L" H",white,black), \
        PAIR(g L" V",white,black), \
        PAIR(g L" HV",white,black)}}

#include "locales/EN.inl"
#include "locales/BR.inl"
#include "locales/DE.inl"
#include "locales/FR.inl"
#include "locales/ES.inl"
#include "locales/MX.inl"
#include "locales/IT.inl"
#include "locales/JP.inl"
#include "locales/KO.inl"
#include "locales/CHT.inl"
#include "locales/CZ.inl"
#include "locales/HU.inl"
#include "locales/PL.inl"
#include "locales/RU.inl"
#include "locales/NL.inl"
#undef GRIDS
#undef PAIR

static const struct {
    const char *code;
    const LocalizedText *text;
} translations[] = {{"EN", &english},   {"GB", &english}, {"BR", &brazilian}, {"DE", &german},
                    {"FR", &french},    {"ES", &spanish}, {"MX", &mexican},   {"IT", &italian},
                    {"JP", &japanese},  {"KO", &korean},  {"CHT", &chinese},  {"CZ", &czech},
                    {"HU", &hungarian}, {"PL", &polish},  {"RU", &russian},   {"NL", &dutch}};

const LocalizedText *fh2_localized_text(unsigned char *game_image) {
    return localized_text_from_tables(game_image ? game_image + GAME_RVA_TEXT_TABLES : NULL);
}

const LocalizedText *localized_text_from_tables(const void *tables) {
    void *manager;
    unsigned char code[32];
    size_t length, capacity;
    if (!tables || !memory_read_pointer(tables, &manager) ||
        !manager || !memory_read((unsigned char *)manager + 0x30, code, sizeof(code))) {
        return &english;
    }
    memory_copy(&length, code + 16, sizeof(length));
    memory_copy(&capacity, code + 24, sizeof(capacity));
    if (capacity != 15 || length < 2 || length > 3 || code[length] != 0) {
        return &english;
    }
    return localized_text_for_code((const char *)code);
}

const LocalizedText *localized_text_for_code(const char *code) {
    if (!code) return &english;
    for (unsigned index = 0; index < sizeof(translations) / sizeof(translations[0]); ++index) {
        if (text_equal_ignore_case((const char *)code, translations[index].code)) {
            return translations[index].text;
        }
    }
    return &english;
}

const wchar_t *localized_upper(const wchar_t *text, wchar_t *buffer, int capacity) {
    return LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, text, -1, buffer, capacity, NULL, NULL, 0)
               ? buffer : text;
}

static int map_utf8(const char *text, char *buffer, int capacity, DWORD mode) {
    wchar_t wide[256], upper[256];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, 256)) return 0;
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, mode, wide, -1, upper, 256, NULL, NULL, 0)) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, upper, -1, buffer, capacity, NULL, NULL);
}

int localized_upper_utf8(const char *text, char *buffer, int capacity) {
    return map_utf8(text, buffer, capacity, LCMAP_UPPERCASE);
}

static const char *const label_keys[] = {
#define EO_LABEL(key) #key,
#include "locales/keys.def"
#undef EO_LABEL
};

static const char *menu_value(const LocalizedText *text, const char *key, size_t length) {
    if (length == 6 && memory_equal(key, "driver", 6)) return text->driver;
    if (length == 9 && memory_equal(key, "autodrive", 9)) return text->settings_names[20];
    for (unsigned i = 0; i < UI_COUNT; ++i)
        if (text_length(label_keys[i]) == length && memory_equal(key, label_keys[i], length))
            return text->ui[i];
    return NULL;
}

// Resolve only EO markers. The game owns every other XAML literal and binding.
static size_t expand_labels(const char *xml, size_t length, char *out, size_t capacity,
                            const LocalizedText *text) {
    size_t used = 0;
    for (size_t i = 0; i < length;) {
        if (length - i < 5 || xml[i] != '@' ||
            (!memory_equal(xml + i, "@EO:", 4) && !memory_equal(xml + i, "@eo:", 4) &&
             !memory_equal(xml + i, "@lo:", 4))) {
            if (used == capacity) return 0;
            out[used++] = xml[i++];
            continue;
        }
        const char *key = xml + i + 4;
        const char *end = text_find(key, length - i - 4, "@");
        if (!end) return 0;
        const char *value = menu_value(text, key, end - key);
        if (!value) return 0;
        char mapped[1024];
        if (xml[i + 1] != 'e') {
            DWORD mode = xml[i + 1] == 'E' ? LCMAP_UPPERCASE : LCMAP_LOWERCASE;
            if (!map_utf8(value, mapped, sizeof(mapped), mode)) return 0;
            value = mapped;
        }
        for (; *value; ++value) {
            const char *entity = *value == '&' ? "&amp;" : *value == '<' ? "&lt;" : *value == '"' ? "&quot;" : NULL;
            size_t n = entity ? text_length(entity) : 1;
            if (n > capacity - used) return 0;
            memory_copy(out + used, entity ? entity : value, n);
            used += n;
        }
        i = (size_t)(end - xml) + 1;
    }
    return used;
}

size_t localize_markup(char *xml, size_t length, size_t capacity, const LocalizedText *text) {
    if (!length || length > capacity) return 0;
    char *buffer = HeapAlloc(GetProcessHeap(), 0, capacity);
    if (!buffer) return 0;
    size_t used = expand_labels(xml, length, buffer, capacity, text);
    if (used) {
        memory_copy(xml, buffer, used);
        if (used < capacity) xml[used] = 0;
    }
    HeapFree(GetProcessHeap(), 0, buffer);
    return used;
}

int localize_page(char *xml, size_t length, size_t capacity, const LocalizedText *text) {
    size_t used = localize_markup(xml, length, capacity, text);
    if (!used) return 0;
    while (used < capacity) xml[used++] = ' ';
    return 1;
}
