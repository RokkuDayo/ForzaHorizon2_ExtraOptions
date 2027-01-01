// Inspect the final database, including cached merges and plugin edits.
// Only publish candidates after loose files and the ZIP manifest are ready.
Fm6Driver fm6_drivers[256];
unsigned fm6_driver_count;

static int driver_char(unsigned ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' ||
           ch == '-' || ch == ' ';
}
static void driver_rows(AddonSqlite *api, void *db) {
    void *q = NULL;
    if (api->prepare(db, "SELECT Id,MediaName FROM DriverModels WHERE Id BETWEEN 1 AND 255 AND Id<>2", -1, &q,
                     NULL))
        return;
    while (api->step(q) == 100) {
        int64_t id = api->column_int64(q, 0);
        const char *s = (const char *)api->column_text(q, 1);
        if (id < 1 || id > 255 || id == 2 || !s || !*s) continue;
        unsigned n = 0;
        while (n < 127 && driver_char((unsigned char)s[n]))
            ++n;
        if (s[n]) continue;
        Fm6Driver *model = fm6_drivers + id;
        memory_copy(model->media, s, n + 1);
        memory_copy(model->button, "EoDriver000", 12);
        for (unsigned j = 10, v = (unsigned)id; j >= 8; j--, v /= 10)
            model->button[j] = '0' + v % 10;
    }
    api->finalize(q);
}
static volatile LONG profile_language;
static void driver_language(const char *language) {
    LONG code = 0;
    memory_copy(&code, language, 4);
    InterlockedExchange(&profile_language, code);
}
LONG fm6_profile_language(void) {
    return InterlockedCompareExchange(&profile_language, 0, 0);
}
const char *fm6_driver_label(unsigned id) {
    LONG code = fm6_profile_language();
    return addons_driver_name(fm6_drivers[id].media, (const char *)&code);
}
static void publish_drivers(void) {
    for (unsigned id = 1; id < 256; id++) {
        Fm6Driver *model = fm6_drivers + id;
        if (!model->media[0]) continue;
        wchar_t rel[220];
        lstrcpyW(rel, L"drivers\\");
        if (!MultiByteToWideChar(CP_UTF8, 0, model->media, -1, rel + 8, 128)) continue;
        unsigned n = lstrlenW(rel);
        if (id < 3 && !addons_driver_name(model->media, NULL)) continue;
        lstrcpyW(rel + n, L".zip");
        if (!find(loose, rel) &&
            (!path_join(path, media, rel) || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES))
            continue;
        lstrcpyW(rel, L"ui\\textures\\data_bound\\mainmenu\\DriverSelect_");
        n = lstrlenW(rel);
        MultiByteToWideChar(CP_UTF8, 0, model->media, -1, rel + n, 128);
        n = lstrlenW(rel);
        lstrcpyW(rel + n, L".swatchbin");
        File *portrait = find(loose, rel);
        lstrcpyW(rel + n, L".png");
        model->portrait = find(loose, rel) != NULL || (portrait && add_file(&files, rel, portrait->disk));
        model->enabled = 1;
        ++fm6_driver_count;
    }
    if (fm6_driver_count) log_append_value("FM6: additional Change Driver tiles=", fm6_driver_count);
}
