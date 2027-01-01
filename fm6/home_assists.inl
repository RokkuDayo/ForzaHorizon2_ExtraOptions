// F100 reserves the space below Mods for Language on some configurations.
// PauseMenu.IDS_Assists is not guaranteed to be loaded on F100.
static const char *home_assist_title(void) {
    static const struct {
        const char *code, *title;
    } labels[] = {
        {"AR", "نودﻋﺎﺴﻤﻟا"},
        {"CZ", "ASISTENTI"},
        {"HU", "VEZETÉSI SEGÉDLETEK"},
        {"BR", "ASSISTÊNCIAS"},
        {"CHS", "辅助模式"},
        {"CHT", "輔助模式"},
        {"DE", "FAHRHILFEN"},
        {"ES", "AYUDAS"},
        {"FR", "CHOISIR DIFFICULTÉ"},
        {"HE", "םירזע"},
        {"IT", "AIUTI ALLA GUIDA"},
        {"JP", "アシスト"},
        {"KO", "난이도 설정"},
        {"MX", "AYUDAS"},
        {"NL", "HULP"},
        {"PL", "ASYSTY"},
        {"RU", "ПОМОЩЬ ВОДИТЕЛЮ"},
    };
    LONG lang = fm6_profile_language();
    for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++)
        if (text_equal_ignore_case((const char *)&lang, labels[i].code)) return labels[i].title;
    return "ASSISTS";
}

static const char assist_tile[] =
    "<Button x:Name=\"Options_EoAssist\" Canvas.Top=\"{StaticResource RowSixPosition}\" "
    "Height=\"{StaticResource QuarterHeight}\" Width=\"{StaticResource FullWidth}\" "
    "Style=\"{StaticResource MainMenu_D_ButtonStyle}\">"
    "<ItemsControl Style=\"{StaticResource MainMenuButtonItemsControlStyle}\">"
    "<Grid Background=\"#A8080808\" Width=\"350\" Height=\"140\"><Path HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" "
    "Margin=\"0,0,0,24\" Opacity=\"0.5\" Stroke=\"White\" StrokeThickness=\"5\" "
    "Data=\"M0,6 L10,6 M22,6 L54,6 M0,26 L32,26 M44,26 L54,26 M0,46 L16,46 M28,46 L54,46 "
    "M10,0 L22,0 L22,12 L10,12 Z M32,20 L44,20 L44,32 L32,32 Z M16,40 L28,40 L28,52 L16,52 Z\"/>"
    // Keep the caption inside the visible tile bounds, above the icon layer.
    "<TextBlock VerticalAlignment=\"Bottom\" HorizontalAlignment=\"Left\" Text=\"";
static const char assist_tail[] = "\" Style=\"{StaticResource MainMenuBtnSmallTitleTextBlockStyle}\"/>"
                                  "</Grid></ItemsControl></Button>";

static size_t home_layout(char *out, size_t cap, const char *src, size_t n) {
    const char *end = src + n, *cursor = src;
    if (n > cap || text_find(src, n, "Options_EoAssist") || !text_find(src, n, "Options_CardsBtn")) return 0;
    size_t used = 0;
    // Reuse both native animation tracks at the same position and timing.
    for (int i = 0; i < 2; i++) {
        const char *name = text_find(cursor, end - cursor, "Storyboard.TargetName=\"Options_Language\"");
        if (!name) return 0;
        const char *start = name;
        while (start > cursor && *start != '<')
            --start;
        static const char close[] = "</DoubleAnimationUsingKeyFrames>";
        const char *stop = text_find(name, end - name, close);
        if (!stop || !text_find(start, name - start, "<DoubleAnimationUsingKeyFrames ")) return 0;
        stop += sizeof(close) - 1;
        size_t size = stop - start;
        if (size > 2048 || used + (size_t)(end - cursor) + size > cap) return 0;
        memory_copy(out + used, cursor, stop - cursor);
        used += stop - cursor;
        memory_copy(out + used, start, size);
        memory_copy(out + used + (name - start) + sizeof("Storyboard.TargetName=\"") - 1, "Options_EoAssist",
                    16);
        used += size;
        cursor = stop;
    }
    const char *at = text_find(cursor, end - cursor, "<Button x:Name=\"Options_Driver\"");
    const char *title = home_assist_title();
    size_t length = text_length(title);
    if (!at || !text_find(cursor, at - cursor, "<Button x:Name=\"Options_Language\"") ||
        used + (size_t)(end - cursor) + sizeof(assist_tile) - 1 + length + sizeof(assist_tail) - 1 > cap)
        return 0;
    memory_copy(out + used, cursor, at - cursor);
    used += at - cursor;
    memory_copy(out + used, assist_tile, sizeof(assist_tile) - 1);
    used += sizeof(assist_tile) - 1;
    memory_copy(out + used, title, length);
    used += length;
    memory_copy(out + used, assist_tail, sizeof(assist_tail) - 1);
    used += sizeof(assist_tail) - 1;
    memory_copy(out + used, at, end - at);
    return used + (end - at);
}

// Use the same scene dispatcher as Audio and HUD. F862 registers as scene 2.
static void open_home_assists(void *page) {
    Byte empty[32] = {0};
    void *child = NULL;
    ((void *(*)(void *, const char *))(image + 0x12c0f4))(empty, "");
    ((void *(*)(void *, void **, int, void *))(image + 0x27e158))(page, &child, 2, empty);
    release_ui(child);
}
static void bind_home_assists(void *page, const char *name, void *descriptor) {
    typedef void (*Bind)(void *, const char *, void *);
    Bind bind = (Bind)(image + 0x23bef4);
    bind(page, name, descriptor);
    if (!((void *(*)(void *, const char *))(image + 0x23bde0))(page, "Options_EoAssist")) {
        log_append("FM6: Options Assists button missing from loaded page.\r\n");
        return;
    }

    struct {
        void *fn;
        uint64_t adjustment;
    } assist __attribute__((aligned(16))) = {open_home_assists, 0};
    bind(page, "Options_EoAssist", &assist);
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) size_t fm6_home_layout(char *out, size_t cap, const char *src, size_t n) {
    return home_layout(out, cap, src, n);
}
#endif
