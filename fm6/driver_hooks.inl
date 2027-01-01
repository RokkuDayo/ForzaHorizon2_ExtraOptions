// F806 registers a 16-byte MSVC member-function descriptor per named button.
// Each adapter supplies its byte-sized database id while leaving RCX (page) intact.
static void driver_choose(void *page, Byte id) {
    driver_save(id == 2 ? 0 : id);
    // Preserve the native profile, confirmation, refresh and navigation path.
    ((void (*)(void *, Byte))(image + 0xb56eac))(page, id != 2);
}
static void driver_bind(void *page) {
    if (!driver_menu_ready) {
        ((void (*)(void *))(image + 0xb57fec))(page);
        return;
    }
    for (unsigned i = 0; i < 256; i++) {
        if (i != 0 && i != 2 && !fm6_drivers[i].enabled) continue;
        const char *name = i == 0 ? "MaleButton" : i == 2 ? "FemaleButton" : fm6_drivers[i].button;
        struct {
            void *fn;
            uint64_t adjustment;
        } descriptor __attribute__((aligned(16))) = {relay + 8192 + i * 16, 0};
        ((void (*)(void *, const char *, void *))(image + 0xb39304))(page, name, &descriptor);
    }
}
static void driver_focus(void *page) {
    unsigned id = (unsigned)driver_selected;
    if (id && driver_menu_ready) {
        Byte *button = ((Byte * (*)(void *, const char *))(image + 0x36a200))(page, fm6_drivers[id].button);
        if (button) {
            void *control = button + 0xa8;
            ((void (*)(void *))(*(void ***)control)[3])(control);
            return;
        }
    }
    ((void (*)(void *))(image + 0xb56df4))(page);
}
// Only override the temporary driver variant for the primary player during
// player configuration. Profile serialization, opponents and AI stay stock.
static Byte *driver_value(void *profile, Byte *out, const char *key) {
    Byte *result = ((Byte * (*)(void *, Byte *, const char *))(image + 0x142f84))(profile, out, key);
    LONG id = driver_selected;
    if (id && result == out && profile == ((void *(*)(void))(image + 0x125b64))()) result[8] = (Byte)id;
    return result;
}
static int setup_drivers(void) {
    driver_menu_ready = 0;
    driver_selected = 0;
    if (!fm6_driver_count) return 1;
    ingame_only(ini, driver_key, NULL, NULL);
    void *native_bind = image + 0xb57fec, *native_focus = image + 0xb56df4;
    void *bind = driver_bind, *focus = driver_focus;
    if (!matches(0x1b4feb8, &native_bind, 8) || !matches(0x1b4fec0, &native_focus, 8) ||
        !matches(0x59eb26, "\xe8\x59\x44\xba\xff\x40\x8a\x70\x08", 9))
        return 0;
    for (unsigned i = 0; i < 256; i++) {
        Byte *stub = relay + 8192 + 16 * i;
        stub[0] = 0xb2;
        stub[1] = (Byte)i;
        jump(stub + 2, driver_choose);
    }
    DWORD old;
    return VirtualProtect(relay + 8192, 4096, PAGE_EXECUTE_READ, &old) &&
           FlushInstructionCache(GetCurrentProcess(), relay + 8192, 4096) && stage(0x1b4feb8, &bind, 8) &&
           stage(0x1b4fec0, &focus, 8) && drift_call(0x59eb26, relay + 2016, driver_value, 0);
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) size_t fm6_picker_layout(char *out, size_t cap, const char *source, size_t n) {
    return picker_layout(out, cap, source, n);
}
__declspec(dllexport) int fm6_driver_test(int id) {
    if (id < 0) {
        driver_selected = 0;
        ingame_only(ini, driver_key, NULL, NULL);
    } else if (!id || (id < 256 && fm6_drivers[id].enabled))
        driver_save((unsigned)id);
    return driver_selected;
}
#endif
