#include "shared/gamerpic.h"
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) HANDLE fm6_test_picture(PictureFactory activate, wchar_t *path) {
    return system_gamerpic(activate, path);
}
#endif

static wchar_t badge_png[MAX_PATH];
static HANDLE badge_owner;
static const char badge_sql[] =
    "CREATE TEMP VIEW IF NOT EXISTS List_BadgeAndTitleUnlocks AS "
    "SELECT * FROM main.List_BadgeAndTitleUnlocks UNION ALL "
    "SELECT 64888,2,0,0,'EO_Gamerpic','Your gamerpic.',"
    "'GAME:\\Media\\UI\\Textures\\Data_Bound\\BadgesFM6\\Default\\__eo_gamerpic__.png','',1,0,-1,0 "
    "WHERE NOT EXISTS(SELECT 1 FROM main.List_BadgeAndTitleUnlocks WHERE UnlockId=64888)";
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) const char *fm6_test_badge_sql(void) {
    return badge_sql;
}
#endif
void fm6_badge_publish(wchar_t *path, HANDLE owner);

/* Install a connection-local view before publishing the GameDB wrapper. */
static void **badge_database(void **out, void *path) {
    void **result = ((void **(*)(void **, void *))(image + 0x2c2a5c))(out, path);
    if (!result || !*result || *(void **)*result != image + 0x19f1558) return result;
    if (!badge_owner) {
        badge_owner = system_gamerpic((PictureFactory)(image + 0x5f5908), badge_png);
        if (!badge_owner) {
            log_append("FM6 BADGE: OS gamerpic unavailable. Original badges retained.\r\n");
            return result;
        }
        fm6_badge_publish(badge_png, badge_owner);
    }
    void *db = *(void **)((Byte *)*result + 0x10), *stmt = NULL;
    int rc = db ? ((int (*)(void *, const char *, int, void **, const char **))(image + 0x3d710))(
                      db, badge_sql, -1, &stmt, NULL)
                : -1;
    if (!rc && stmt) rc = ((int (*)(void *))(image + 0x1eee0))(stmt);
    if (stmt) ((int (*)(void *))(image + 0x1ab40))(stmt);
    if (rc == 101)
        log_append("FM6 BADGE: registered gamerpic from OS profile.\r\n");
    else
        log_append_value("FM6 BADGE: registration failed, SQLite result=", rc);
    return result;
}

static void badge_text(Byte *item, void *property, void *value, const char *text) {
    void *display = NULL, *literal = NULL;
    if (badge_owner && item && *(void **)item == image + 0x199e7f8 && *(unsigned *)(item + 0x60) == 64888) {
        ((void **(*)(void **, const char *))(image + 0x5687f8))(&display, text);
        if (display) {
            ((void **(*)(void **, void **))(image + 0x142bc0))(&literal, &display);
            ((void (*)(void **))(image + 0xeee94))(&display);
        }
    }
    ((void (*)(void *, void *, void *))(image + 0x120760))(item, property, literal ? literal : value);
    release_ui(literal);
}

/* FM6 localizes the picker name from Title, even for badge-only rows.
   Keep the actual player title empty and supply the display text here. */
static void badge_name(Byte *item, void *property, void *value) {
    badge_text(item, property, value, fm6_localized_text()->badgeName);
}
static void badge_description(Byte *item, void *property, void *value) {
    badge_text(item, property, value, fm6_localized_text()->badgeHelp);
}

static int setup_badge(void) {
    /* Extend only the badge picker's unlock expression. Keep native format
       arguments, filtering, sorting and the 1024-byte formatter intact. */
    const char *original = (const char *)image + 0x15befb0;
    static const char marker[] = "(SELECT Count(1) FROM %sBadgeTitleUnlocks BTU";
    static const char extra[] = "(L_BTU.UnlockId=64888 AND L_BTU.UnlockName='EO_Gamerpic') OR ";
    char *sql = (char *)relay + 4352;
    unsigned i = 0;
    if (!matches(0xd40718, "\xe8\x3f\x23\x58\xff", 5) ||
        !matches(0xb123a2, "\x48\x8d\x15\x07\xcc\xaa\x00", 7) ||
        !matches(0x5f5908, "\xe9\x4f\x00\x00\x00", 5))
        return 0;
    while (i < 620 && !memory_equal(original + i, marker, sizeof(marker) - 1))
        ++i;
    if (i == 620 || original[664]) return 0;
    memory_copy(sql, original, i);
    memory_copy(sql + i, extra, sizeof(extra) - 1);
    memory_copy(sql + i + sizeof(extra) - 1, original + i, 665 - i);
    intptr_t offset = (intptr_t)sql - (intptr_t)(image + 0xb123a9);
    int32_t disp = (int32_t)offset;
    return matches(0xb178ff, "\xe8\x5c\x8e\x60\xff", 5) &&
           drift_call(0xb178ff, relay + 1920, badge_name, 0) &&
           matches(0xb17a26, "\xe8\x35\x8d\x60\xff", 5) && matches(0xb17abd, "\xe8\x9e\x8c\x60\xff", 5) &&
           drift_call(0xb17a26, relay + 1856, badge_description, 0) &&
           drift_call(0xb17abd, relay + 1888, badge_description, 0) && disp == offset &&
           stage(0xb123a5, &disp, 4) && drift_call(0xd40718, relay + 1824, badge_database, 0);
}
