#pragma once
typedef struct {
    const wchar_t *name;
    unsigned value;
} menu_Name;
static const menu_Name menu_buttons[] = {
    {L"None", 0},    {L"DPadUp", 1},        {L"DPadDown", 2}, {L"DPadLeft", 4}, {L"DPadRight", 8},
    {L"Menu", 0x10}, {L"Start", 0x10},      {L"View", 0x20},  {L"Back", 0x20},  {L"LeftStick", 0x40},
    {L"LS", 0x40},   {L"RightStick", 0x80}, {L"RS", 0x80},    {L"LB", 0x100},   {L"RB", 0x200},
    {L"A", 0x1000},  {L"B", 0x2000},        {L"X", 0x4000},   {L"Y", 0x8000}};
static const menu_Name menu_keys[] = {
    {L"None", 0},         {L"Escape", VK_ESCAPE},  {L"Enter", VK_RETURN},  {L"Space", VK_SPACE},
    {L"Tab", VK_TAB},     {L"Backspace", VK_BACK}, {L"Insert", VK_INSERT}, {L"Delete", VK_DELETE},
    {L"Home", VK_HOME},   {L"End", VK_END},        {L"PageUp", VK_PRIOR},  {L"PageDown", VK_NEXT},
    {L"Up", VK_UP},       {L"Down", VK_DOWN},      {L"Left", VK_LEFT},     {L"Right", VK_RIGHT},
    {L"Shift", VK_SHIFT}, {L"Ctrl", VK_CONTROL},   {L"Alt", VK_MENU}};
static int menu_equal(const wchar_t *a, const wchar_t *b) {
    while (*a && *b) {
        wchar_t x = *a++, y = *b++;
        if (x >= L'a' && x <= L'z') x -= 32;
        if (y >= L'a' && y <= L'z') y -= 32;
        if (x != y) return 0;
    }
    return *a == *b;
}
static int menu_number(const wchar_t *s, unsigned *out) {
    unsigned n = 0, base = 10, digits = 0;
    if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) {
        base = 16;
        s += 2;
    }
    for (; *s; ++s) {
        unsigned c = *s;
        if (c >= L'a' && c <= L'f') c -= 32;
        unsigned d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'A' && c <= L'F' ? c - L'A' + 10 : 99;
        if (d >= base || n > (65535 - d) / base) return 0;
        n = n * base + d;
        ++digits;
    }
    if (!digits) return 0;
    *out = n;
    return 1;
}
static int menu_parse(const wchar_t *s, int controller, unsigned *out) {
    const menu_Name *names = controller ? menu_buttons : menu_keys;
    unsigned count = controller ? ARRAY_COUNT(menu_buttons) : ARRAY_COUNT(menu_keys);
    for (unsigned i = 0; i < count; ++i)
        if (menu_equal(s, names[i].name)) {
            *out = names[i].value;
            return 1;
        }
    if (!controller) {
        if (s[0] && !s[1]) {
            unsigned c = s[0];
            if (c >= L'a' && c <= L'z') c -= 32;
            if (c >= L'A' && c <= L'Z') {
                *out = c;
                return 1;
            }
        }
        unsigned n;
        if ((s[0] == L'F' || s[0] == L'f') && menu_number(s + 1, &n) && n >= 1 && n <= 24) {
            *out = VK_F1 + n - 1;
            return 1;
        }
    }
    return menu_number(s, out) && (controller ? *out <= 65535 : *out <= 255);
}
static unsigned menu_read_binding(const wchar_t *ini, const wchar_t *key, int controller,
                                  const wchar_t *fallback) {
    unsigned value = 0;
    wchar_t text[64];
    if (ini) {
        GetPrivateProfileStringW(L"Bindings", key, fallback, text, ARRAY_COUNT(text), ini);
        if (menu_parse(text, controller, &value)) return value;
    }
    menu_parse(fallback, controller, &value);
    return value;
}
