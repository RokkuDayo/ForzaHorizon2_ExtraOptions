#ifndef EO_CAR_JUMP_H
#define EO_CAR_JUMP_H

enum { JUMP_RECOMMENDED = -1 }; // Real make IDs and group targets are positive.

// Match the inclusive CarValue ceilings used by FH2's carousel at 0xca1895.
static const struct {
    int ceiling;
    const wchar_t *label;
} jump_bands[] = {{0, L"0 CR"},
                  {10000, L"1\u201310K CR"},
                  {20000, L"10K\u201320K CR"},
                  {30000, L"20K\u201330K CR"},
                  {50000, L"30K\u201350K CR"},
                  {75000, L"50K\u201375K CR"},
                  {100000, L"75K\u2013100K CR"},
                  {150000, L"100K\u2013150K CR"},
                  {250000, L"150K\u2013250K CR"},
                  {500000, L"250K\u2013500K CR"},
                  {1000000, L"500K\u20131M CR"},
                  {2500000, L"1M\u20132.5M CR"},
                  {5000000, L"2.5M\u20135M CR"},
                  {0x7fffffff, L"5M+ CR"}};
static unsigned jump_band(int credits) {
    for (unsigned i = 0; i < ARRAY_COUNT(jump_bands); ++i)
        if (credits <= jump_bands[i].ceiling) return i;
    return ARRAY_COUNT(jump_bands) - 1;
}

// Both titles expose the localized AVUI GroupName on each carousel record.
// Year groups in the carousel are decades. Use the raw year for precise jumps.
static const wchar_t *jump_group_name(void *car, unsigned sort, unsigned group_offset, int recommended,
                                      wchar_t year[5]) {
    if (!car || recommended) return NULL;
    if (sort == 3) {
        int credits = ((int (*)(void *, const char *))(*(void ***)car)[7])(car, "CarValue");
        return jump_bands[jump_band(credits)].label;
    }
    if (sort == 2) {
        int n = ((int (*)(void *, const char *))(*(void ***)car)[7])(car, "Year");
        if (n < 1000 || n > 9999) return NULL;
        year[4] = 0;
        for (int i = 3; i >= 0; --i, n /= 10)
            year[i] = (wchar_t)(L'0' + n % 10);
        return year;
    }
    void *group = *(void **)((unsigned char *)car + group_offset);
    const wchar_t *label = group ? *(const wchar_t **)((unsigned char *)group + 0x28) : NULL;
    return label && *label ? label : NULL;
}

static const wchar_t *jump_heading(const LocalizedText *text, unsigned sort) {
    return sort && sort <= 6 ? text->sort_jump[sort - 1] : text->manufacturer_jump;
}
// Both games expose the footer child collection through the same AVUI list.
// Keep the original control and its bindings alive across Remove and Add.
static void jump_footer_last(void *children, void *button, void (*release_button)(void *)) {
    if (!children || !button) return;
    unsigned char *base = children;
    void *list = base + 0x30;
    void **methods = *(void ***)list;
    int count = ((int (*)(void *))methods[9])(list);
    void **items = *(void ***)(base + 0x70);
    if (!items || count < 2 || count > 64 || items[count - 1] == button) return;
    for (int i = 0; i < count - 1; ++i) {
        if (items[i] != button) continue;
        InterlockedIncrement((volatile LONG *)((unsigned char *)button + 0x10));
        ((void (*)(void *, void *))methods[3])(list, button);
        if (((int (*)(void *))methods[9])(list) == count - 1)
            ((void (*)(void *, void *))methods[0])(list, button);
        release_button(button);
        break;
    }
}
#endif
