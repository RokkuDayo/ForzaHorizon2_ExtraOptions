/* Keep AVUI alive while suppressing only its on-screen gameplay output. */
static int ui_held, ui_blocked;
static volatile LONG ui_hidden, cinema_hidden, drive_focus;
static int ui_suppressed(void) {
    return ui_hidden || (cinema_hidden && drive_focus);
}

static int ui_gameplay(void) {
    void *manager, *table, *controller, *block;
    if (!memory_read_pointer(image + 0x1dfa130, &manager) || !memory_read_pointer(manager, &table) ||
        table != image + 0x19f0e58 || !memory_read_pointer((Byte *)manager + 0xf998, &controller))
        return 0;
    uintptr_t offset = (uintptr_t)controller - ((uintptr_t)manager + 8);
    if (offset >= 9 * 0x1bb8 || offset % 0x1bb8) return 0;

    /* The selected controller owns a deque of input contexts, two per block.
       As in FM5, bit zero of the front context permits driving input. */
    struct {
        void *proxy, **blocks;
        size_t capacity, start, count;
    } q;
    if (!memory_read((Byte *)controller + 0x38, &q, sizeof(q)) || !q.count || !q.blocks || !q.capacity ||
        q.capacity > 4096 || (q.capacity & (q.capacity - 1)) || q.count > 2 * q.capacity ||
        q.start > SIZE_MAX - q.count)
        return 0;
    unsigned permissions = 0;
    return memory_read_pointer(q.blocks + ((q.start / 2) & (q.capacity - 1)), &block) &&
           memory_read((Byte *)block + (q.start % 2) * 8 + 4, &permissions, 4) && (permissions & 1);
}
static void ui_tick(int active, int down) {
    if (!active) {
        InterlockedExchange(&ui_hidden, 0);
        ui_blocked = 1;
    } else if (!down)
        ui_blocked = 0;
    else if (!ui_held && !ui_blocked)
        InterlockedXor(&ui_hidden, 1);
    ui_held = down;
}
static void ui_update(void *app) {
    ((void (*)(void *))(image + 0x123cc4))(app);
    int active = binding_focused() && ui_gameplay();
    InterlockedExchange(&drive_focus, active);
    if (binding_pressed(0x10, VK_ESCAPE)) pause_autodrive();
    ui_tick(active, active && binding_down(ui_pad, ui_key));
}
static void ui_present(void *app, void *transform) {
    if (!ui_suppressed()) ((void (*)(void *, void *))(image + 0x126344))(app, transform);
}
static void ui_screen(void *app, void **screen, void *transform, uintptr_t caller) {
    Byte *root = *screen;
    /* FM6 enumerates kind 1 at 93159D and kind 5 at 127BE9 separately.
       Leave texture passes, digital gauges and unknown callers alone. */
    if (caller != 0x93159d || !ui_suppressed() || !root || *(void **)root == image + 0x19baa98) {
        ((void (*)(void *, void **, void *))(image + 0x36a928))(app, screen, transform);
        return;
    }
    /* Draw takes ownership of one AVUI reference. */
    if (!InterlockedDecrement((volatile LONG *)(root + 0x10))) ((void (*)(void *))(image + 0x11ad8c))(root);
}
__declspec(noinline) static void ui_draw(void *app, void **screen, void *transform) {
    ui_screen(app, screen, transform, (uintptr_t)__builtin_return_address(0) - (uintptr_t)image);
}
static int setup_toggle_ui(void) {
    ui_tick(0, 0);
    const unsigned tables[] = {0x1a2eef0, 0x1a0ca68};
    void *before[] = {image + 0x123cc4, image + 0x126344, image + 0x36a928};
    void *after[] = {ui_update, ui_present, ui_draw};
    for (unsigned i = 0; i < ARRAY_COUNT(tables); ++i)
        for (unsigned j = 0; j < ARRAY_COUNT(before); ++j) {
            unsigned slot = tables[i] + 0x40 + j * 8;
            if (!matches(slot, &before[j], 8) || !stage(slot, &after[j], 8)) return 0;
        }
    return 1;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_test_ui_tick(int active, int down) {
    InterlockedExchange(&drive_focus, active);
    if (binding_pressed(0x10, VK_ESCAPE)) pause_autodrive();
    ui_tick(active, down);
    return InterlockedCompareExchange(&ui_hidden, 0, 0);
}
__declspec(dllexport) int fm6_test_ui_gameplay(void) {
    return ui_gameplay();
}
#endif
