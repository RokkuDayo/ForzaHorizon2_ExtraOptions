#include "shared/garage_recovery.h"
#include "shared/frame_present.h"
/* FM6 retail 1.0.0.44. Based on PR 150 and Victor Alves' frontend
   patches (licenses/LICENSE-Victor.txt). All RVAs refer to the mapped game. */
#include "fm6/fm6.h"
#include "shared/support.h"
#include "shared/logging.h"
#include "shared/ini_upgrade.h"
#include "shared/ingame.h"
#include "shared/adapters/azimuth_markers.h"
#include "shared/sha256.h"

typedef unsigned char Byte;
static Byte *image;
static wchar_t ini[PATH_CAPACITY];

static int active;
static const wchar_t *keys[] = {
    L"FOVDriver",
    L"FOVHood",
    L"FOVBumper",
    L"FOVChase",
    L"FOVFarChase",
    L"MotionBlurIntensity",
    L"CockpitMotionBlur",
    L"MusicVolume",
    L"VoiceoverVolume",
    L"CarVolume",
    L"OtherCarsVolume",
    L"TyresVolume",
    L"CollisionVolume",
    L"CockpitSoundsVolume",
    L"TrackAmbienceVolume",
    L"CrowdVolume",
    L"EnvironmentReverbVolume",
    L"RainVolume",
    L"InterfaceSoundsVolume",
    L"ForzavistaEffectsVolume",
    L"DriftMode",
    L"DriftChaseSensitivity",
    L"DriftChaseSpeed",
    L"DriftChaseRange",
    L"DriftDriverSensitivity",
    L"DriftDriverSpeed",
    L"DriftDriverRange",
    L"LiveryResolution",
    L"LaunchControlEnabled",
    L"RecommendedCars",
    L"AutodriveMode",
    L"AutodriveCinematic",
    L"PhotoSamplesPreset",
    L"PowerUnits",
    L"SpringUnits",
};
#define FOV_MIN 30
#define FOV_MAX 100
#define FOV_STRING_(x) #x
#define FOV_STRING(x) FOV_STRING_(x)
enum { BLUR = 5, COCKPIT = 6 };
static const int drift_defaults[] = {1, 35, 70, 80, 65, 50, 65};
enum {
    AUDIO_FIRST = 7,
    SPRING_UNITS = ARRAY_COUNT(keys) - 1,
    POWER_UNITS = SPRING_UNITS - 1,
    PHOTO_PRESET = POWER_UNITS - 1,
    CINEMA_SETTING = PHOTO_PRESET - 1,
    AUTO_SETTING = CINEMA_SETTING - 1,
    RECOMMENDED = AUTO_SETTING - 1,
    LAUNCH = RECOMMENDED - 1,
    LIVERY_4K = LAUNCH - 1,
    DRIFT_FIRST = LIVERY_4K - ARRAY_COUNT(drift_defaults),
    AUDIO_COUNT = DRIFT_FIRST - AUDIO_FIRST
};
static LONG initial[ARRAY_COUNT(keys)];
static volatile LONG values[ARRAY_COUNT(keys)];
static volatile LONG audio_revision, audio_enabled;
static volatile LONG *cockpit = &values[COCKPIT];

static int option(const wchar_t *section, const wchar_t *key, int fallback) {
    return (int)GetPrivateProfileIntW(section, key, fallback, ini);
}
static int clamp(int n, int lo, int hi) {
    return n < lo ? lo : n > hi ? hi : n;
}
static float launch_share;
static void load_settings(void) {
    int rpm = option(L"LaunchControl", L"RPM", 60);
    launch_share = (rpm >= 20 && rpm <= 95 ? rpm : 60) * 0.01f;
    values[RECOMMENDED] = option(L"In-game", keys[RECOMMENDED], 1) == 1;
    values[AUTO_SETTING] = option(L"In-game", keys[AUTO_SETTING], 1) == 1;
    values[CINEMA_SETTING] = option(L"In-game", keys[CINEMA_SETTING], 1) == 1;
    values[LAUNCH] = option(L"In-game", keys[LAUNCH], 0) == 1;
    for (unsigned i = 0; i < 5; ++i) {
        int half = option(L"In-game", keys[i], 0);
        values[i] = half > 0 ? clamp(half, 2 * FOV_MIN, 2 * FOV_MAX) : 0;
    }
    values[BLUR] = clamp(option(L"In-game", keys[BLUR], 100), 0, 400);
    *cockpit = option(L"In-game", keys[COCKPIT], 1) == 1;
    for (unsigned i = POWER_UNITS; i <= SPRING_UNITS; i++) {
        int unit = option(L"In-game", keys[i], 0);
        values[i] = (unsigned)unit <= 3 ? unit : 0;
    }
    int preset = option(L"In-game", keys[PHOTO_PRESET], 0);
    values[PHOTO_PRESET] = preset >= 0 && preset <= 5 ? preset : 0;
    values[LIVERY_4K] = option(L"In-game", keys[LIVERY_4K], 0) == 1;
    audio_enabled = 0;
    for (unsigned i = AUDIO_FIRST; i < DRIFT_FIRST; ++i) {
        values[i] = clamp(option(L"In-game", keys[i], 100), 0, 100);
        if (values[i] != 100) audio_enabled = 1;
    }
    for (unsigned i = 0; i < ARRAY_COUNT(drift_defaults); ++i) {
        int v = option(L"In-game", keys[DRIFT_FIRST + i], drift_defaults[i]);
        values[DRIFT_FIRST + i] = v >= 0 && v <= (i ? 100 : 2) ? v : drift_defaults[i];
    }
    InterlockedIncrement(&audio_revision);
    for (unsigned i = 0; i < ARRAY_COUNT(keys); ++i)
        initial[i] = values[i];
}
enum {
    hud_settings = 1,
    video_settings = 2,
    audio_settings = 4,
    assist_settings = 8,
    all_settings = assist_settings | hud_settings | video_settings | audio_settings
};
static unsigned settings_page(unsigned i) {
    if (i == LAUNCH || i == AUTO_SETTING) return assist_settings;
    if (i == CINEMA_SETTING || i >= POWER_UNITS) return hud_settings;
    if (i >= LIVERY_4K) return video_settings;
    if (i < BLUR || i >= DRIFT_FIRST) return hud_settings;
    return i < AUDIO_FIRST ? video_settings : audio_settings;
}
typedef struct {
    unsigned pages;
} SettingsWrite;
static int managed(const char *name, const char *value, void *ctx) {
    (void)value;
    SettingsWrite *w = ctx;
    for (unsigned i = 0; i < ARRAY_COUNT(keys); ++i) {
        if (!(settings_page(i) & w->pages)) continue;
        unsigned j = 0;
        while (keys[i][j] && name[j] && (keys[i][j] | 32) == (name[j] | 32))
            ++j;
        if (!keys[i][j] && !name[j]) {
            return 1;
        }
    }
    return 0;
}
static int emit_settings(IniOutput *out, void *ctx) {
    SettingsWrite *w = ctx;
    for (unsigned i = 0; i < ARRAY_COUNT(keys); ++i) {
        if (!(settings_page(i) & w->pages)) continue;
        char key[32];
        unsigned j = 0;
        for (; keys[i][j]; ++j)
            key[j] = (char)keys[i][j];
        key[j++] = '=';
        key[j] = 0;
        if (!ini_string(out, key) || !ini_uint(out, values[i]) || !ini_string(out, "\r\n")) return 0;
    }
    return 1;
}
static void save_settings(unsigned pages) {
    for (unsigned i = 0; i < ARRAY_COUNT(keys); ++i) {
        if (!(settings_page(i) & pages) || initial[i] == values[i]) continue;
        SettingsWrite write = {pages};
        if (ingame_only(ini, managed, emit_settings, &write)) {
            for (unsigned j = 0; j < ARRAY_COUNT(keys); ++j)
                if (settings_page(j) & pages) initial[j] = values[j];
        } else
            log_append("FM6: failed to save in-game settings.\r\n");
        break;
    }
}
void fm6_shutdown(void) {
    if (!active) return;
    active = 0;
    save_settings(all_settings);
}

typedef float (*Getter)(Byte *);
static float fov(Byte *camera, unsigned index, int chase) {
    float native = ((Getter)(image + (chase ? 0x1ed934 : 0x4c3d40)))(camera);
    int half = values[index];
    if (!half || !camera || !(native > 0)) return native;
    const float rad = 0.01745329252f;
    Byte *settings = camera;
    if (chase && !memory_read_pointer(camera + 0x180, (void **)&settings)) return native;
    float source;
    if (!memory_read(settings + (chase ? 0x1c : 0x1c0), &source, 4) || !(source > 0)) return native;
    float ratio = native / (chase ? source * rad : source);
    /* Preserve the split-screen multiplier and unrelated camera transitions. */
    if ((ratio >= .99f && ratio <= 1.01f) || (ratio >= .49f && ratio <= .51f))
        return half * (.5f * rad) * ratio;
    return native;
}
static float driver(Byte *p) {
    return fov(p, 0, 0);
}
static float hood(Byte *p) {
    return fov(p, 1, 0);
}
static float bumper(Byte *p) {
    return fov(p, 2, 0);
}
static float chase_low(Byte *p) {
    return fov(p, 3, 1);
}
static float chase_high(Byte *p) {
    return fov(p, 4, 1);
}

typedef void (*Prepare)(Byte *, void *, void *, void *, float, void *);
static void prepare(Byte *self, void *camera, void *view, void *proj, float aspect, void *ctx) {
    ((Prepare)(image + 0x3fd9a4))(self, camera, view, proj, aspect, ctx);
    /* VelocityParams1.z in the freshly prepared constant buffer. */
    float *z = (float *)(self + 0xa18);
    float scaled = *z * (values[BLUR] * .01f);
    if (float_is_finite(scaled)) *z = scaled;
}

/* FM6's manager owns six presets of 31 dimensions. Keep its allocation
   intact for native teardown and retain each preset's original rows. */
enum { POWER_DIM = 14, SPRING_DIM = 24 };
typedef struct {
    int dimension, unit, format, label, decimals;
} DisplayRow;
typedef struct {
    void *vtable;
    DisplayRow rows[6][31];
} DisplayTable;
_Static_assert(sizeof(DisplayTable) == 0xe90, "FM6 unit manager layout");
static DisplayRow defaults_units[6][2];
static void apply_units(DisplayTable *table, unsigned kind) {
    int choice = values[POWER_UNITS + kind];
    if (!table || (unsigned)choice > 3) return;
    unsigned dim = kind ? SPRING_DIM : POWER_DIM;
    /* hp, PS, kW and lb/in, kgf/mm already occur in stock presets.
       N/mm has native resources and a conversion but no preset. */
    static const unsigned preset[2][4] = {{0, 0, 3, 1}, {0, 0, 0, 1}};
    DisplayRow row = defaults_units[preset[kind][choice]][kind];
    if (kind && choice == 1) {
        row.unit = 47;
        row.decimals = 2;
        memory_copy(&row.format, image + 0x1c39508, 4);
        memory_copy(&row.label, image + 0x1c39550, 4);
    }
    for (unsigned i = 0; i < 6; ++i)
        table->rows[i][dim] = choice ? row : defaults_units[i][kind];
}
static void init_units(DisplayTable *table) {
    ((void (*)(DisplayTable *))(image + 0x8374c0))(table);
    for (unsigned i = 0; i < 6; ++i) {
        defaults_units[i][0] = table->rows[i][POWER_DIM];
        defaults_units[i][1] = table->rows[i][SPRING_DIM];
    }
    apply_units(table, 0);
    apply_units(table, 1);
}
static void refresh_units(void) {
    DisplayTable *table = *(DisplayTable **)(image + 0x1dfa670);
    apply_units(table, 0);
    apply_units(table, 1);
}

#include "fm6/driver_menu.inl"
#include "fm6/hud.inl"

typedef struct {
    unsigned rva, size;
    Byte before[18], after[18];
    DWORD protection;
} Site;
static Site sites[256];
static unsigned count;
static int matches(unsigned rva, const void *expected, unsigned size) {
    Byte buf[32];
    if (size <= sizeof(buf) && memory_read(image + rva, buf, size) && memory_equal(buf, expected, size))
        return 1;
    log_append_value("FM6 signature mismatch at decimal RVA ", rva);
    return 0;
}
static int stage(unsigned rva, const void *replacement, unsigned size) {
    if (count >= ARRAY_COUNT(sites)) {
        log_append_value("FM6 patch site capacity reached: ", count);
        return 0;
    }
    if (size > sizeof(sites[0].after)) return 0;
    Site *s = &sites[count++];
    s->rva = rva;
    s->size = size;
    memory_copy(s->after, replacement, size);
    return memory_read(image + rva, s->before, size);
}
static int commit(void) {
    unsigned i = 0;
    for (; i < count; ++i) {
        Site *s = &sites[i];
        if (!matches(s->rva, s->before, s->size) ||
            !VirtualProtect(image + s->rva, s->size, PAGE_EXECUTE_READWRITE, &s->protection))
            break;
    }
    if (i == count) {
        for (unsigned j = 0; j < count; ++j)
            memory_copy(image + sites[j].rva, sites[j].after, sites[j].size);
        FlushInstructionCache(GetCurrentProcess(), image, 0x1fc8000);
    }
    int ok = i == count;
    while (i) {
        Site *s = &sites[--i];
        DWORD old;
        if (!VirtualProtect(image + s->rva, s->size, s->protection, &old))
            log_append("FM6: failed to restore page protection.\r\n");
    }
    return ok;
}
static void jump(Byte *dst, void *target) {
    memory_copy(dst, "\xff\x25\0\0\0\0", 6);
    memory_copy(dst + 6, &target, 8);
}
#include "shared/launch_regulator.h"
static LaunchState launch;
static float launch_input(Byte *body, float dt, float gas, void *manager, LaunchAction action) {
    // CPhysicsWorld::CreateCar (0x2659ec) returns the thread-safe
    // ref-counted CCarDynamics interface at +0x450 for race cars.
    if (!values[LAUNCH] || !body ||
        (*(void **)body != image + 0x19fee50 && *(void **)body != image + 0x19ffbe0 &&
         *(void **)body != image + 0x1ba9480)) {
        launch.body = NULL;
        return gas;
    }
    // CCarDynamics secondary interface: speed slot 2b8, redline d0,
    // limiter 368, wheel angular velocity 4f0.
    float speed = *(float *)(body + 0x12c8);
    float output = motorsport_launch(&launch, body, dt, gas, speed, manager, action, launch_share, 0x162c,
                                     0x1470, 0x1d0);
    static int reported;
    if (!reported && launch.holding && output < gas) {
        reported = 1;
        log_append_value("LAUNCH CONTROL: RPM hold engaged, percent of redline=",
                         (int)(launch_share * 100 + .5f));
    }
    return output;
}
static float launch_gas(void *manager, Byte *body, float dt) {
    LaunchAction action = (LaunchAction)(image + 0x2603a8);
    return launch_input(body, dt, action(manager, 0, 0), manager, action);
}
static int setup_launch(Byte *stub) {
    // Local mapped throttle only. Use the same body and time step as
    // the native input helper called at a52146. Keep the return site.
    static const Byte original[] = {0x45, 0x33, 0xc0, 0x33, 0xd2, 0x48, 0x8b,
                                    0xcb, 0xe8, 0xdd, 0xe3, 0x80, 0xff};
    Byte code[] = {0x48, 0x8b, 0xcb, 0x48, 0x8b, 0x55, 0x7f, 0x90, 0xe8, 0, 0, 0, 0};

    intptr_t dist = (intptr_t)stub - (intptr_t)(image + 0xa51fcb);
    int32_t rel = (int32_t)dist;
    if (dist != rel || !matches(0xa51fbe, original, sizeof(original))) return 0;
    memory_copy(code + 9, &rel, 4);
    memory_copy(stub, "\xc5\xf8\x28\xd7", 4); // vmovaps xmm2,xmm7
    jump(stub + 4, launch_gas);
    return stage(0xa51fbe, code, sizeof(code));
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) float fm6_test_launch(Byte *body, float dt, float gas) {
    return launch_input(body, dt, gas, NULL, NULL);
}
#endif
// Follow Pause's Audio action, using the VideoOptions scene factory.
static void pause_video(Byte *page) {
    void *manager = *(void **)(image + 0x1dfafb0);
    if (!manager || !page) return;
    Byte *scene = NULL;
    ((void (*)(Byte **))(image + 0xbcb918))(&scene);
    if (!scene) return;
    page[0x3d0] = 0;
    uintptr_t title[4] = {0, 0, 0, 15};
    ((void (*)(Byte *, void *))(image + 0x27e10c))(scene, title);
    void **table = *(void ***)manager;
    ((void (*)(void *, Byte *))table[0x118 / 8])(manager, scene);
    if (!--*(unsigned *)(scene + 0x10)) ((void (*)(Byte *))(image + 0x11ad8c))(scene);
}
static void pause_autodrive(void);
static void bind_pause_tabs(void *page, const char *name, void *handler) {
    pause_autodrive();
    void (*bind)(void *, const char *, void *) = (void *)(image + 0x4f1be8);
    bind(page, name, handler);
    // The native binder safely skips absent buttons and reads an aligned member pointer.
    _Alignas(16) uintptr_t action[2] = {(uintptr_t)pause_video, 0};
    bind(page, "EoVideo", action);
}

static void hud_activate(void *page) {
    Byte *driver = find_control(page, names[0]);
    if (driver) {
        void *input = driver + 0xa8;
        void **v = *(void ***)input;
        if (((Byte (*)(void *))v[0x48 / 8])(input)) {
            ((void (*)(void *))v[0x18 / 8])(input);
            return;
        }
    }
    ((void (*)(void *))(image + 0xb93cd8))(page);
}

// UISceneAudioMappings.xml assigns the menu theme to VideoOptions (scene 0xf3).
// Inherit the caller's music like HudOptions, keeping the mix and bank untouched.
static int inherit_video_music(unsigned scene, int *music) {
    if (scene != 0xf3 || *music != 1) return 0;
    *music = -1;
    return 1;
}
static void *scene_audio_pair(void *out, const unsigned *scene, int *settings) {
    inherit_video_music(*scene, settings);
    return ((void *(*)(void *, const unsigned *, int *))(image + 0x46fd84))(out, scene, settings);
}

static Byte *relay;
#include "fm6/drift.inl"
#include "fm6/driver_hooks.inl"
#include "fm6/rims.inl"
/* Snapshot on page creation. The HUD cancel lambda shares its implementation
   with another page, so patch only the HUD command's own vtable slot. */
static LONG saved_hud[ARRAY_COUNT(keys)];
static void *hud_page;
static void hud_init(void *page) {
    hud_page = page;
    for (unsigned i = 0; i < ARRAY_COUNT(keys); ++i)
        if (settings_page(i) == hud_settings) saved_hud[i] = values[i];
    ((void (*)(void *))(image + 0xb95674))(page);
}
static Byte hud_accept(void *self, void *arg) {
    Byte accepted = ((Byte (*)(void *, void *))(image + 0xba8ce8))(self, arg);
    if (accepted && active) save_settings(hud_settings);
    return accepted;
}
static Byte hud_cancel(void *self, void *arg) {
    if (hud_page && ((void **)self)[1] == hud_page) {
        for (unsigned i = 0; i < ARRAY_COUNT(keys); ++i)
            if (settings_page(i) == hud_settings) values[i] = saved_hud[i];
        refresh_units();
        hud_page = NULL;
    }
    return ((Byte (*)(void *, void *))(image + 0xc3c664))(self, arg);
}
static Byte hud_reset(void *self, void *arg) {
    void *page = ((void **)self)[1];
    if (registered && page && find_control(page, names[HUD_MODE])) {
        values[POWER_UNITS] = values[SPRING_UNITS] = 0;
        refresh_units();
        for (unsigned i = HUD_POWER; i <= HUD_SPRING; i++)
            ((void (*)(void *, Property *))(image + 0x2e200c))(page, props + i);
        values[CINEMA_SETTING] = 1;
        ((void (*)(void *, Property *))(image + 0x2e200c))(page, props + HUD_CINEMA);
        values[RECOMMENDED] = 1;
        ((void (*)(void *, Property *))(image + 0x2e200c))(page, props + HUD_RECOMMENDED);
        for (unsigned i = 0; i < ARRAY_COUNT(drift_defaults); ++i) {
            values[DRIFT_FIRST + i] = drift_defaults[i];
            ((void (*)(void *, Property *))(image + 0x2e200c))(page, props + HUD_MODE + i);
        }
    }
    return ((Byte (*)(void *, void *))(image + 0xba8a24))(self, arg);
}
// Both the tab strip and the jump picker read the same group display string.
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#else
static
#endif
int fm6_year_fallback(const char *name) {
    return memory_equal(name, "IDS_Years_2060", sizeof("IDS_Years_2060"));
}
static void **year_label(void **out, const char *bank, unsigned key, const char *name) {
    if (fm6_year_fallback(name)) return ((void **(*)(void **, const char *))(image + 0x5687f8))(out, "2060s");
    return ((void **(*)(void **, const char *, unsigned))(image + 0x142db0))(out, bank, key);
}
static int setup_year_label(void) {
    // Pass the formatted key at rbp-29h as the fourth argument.
    Byte *stub = relay + 1024;
    if (!matches(0xb846b7, "\x48\x8d\x4d\xd7", 4) || !matches(0xb846ce, "\xe8\xdd\xe6\x5b\xff", 5)) return 0;
    memory_copy(stub, "\x4c\x8d\x4d\xd7", 4);
    jump(stub + 4, year_label);
    Byte call[5] = {0xe8};
    int32_t delta = (int32_t)((intptr_t)stub - (intptr_t)(image + 0xb846d3));
    memory_copy(call + 1, &delta, 4);
    return stage(0xb846ce, call, 5);
}
static int setup_favorites(void) {
    static const struct {
        unsigned site, target;
        void *fn;
    } calls[] = {{0xbe4833, 0x187be4, favorite_menu},    {0xbeed0d, 0xbdfc9c, favorite_action},
                 {0x352ff1, 0x35301c, favorite_filters}, {0xb83458, 0xb7d0d4, favorite_available},
                 {0x3435d5, 0x326c70, favorite_query},   {0xa7130e, 0xa755b0, favorite_delete},
                 {0xa76a4a, 0xa755b0, favorite_delete},  {0xd20ad1, 0xa755b0, favorite_delete}};
    Byte *stub = relay + 1536;
    for (unsigned i = 0; i < ARRAY_COUNT(calls); ++i, stub += 32) {
        unsigned site = calls[i].site;
        Byte branch[5] = {i == 1 ? 0xe9 : 0xe8};
        int32_t rel = (int32_t)(calls[i].target - site - 5);
        memory_copy(branch + 1, &rel, 4);
        if (!matches(site, branch, 5)) return 0;
        Byte *code = stub;
        if (!i) {
            memory_copy(code, "\x48\x89\xda\x49\x89\xf0", 6); // RDX=list, R8=record
            code += 6;
        }
        jump(code, calls[i].fn);
        intptr_t delta = (intptr_t)stub - (intptr_t)(image + site + 5);
        if (delta != (int32_t)delta) return 0;
        rel = (int32_t)delta;
        memory_copy(branch + 1, &rel, 4);
        if (!stage(site, branch, 5)) return 0;
    }
    // Preserve the native column read for every non-favorite filter.
    if (!matches(0xc04a42, "\x48\x8b\x06\x48\x8b\x53\x20\x48\x8b\xce\xff\x50\x38", 13)) return 0;
    Byte read[13] = {0x90, 0x48, 0x8b, 0x53, 0x20, 0x48, 0x8b, 0xce, 0xe8};
    intptr_t delta = (intptr_t)stub - (intptr_t)(image + 0xc04a4f);
    if (delta != (int32_t)delta) return 0;
    int32_t rel = (int32_t)delta;
    memory_copy(read + 9, &rel, 4);
    jump(stub, favorite_predicate);
    return stage(0xc04a42, read, sizeof(read));
}
static int setup_settings(void) {
    // Supply the owning page in RDI instead of just its working list.
    if (!matches(0xb80416, "\x48\x8b\x8f\x98\x09\0\0\xe8\x4a\x24\x5c\xff", 12) ||
        !stage(0xb80416, "\x48\x89\xf9\x90\x90\x90\x90", 7) ||
        !drift_call(0xb8041d, relay + 1952, buy_filter, 0))
        return 0;
    if (!matches(0xb80565, "\xe8\xfa\x2c\x02\x00", 5) || !matches(0xba8044, "\xe8\x1b\xb2\xff\xff", 5) ||
        !drift_call(0xb80565, relay + 3168, restore_sorted_car, 0) ||
        !drift_call(0xba8044, relay + 3200, restore_sorted_car, 0))
        return 0;
    if ((favorites_enabled() && !setup_favorites()) || !setup_year_label()) return 0;
    load_make_binding();
    if (make_key || make_pad) {
        void *apply = image + 0xc3d000, *filtered = make_apply_filters;
        if (!matches(0x19ca290, &apply, 8) || !stage(0x19ca290, &filtered, 8)) return 0;
        void *dispatch = image + 0x17b0a4, *on_action = make_action, *on_tick = make_tick;
        for (unsigned i = 0; i < ARRAY_COUNT(make_pages); ++i) {
            unsigned table = make_pages[i].table;
            void *tick = image + make_pages[i].tick;
            if (!matches(table + 0x570, &dispatch, 8) || !matches(table + 0x4c8, &tick, 8) ||
                !stage(table + 0x570, &on_action, 8) || !stage(table + 0x4c8, &on_tick, 8))
                return 0;
        }
    }
    static const struct {
        unsigned slot, original;
        void *fn;
    } hooks[] = {{0x1b74fe0 + 0x490, 0xbe115c, buy_options}, {0x19b3b58, 0xb95674, hud_init},
                 {0x19b6010, 0xba8ce8, hud_accept},          {0x19b1680, 0xc3c664, hud_cancel},
                 {0x19b6b60, 0xba8a24, hud_reset},           {0x1b529b8, 0xb5732c, audio_init},
                 {0x19a52e0, 0xb6adbc, audio_accept},        {0x19adad0, 0xb6b284, audio_cancel},
                 {0x19a9c20, 0xb6b348, audio_reset}};
    for (unsigned i = 0; i < ARRAY_COUNT(hooks); ++i) {
        void *expected = image + hooks[i].original;
        if (!matches(hooks[i].slot, &expected, 8) || !stage(hooks[i].slot, &hooks[i].fn, 8)) return 0;
    }
    if (!matches(0x7c79aa, "\x48\x8b\x8e\x18\x01\0\0", 7) || !matches(0x7c79ca, "\xe9\xa1\x6e\xe9\xff", 5) ||
        !matches(0x7c270d, "\xe8\x3e\xcf\xff\xff", 5))
        return 0;
    // Pass the bus in place of its group through the original tail call.
    if (!stage(0x7c79aa, "\x48\x89\xf1\x90\x90\x90\x90", 7)) return 0;
    jump(relay + 192, audio_gain);
    jump(relay + 224, audio_update);
    Byte branch[5] = {0xe9};
    int32_t delta = (int32_t)((intptr_t)(relay + 192) - (intptr_t)(image + 0x7c79cf));
    memory_copy(branch + 1, &delta, 4);
    if (!stage(0x7c79ca, branch, 5)) return 0;
    branch[0] = 0xe8;
    delta = (int32_t)((intptr_t)(relay + 224) - (intptr_t)(image + 0x7c2712));
    memory_copy(branch + 1, &delta, 4);
    return stage(0x7c270d, branch, 5);
}
#include "fm6/local_designs.inl"
#include "fm6/my_designs.inl"
#include "fm6/headlights.inl"
#include "fm6/ui.inl"
#include "fm6/autodrive.inl"
#include "fm6/badge.inl"

/* PhotoModeScene::Update can restart the preview or settled render when
   the save UI invalidates the page. As in FM5, keep the completed frame
   during states 3..6. Leave the explicit shutter request untouched. */
/* CCamFree clamps before CCamPhotoMode. Select the wider upper limit
   only for the gameplay photo camera. The next vcomiss replaces flags. */
static int setup_photo_zoom(void) {
    Byte *stub = relay + 768;
    Byte branch[8] = {0xe9, 0, 0, 0, 0, 0x90, 0x90, 0x90};
    Byte *table = image + 0x19e3bc8;
    const float wide = 120.f, tele = 5.f;
    if (!matches(0x1319584, &wide, 4) || !matches(0x131943c, &tele, 4) ||
        !matches(0xd726af, "\xc5\x92\x59\x0d\x8d\x33\xbf\x00", 8))
        return 0;
    /* push rax / mov rax,table / cmp [rdi],rax / pop rax / jne native */
    memory_copy(stub, "\x50\x48\xb8", 3);
    memory_copy(stub + 3, &table, 8);
    memory_copy(stub + 11, "\x48\x39\x07\x58\x75\x0a", 6);
    /* vmulss xmm1,xmm13,[degrees] */
    memory_copy(stub + 17, image + 0xd726af, 4);
    int32_t delta = (int32_t)((intptr_t)(image + 0x1319584) - (intptr_t)(stub + 25));
    memory_copy(stub + 21, &delta, 4);
    memory_copy(stub + 25, "\xeb\x08", 2);
    memory_copy(stub + 27, image + 0xd726af, 4);
    delta = (int32_t)((intptr_t)(image + 0x1965a44) - (intptr_t)(stub + 35));
    memory_copy(stub + 31, &delta, 4);
    jump(stub + 35, image + 0xd726b7);
    delta = (int32_t)((intptr_t)stub - (intptr_t)(image + 0xd726b4));
    memory_copy(branch + 1, &delta, 4);
    return stage(0xd726af, branch, 8);
}

static int setup_parts(void) {
    static const struct {
        unsigned slot, native;
        void *hook;
    } hooks[] = {{0x19c40b0, 0xbeef18, part_take},   {0x19ba920, 0xbee438, part_effects},
                 {0x19bfc98, 0xbeefa4, part_exit},   {0x19bcb18, 0xbeed14, part_focus},
                 {0x19c3a00, 0xbeecac, part_lights}, {0x19bda90, 0xbee2b8, part_style},
                 {0x19b7c98, 0xbee5c0, part_hide},   {0x19bd6e0, 0xbee6c4, part_extra},
                 {0x19e3be8, 0xd11d38, part_camera}, {0x1b77c08, 0xbe5d10, part_update}};
    for (unsigned i = 0; i < ARRAY_COUNT(hooks); i++) {
        void *old = image + hooks[i].native;
        if (!matches(hooks[i].slot, &old, 8) || !stage(hooks[i].slot, &hooks[i].hook, 8)) return 0;
    }
    return matches(0xbeed4b, "\xe8\x30\x67\xfe\xff", 5) &&
           drift_call(0xbeed4b, relay + 3040, part_leave, 0) &&
           matches(0xbdea83, "\xe8\xf8\x69\xff\xff", 5) &&
           drift_call(0xbdea83, relay + 3072, part_leave, 0) &&
           matches(0x9f8bbf, "\xe8\x38\x53\x79\xff", 5) && drift_call(0x9f8bbf, relay + 3008, parts_lod, 0);
}
static int setup_photo_camera(void) {
    if (!setup_photo_zoom() || !setup_parts()) return 0;
    /* Keep the altitude query active. Pass the desired position in xmm4
       and preserve the native rdi argument while skipping the swept move.
       Extend the ground ray to 10 km and report altitude without clamping.
       The last branch uses the showroom camera's unrestricted path. */
    static const struct {
        unsigned site, size;
        const char *before, *after;
    } edits[] = {
        /* Gameplay and showroom photo FOV, 5 to 120 degrees. */
        {0xd1285a, 8, "\xc5\xe2\x59\x0d\xe2\x31\xc5\x00", "\xc5\xe2\x59\x0d\x22\x6d\x60\x00"},
        {0xd1286a, 8, "\xc5\xe2\x59\x0d\xfe\x2e\xc5\x00", "\xc5\xe2\x59\x0d\xca\x6b\x60\x00"},
        {0xd08925, 8, "\xc5\xe2\x59\x0d\x3f\x8b\xe9\x00", "\xc5\xe2\x59\x0d\x57\x0c\x61\x00"},
        {0xd0892d, 8, "\xc5\xe2\x59\x05\xbb\x8a\xe9\x00", "\xc5\xe2\x59\x05\x07\x0b\x61\x00"},
        {0xd128bc, 6, "\x0f\x85\x51\x02\x00\x00", "\x90\x90\x90\x90\x90\x90"},
        {0xd128f0, 14, "\xc5\xf8\x28\x83\x70\x02\x00\x00\xc5\xf8\x29\x44\x24\x30",
         "\xc5\xf8\x28\xe1\x48\x8d\x3d\xa5\xc7\xc4\x00\xeb\x4a\x90"},
        {0xd12957, 8, "\xc5\xf2\x59\x15\x59\x69\x60\x00", "\xc5\xfa\x10\x15\x19\x6d\x60\x00"},
        {0xd12a2d, 6, "\x0f\x84\x90\x00\x00\x00", "\xe9\x91\x00\x00\x00\x90"},
        {0xd12ad3, 8, "\xc5\xf8\x2f\x15\xfd\x62\x60\x00", "\xeb\x24\x90\x90\x90\x90\x90\x90"},
        {0xd0be0e, 6, "\x0f\x85\x22\x02\x00\x00", "\xe9\x23\x02\x00\x00\x90"},
    };
    for (unsigned i = 0; i < ARRAY_COUNT(edits); ++i)
        if (!matches(edits[i].site, edits[i].before, edits[i].size) ||
            !stage(edits[i].site, edits[i].after, edits[i].size))
            return 0;
    void *close = image + 0xbe51c4, *hook = (void *)photo_close;
    return matches(0x1b77c30, &close, 8) && stage(0x1b77c30, &hook, 8);
}

static int setup_photo_sampling(void) {
    SamplePlan plan = {.offset = {0xda8b02, 0xda8cae, 0x15d6358}};
    if (sample_plan(image, values[PHOTO_PRESET], &plan))
        for (unsigned i = 0; i < 3; i++)
            if (!stage(plan.offset[i], plan.after + i, 4)) return 0;
    static const unsigned restarts[] = {0xbe60c0, 0xbe60ff};
    if (!matches(0xbe5d2e, "\x8b\x89\x44\x10\x00\x00", 6) ||
        !matches(0xbe6130, "\x48\x8b\xce\x48\x81\xc4\xc0\x00\x00\x00", 10))
        return 0;
    for (unsigned i = 0; i < ARRAY_COUNT(restarts); ++i) {
        unsigned site = restarts[i];
        Byte *resume = image + site + 7;
        Byte *manager = image + 0x1ddace0;
        Byte load[7] = {0x48, 0x8b, 0x05};
        int32_t disp = (int32_t)(manager - resume);
        memory_copy(load + 3, &disp, 4);
        if (!matches(site, load, sizeof(load))) return 0;

        /* RAX is overwritten at both sites. Read [RSI+1044], test
           unsigned(state-3)<=3, otherwise replay the manager load
           using its absolute address and resume the native renderer. */
        Byte *stub = relay + 320 + i * 64;
        memory_copy(stub,
                    "\x8b\x86\x44\x10\x00\x00\x83\xe8\x03\x83\xf8\x03"
                    "\x76\x18\x48\xa1",
                    16);
        memory_copy(stub + 16, &manager, 8);
        jump(stub + 24, resume);
        jump(stub + 38, image + 0xbe6130);
        intptr_t delta = (intptr_t)stub - (intptr_t)(image + site + 5);
        if (delta != (int32_t)delta) return 0;
        Byte branch[7] = {0xe9, 0, 0, 0, 0, 0x90, 0x90};
        memory_copy(branch + 1, &delta, 4);
        if (!stage(site, branch, sizeof(branch))) return 0;
    }
    return 1;
}

/* Monument's LivRenderTexture and LivMSAATarget. Apply once at startup. */
static int setup_livery(void) {
    if (!values[LIVERY_4K]) return 1;
    if (!matches(0xe008f2, "\xba\x00\x08\x00\x00", 5) || !matches(0xe00907, "\xba\x00\x04\x00\x00", 5) ||
        !matches(0xe0041d, "\x45\x03\xff\x45\x03\xe4", 6) ||
        !matches(0xe072b1, "\xc5\xfa\x59\x25\x8b\x1d\x51\x00", 8) ||
        !matches(0xe072c1, "\xc5\xf2\x59\x2d\x7b\x1d\x51\x00", 8) || !matches(0x13198d0, "\0\0\x80\x3e", 4))
        return 0;
    /* Quadruple both intermediate dimensions instead of doubling them.
       Only the matching raster extents use 0.25. Keep centering at 0.5. */
    Byte *stub = relay + 640;
    memory_copy(stub, "\x41\xc1\xe7\x02\x41\xc1\xe4\x02\xc3", 9);
    Byte branch[] = {0xe8, 0, 0, 0, 0, 0x90};
    intptr_t delta = (intptr_t)stub - (intptr_t)(image + 0xe00422);
    if ((int32_t)delta != delta) return 0;
    int32_t rel = (int32_t)delta, width = 0x13198d0 - 0xe072b9, height = 0x13198d0 - 0xe072c9;
    memory_copy(branch + 1, &rel, 4);
    return stage(0xe008f2, "\xba\x00\x10\x00\x00", 5) && stage(0xe00907, "\xba\x00\x10\x00\x00", 5) &&
           stage(0xe0041d, branch, 6) && stage(0xe072b5, &width, 4) && stage(0xe072c5, &height, 4);
}

int fm6_mods_hooks(Byte *, Byte *, int, int, int (*)(unsigned, const void *, unsigned));
static int setup_bodykit_preview(Byte *stub) {
    // Only F532's Aero layout and ShowCar checks should treat body kits as aero.
    // Other callers of this predicate build the shop's manufacturer and icon queries.
    const unsigned is_aero = 0xd86184;
    static const struct { unsigned site; Byte opcode; } checks[] = {
        {0xcaac6a, 0xe8}, {0xcb8081, 0xe9}
    };
    // Keep ECX intact. Return true for PartEnum 2 and delegate all other parts.
    memory_copy(stub, "\x83\xf9\x02\x0f\x85", 5); // cmp ecx,2 / jne is_aero
    intptr_t native = (intptr_t)(image + is_aero) - (intptr_t)(stub + 9);
    if (native != (int32_t)native) return 0;
    memory_copy(stub + 5, &native, 4);
    memory_copy(stub + 9, "\xb8\x01\x00\x00\x00\xc3", 6);
    for (unsigned i = 0; i < ARRAY_COUNT(checks); ++i) {
        unsigned site = checks[i].site;
        Byte branch[5] = {checks[i].opcode};
        int32_t original = (int32_t)(is_aero - site - 5);
        memory_copy(branch + 1, &original, 4);
        if (!matches(site, branch, sizeof(branch))) return 0;
        intptr_t delta = (intptr_t)stub - (intptr_t)(image + site + 5);
        if (delta != (int32_t)delta) return 0;
        memory_copy(branch + 1, &delta, 4);
        if (!stage(site, branch, sizeof(branch))) return 0;
    }
    return 1;
}

static int setup_blur(int mods) {
    /* Both branches can reach this one allocation. Keep the flag on a
       separate writable page so executable code stays read-only. */
    uintptr_t base = (uintptr_t)image & ~(uintptr_t)65535;
    for (uintptr_t d = 65536; !relay && d < 0x7f000000; d += 65536) {
        relay = VirtualAlloc((void *)(base + d), 12288, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!relay && base > d)
            relay = VirtualAlloc((void *)(base - d), 12288, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    }
    if (!relay || !matches(0x27a219, "\xe8\xa2\xd2\x5b\x00", 5) ||
        !drift_call(0x27a219, relay + 3232, init_units, 0))
        return 0;
    if (!setup_bodykit_preview(relay + 3264)) return 0;
    Byte *garage_stub = relay + 3296;
    garage_thunk(garage_stub, 0x38);
    // Profile initialization loads the saved car before the purchase check.
    // Filter all three queries, including the initial IsCarInstalled lookup.
    static const struct { unsigned site, sql_offset, result_offset; } garage_queries[] = {
        {0x4b73cf, 0x70, 0x80}, // profile garage initialization
        {0x4c35a8, 0x50, 0xc8}, // current car
        {0x9d1b33, 0x50, 0xc8}, // replacement
    };
    for (unsigned i = 0; i < ARRAY_COUNT(garage_queries); ++i) {
        unsigned site = garage_queries[i].site;
        GarageCall call;
        if (!garage_call(&call, 0x38, garage_queries[i].result_offset,
                         (intptr_t)garage_stub - (intptr_t)(image + site))) return 0;
        // The SQL buffer is addressed by lea r8,[rsp+disp8].
        call.original[7] = call.code[4] = (Byte)garage_queries[i].sql_offset;
        if (!matches(site, call.original, call.size) || !stage(site, call.code, call.size)) return 0;
    }
    if (relay && option(L"Frontend", L"AllRimsCategory", 1) == 1 && !setup_rims()) return 0;
    if (!relay || !setup_launch(relay + 1328) || !setup_local_designs() || !setup_photo_camera() ||
        !setup_livery() || !setup_photo_sampling() || !setup_drift() || !setup_settings() ||
        !setup_headlights() || !setup_toggle_ui() || !setup_autodrive() ||
        !matches(0xbe2cd2, "\xe8\x11\xef\x90\xff", 5))
        return 0;
    {
        if (!matches(0xd6a160, "\xe8\x1f\x5c\x70\xff", 5)) return 0;
        jump(relay + 160, scene_audio_pair);
        Byte call[5] = {0xe8};
        int32_t delta = (int32_t)((intptr_t)(relay + 160) - (intptr_t)(image + 0xd6a165));
        memory_copy(call + 1, &delta, 4);
        if (!stage(0xd6a160, call, 5)) return 0;
    }
    {
        jump(relay + 128, bind_pause_tabs);
        Byte call[5] = {0xe8};
        int32_t delta = (int32_t)((intptr_t)(relay + 128) - (intptr_t)(image + 0xbe2cd7));
        memory_copy(call + 1, &delta, 4);
        if (!stage(0xbe2cd2, call, 5)) return 0;
    }
    {
        if (!(matches(
                  0x19dd9d,
                  "\x48\x89\x44\x24\x28\x4c\x8d\x4c\x24\x40\x4c\x8d\x45\x80\xc5\x7a\x11\x54\x24\x20\x48\x8b\xd7\x48\x8b\xcb\xe8\xe8\xfb\x25\x00",
                  31) &&
              matches(
                  0x3fd9a4,
                  "\x48\x8b\xc4\x48\x89\x58\x08\x48\x89\x70\x10\x48\x89\x78\x18\x55\x41\x54\x41\x55\x41\x56\x41\x57",
                  24) &&
              matches(
                  0x3fda25,
                  "\xc4\xe3\x79\x21\x83\x84\x0b\x00\x00\x20\xc4\xe3\x79\x21\x83\x88\x0b\x00\x00\x30\xc5\xf8\x29\x83\x10\x0a\x00\x00",
                  28)))
            return 0;
        jump(relay, prepare);
        Byte call[5] = {0xe8};
        int32_t delta = (int32_t)((intptr_t)relay - (intptr_t)(image + 0x19ddbc));
        memory_copy(call + 1, &delta, 4);
        if (!stage(0x19ddb7, call, 5)) return 0;
    }
    {
        if (!(matches(0x153822, "\x80\x3d\x3f\x63\xc2\x01\x00\x0f\x85\xb9\x00\x00\x00", 13))) return 0;
        Byte *stub = relay + 32;
        cockpit = (volatile LONG *)(relay + 4096);
        *cockpit = values[COCKPIT];
        /* pushfq; cmp dword [rip+disp],0; jne allow; popfq; jmp skip;
           allow: popfq; jmp continue */
        memory_copy(stub, "\x9c\x83\x3d\0\0\0\0\0\x75\x0f\x9d", 11);
        int32_t disp = 4096 - 32 - 8;
        memory_copy(stub + 3, &disp, 4);
        jump(stub + 11, image + 0x1538e8);
        stub[25] = 0x9d;
        jump(stub + 26, image + 0x15382f);
        Byte branch[6] = {0x0f, 0x85};
        disp = (int32_t)((intptr_t)stub - (intptr_t)(image + 0x15382f));
        memory_copy(branch + 2, &disp, 4);
        if (!stage(0x153829, branch, 6)) return 0;
    }
    int overrides = option(L"Files", L"EnableMediaOverrides", 1) == 1;
    if (!matches(0xbe1afd, "\xe8\xf2\xa3\x65\xff", 5) ||
        !matches(0x27e158, "\x48\x8b\xc4\x4c\x89\x48\x20", 7) ||
        !drift_call(0xbe1afd, relay + 3136, bind_home_assists, 0))
        return 0;
    if (!setup_badge() || !setup_drivers() || !fm6_mods_hooks(image, relay + 1200, mods, overrides, stage))
        return 0;
    DWORD old;
    return VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &old) &&
           FlushInstructionCache(GetCurrentProcess(), relay, 4096);
}

static int plan_parental_locks(void) {
    if (option(L"Compatibility", L"DisableParentalLocks", 1) != 1) return 1;
    /* Mirror FM6's local Allowed branches for UGC (247) and multiplayer (254).
       The two profile fields are not adjacent in this build. */
    static const char entry[] = "\x48\x89\x4c\x24\x08\x53\x56\x57";
    return matches(0x526a40, entry, 8) && matches(0x526b14, entry, 8) &&
           matches(0x526b00, "\xc7\x43\x4c\x03\x00\x00\x00", 7) &&
           matches(0x526bd4, "\xc7\x43\x44\x03\x00\x00\x00", 7) &&
           stage(0x526a40, "\xc7\x41\x4c\x03\x00\x00\x00\xc3", 8) &&
           stage(0x526b14, "\xc7\x41\x44\x03\x00\x00\x00\xc3", 8);
}

static int plan_offline_vip(int vip) {
    /* Always enter the local profile's flag update, even when clearing a
       previously granted crown. Keep ESI native for profile serialization
       and change only bit zero of the runtime flags in EBP on refresh. */
    static const struct {
        unsigned rva, size;
        const char *before, *on, *off;
    } edits[] = {
        {0x253a3f, 3, "\x8a\x58\x08", "\xb3\x01\x90", "\xb3\x01\x90"},
        {0x95e1e8, 3, "\x80\xcb\x01", 0, "\x80\xe3\xfe"},
        {0x58d4f4, 13, "\x40\x8a\xea\x48\x8b\xf9\x40\x8a\xf2\x40\x80\xe6\x01",
         "\x8b\xea\x83\xcd\x01\x48\x8b\xf9\x8b\xf2\x83\xe6\x01",
         "\x8b\xea\x83\xe5\xfe\x48\x8b\xf9\x8b\xf2\x83\xe6\x01"},
        {0x4ab5d7, 5, "\xe8\x10\x15\x00\x00", "\xb0\x01\x90\x90\x90", "\xb0\x00\x90\x90\x90"},
        {0xc855c4, 3, "\x8a\x50\x08", "\xb2\x01\x90", "\xb2\x00\x90"},
        {0xc8a5d6, 3, "\x8a\x48\x08", "\xb1\x01\x90", "\xb1\x00\x90"},
        {0xcf592a, 3, "\x8a\x48\x08", "\xb1\x01\x90", "\xb1\x00\x90"}, /* Local race results */
        /* The alternate result builder zeroes VIP. Inline the true branch
           of cf521c here only. ECX holds capped base CR. Set VIP, store
           bonus CR and exchange ECX into EAX for the existing addition. */
        {0xcf5e8f, 8, "\x48\x8b\xcb\xe8\x85\xf3\xff\xff", "\xc6\x43\x74\x01\x89\x4b\x68\x91", 0},
    };
    if (!matches(0xcf521c, "\x80\x79\x74\x00\x74\x06\x8b\x01\x89\x41\x68\xc3", 12) ||
        !matches(0xcf5e8a, "\x89\x0b\x89\x4b\x08", 5))
        return 0;
    for (unsigned i = 0; i < ARRAY_COUNT(edits); ++i) {
        const char *replacement = vip ? edits[i].on : edits[i].off;
        if (!matches(edits[i].rva, edits[i].before, edits[i].size) ||
            (replacement && !stage(edits[i].rva, replacement, edits[i].size)))
            return 0;
    }
    return 1;
}

typedef struct {
    int x, y, width, height;
    float min_depth, max_depth;
} GearViewport;
static unsigned gear_height;

static int gear_pixel(int pixel) {
    return (int)(((int64_t)pixel * gear_height + (pixel < 0 ? -540 : 540)) / 1080);
}
static void gear_viewport(void *renderer, const GearViewport *input) {
    GearViewport rect = *input;
    rect.x = gear_pixel(input->x);
    rect.y = gear_pixel(input->y);
    rect.width = gear_pixel(input->x + input->width) - rect.x;
    rect.height = gear_pixel(input->y + input->height) - rect.y;
    ((void (*)(void *, const GearViewport *))(*(void ***)renderer)[6])(renderer, &rect);
}
static int plan(int mods, const wchar_t *directory) {
    static wchar_t path[PATH_CAPACITY];
    if (option(L"Frontend", L"FixGearingGraph", 1) == 1 && path_join(path, directory, L"data\\azimuth.ini")) {
        gear_height = GetPrivateProfileIntW(L"title-64f9397e", L"resolution", 1080, path);
        if (gear_height >= 360 && gear_height <= 16384 && gear_height != 1080) {
            /* TransGraphRenderer passes its unscaled viewport at rbp-50h. */
            static const Byte original[] = {0x48, 0x8b, 0x01, 0xc5, 0xf8, 0x29, 0x44, 0x24, 0x30,
                                            0xc5, 0xfb, 0x11, 0x4c, 0x24, 0x40, 0xff, 0x50, 0x30};
            Byte code[] = {0x48, 0x8d, 0x55, 0xb0, 0x48, 0xb8, 0,    0,    0,
                           0,    0,    0,    0,    0,    0xff, 0xd0, 0x90, 0x90};
            void *callback = (void *)gear_viewport;
            memory_copy(code + 6, &callback, 8);
            if (!matches(0xcff5c5, original, sizeof(original)) || !stage(0xcff5c5, code, 8) ||
                !stage(0xcff5cd, code + 8, 10))
                return 0;
        }
    }
    if (!setup_my_designs()) return 0;
    if (option(L"Frontend", L"UnlockMenuFrameRate", 1) == 1) {
        // Other classes share the native setter, so only redirect these slots.
        static const unsigned slots[] = {0x19f3a88, 0x19f41a8};
        void *original = image + 0x849940, *replacement = frame_present_mode;
        for (unsigned i = 0; i < ARRAY_COUNT(slots); ++i)
            if (!matches(slots[i], &original, 8) || !stage(slots[i], &replacement, 8)) return 0;
    }
    if (option(L"Frontend", L"StartOnHomeTab", 1) == 1) {
        /* F100 starts with Home_LastPlayedBtn. On fresh entry take the
           existing focus jump before the expansion redirects. Leave
           the fallthrough that restores a saved button unchanged. */
        if (!matches(0xbddc21, "\x48\x8d\x15\x18\x4b\x6e\x00", 7) ||
            !matches(0xbddc32, "\x80\xbb\xb8\x01\x00\x00\x00\x74\x32", 9) ||
            !matches(0xbddc68, "\xe9\xbc\x00\x00\x00", 5) ||
            !matches(0xbddd29, "\x48\x8d\x55\xb8\x48\x83\x7d\xd0\x10", 9) || !stage(0xbddc3a, "\x2d", 1))
            return 0;
    }
    if (option(L"Frontend", L"SkipIntro", 1) == 1) {
        /* Follow FM6's native DisableSplashIntro branches. */
        /* The renderer separately draws Flagship_LogoParade_Turn10.png
           before the queue starts. Take its no-background branch. */
        if (!(matches(0x3a41dc, "\x80\xb8\x99\x24\0\0\0\x75\x28", 9) &&
              matches(0xa06b33, "\x41\x38\xb4\x24\xd7\x30\x00\x00\x74\x2e", 10) &&
              matches(0xa06c4d, "\x41\x38\xb4\x24\xd7\x30\x00\x00\x74\x07", 10) &&
              matches(0xa07e0c, "\x41\x38\xb4\x24\xd7\x30\x00\x00\x74\x3f", 10) &&
              matches(0xa08eb6, "\x44\x38\xb8\xd7\x30\x00\x00\x75\x2f", 9)))
            return 0;
        if (!stage(0x3a41e3, "\xeb", 1) || !stage(0xa06b3b, "\x66\x90", 2) ||
            !stage(0xa06c55, "\x66\x90", 2) || !stage(0xa07e14, "\x66\x90", 2) || !stage(0xa08ebd, "\xeb", 1))
            return 0;
    }
    if (option(L"Frontend", L"SkipPresentationVideo", 0) == 1) {
        if (!(matches(0xce1c55, "\x48\x8d\x4b\x28\xe8\x32\xd8\x46\xff", 9) &&
              matches(0xce1eb4, "\x85\xc0\x75\x19", 4)))
            return 0;
        if (!stage(0xce1c59, "\x0f\x1f\x44\0\0", 5) || !stage(0xce1eb6, "\x66\x90", 2)) return 0;
    }
    static const struct {
        unsigned table;
        Getter callback;
    } cameras[] = {{0x19eeb70, chase_low}, {0x19eedb0, chase_high}, {0x19eeff0, chase_low},
                   {0x19ef978, hood},      {0x19ef730, bumper},     {0x19ee660, driver}};
    for (unsigned i = 0; i < ARRAY_COUNT(cameras); ++i) {
        unsigned slot = cameras[i].table + 0x68;
        Byte *expected = image + (i < 3 ? 0x1ed934 : 0x4c3d40);
        if (!(i < 3 ? (matches(0x1ed934,
                               "\x80\xb9\x88\x01\x00\x00\x00\x48\x8b\x81\x80\x01\x00\x00\xc5\xfa\x10\x40\x1c",
                               19))
                    : (matches(0x4c3d40, "\x40\x53\x48\x83\xec\x20\x80\xb9\x08\x02\x00\x00\x00\x48\x8b\xd9",
                               16))) ||
            !matches(slot, &expected, 8) || !stage(slot, &cameras[i].callback, 8))
            return 0;
    }
    {
        if (!(matches(0x1768ec,
                      "\x48\x8b\x41\x38\x48\x89\x02\x48\x85\xc0\x74\x03\xff\x40\x10\x48\x8b\xc2\xc3", 19) &&
              matches(0x2e19cc, "\x40\x53\x48\x83\xec\x30\x48\x8b\x44\x24\x70\x48", 12) &&
              matches(0x255414, "\x48\x89\x4c\x24\x08\x53\x48\x83\xec\x30", 10) &&
              matches(0x2e200c, "\x40\x53\x48\x83\xec\x60\x48\xc7\x44\x24", 10)))
            return 0;
        Byte hook[14];
        jump(hook, resource_get);
        if (!stage(0x1768ec, hook, 14)) return 0;
    }
    void *init = image + 0xcaf580;
    void *replacement = video_init;
    if (!matches(0x1b74130, &init, 8) || !stage(0x1b74130, &replacement, 8)) return 0;
    init = image + 0x12c740;
    replacement = video_activate;
    if (!matches(0x1b74138, &init, 8) || !stage(0x1b74138, &replacement, 8)) return 0;
    init = image + 0xb93cd8;
    replacement = hud_activate;
    if (!matches(0x19b3b60, &init, 8) || !stage(0x19b3b60, &replacement, 8)) return 0;
    return setup_blur(mods);
}

static int refuse(const char *reason) {
    status_set(reason);
    log_append(reason);
    log_append("\r\n");
    return 0;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_test_music(unsigned scene, int *music) {
    return inherit_video_music(scene, music);
}
__declspec(dllexport) void fm6_test_unit(unsigned kind, Byte *box) {
    if (kind < 2) hud_set(HUD_POWER + kind, NULL, NULL, box);
}
__declspec(dllexport) int fm6_test_setting(unsigned i, int value, int accept) {
    if (i >= ARRAY_COUNT(keys)) return -1;
    if (value >= 0) values[i] = value;
    if (accept && active) save_settings(settings_page(i));
    return values[i];
}
__declspec(dllexport) int fm6_test_menu(const wchar_t *path, int reset, int flush) {
    if (path) {
        unsigned n = 0;
        while (path[n] && n + 1 < PATH_CAPACITY)
            ++n;
        if (path[n]) return -1;
        memory_copy(ini, path, (n + 1) * sizeof(wchar_t));
        load_settings();
        active = 1;
    }
    if (reset) reset_video();
    if (flush) fm6_shutdown();
    return values[BLUR];
}
__declspec(dllexport) int fm6_test_drift(unsigned i, Byte *box) {
    if (i >= ARRAY_COUNT(drift_defaults)) return -1;
    if (box) hud_set(HUD_MODE + i, NULL, NULL, box);
    return values[DRIFT_FIRST + i];
}
__declspec(dllexport) int fm6_test_drift_view(unsigned view) {
    return drift_view_enabled(view);
}
__declspec(dllexport) int fm6_test_driver_half(void) {
    return values[0];
}
__declspec(dllexport) unsigned Fm6TestPhotoExtra(void) {
    return sizeof(grid_overlay) + 20480;
}
__declspec(dllexport) int fm6_layout(char *src, size_t len, char *tmp) {
    return layout(src, len, tmp);
}
#endif
void fm6_mods_bind(Byte *);
int fm6_mods_prepare(const wchar_t *, const wchar_t *);
int fm6_initialize(unsigned title, Byte *game, const wchar_t *exe, const wchar_t *directory) {
    static const Byte digest[32] = {0x01, 0xee, 0x54, 0x46, 0xd7, 0xd5, 0xaf, 0xa6, 0x55, 0xda, 0xf8,
                                    0x77, 0x51, 0xe6, 0x3f, 0x9c, 0x2b, 0xff, 0x1e, 0x71, 0x32, 0x36,
                                    0x03, 0x7c, 0xa2, 0xa9, 0xb6, 0x30, 0x06, 0x42, 0xdb, 0xcf};
    if (image && count) return game == image && title == FM6_TITLE_ID;
    if (title != FM6_TITLE_ID || !directory || !exe || !path_join(ini, directory, L"FM6_ExtraOptions.ini"))
        return 0;
    if (!log_title_start(directory, L"FM6_ExtraOptions.log", "Forza Motorsport 6")) return 0;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    if (!game || !memory_read(game, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < 64 || dos.e_lfanew > 4096 || !memory_read(game + dos.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.TimeDateStamp != 0x58afb1cd || nt.OptionalHeader.SizeOfImage != 0x1fc8000 ||
        !sha256_verify_file(exe, 30932992, digest))
        return refuse("REFUSED: unsupported FM6 executable. Expected Monument 1.0.0.44.");
    ini_upgrade(ini, INI_FM6, log_append);
    log_title_settings(ini);
    if (GetPrivateProfileIntW(L"Global", L"Enabled", 1, ini) != 1) {
        status_set("OK: FM6 disabled in FM6_ExtraOptions.ini.");
        log_append(status_get());
        return 1;
    }
    image = game;
    favorites_open_ini(directory, L"FM6_ExtraOptions.ini");
    report = log_append;
    limit = 0;
    if (option(L"Experiments", L"LocalDrivatarLiveries", 1) == 1 &&
        path_join(library, directory, L"data\\titles\\64F9397E\\saves\\player-1"))
        limit = clamp(option(L"Experiments", L"MaxDrivatarLiveries", 5), 0, MAX_POOL);
    log_append(EO_LOG_SECTION("FEATURES"));
    log_append_value("LOCAL DESIGNS: FM6 opponent limit=", limit);
    load_settings();
    log_append(values[LAUNCH] ? "LAUNCH CONTROL: enabled for race starts.\r\n"
                              : "LAUNCH CONTROL: disabled.\r\n");
    int vip = option(L"Content", L"OfflineVIP", 1) == 1;
    log_append(EO_LOG_SECTION("MOD LOADER"));
    fm6_mods_bind(game);
    int mods = fm6_mods_prepare(exe, directory);
#ifdef FH2_TWEAKS_TEST
    // Exercise the full patch budget without requiring an installed mod.
    if (option(L"Test", L"IncludeModHooks", 0)) mods = 1;
#endif
    log_append(EO_LOG_SECTION("PATCH VERIFICATION"));
    if (!plan(mods, directory) || !plan_parental_locks() || !plan_offline_vip(vip) || !commit()) {
        if (relay) VirtualFree(relay, 0, MEM_RELEASE);
        relay = NULL;
        cockpit = &values[COCKPIT];
        count = 0;
        return refuse("REFUSED: FM6 patch verification or allocation failed. No changes applied.");
    }
    log_append(EO_LOG_SECTION("INITIALIZATION"));
    if (GetPrivateProfileIntW(L"Compatibility", L"GenerateMissingSaveCommits", 1, ini) == 1)
        azimuth_repair_title_markers((unsigned char *)GetModuleHandleW(NULL), FM6_TITLE_ID, log_append);
    active = 1;
    log_append_value("FM6 sites installed: ", count);
    status_set("OK: Forza Motorsport 6 Extra Options initialized.");
    log_append("OK: Forza Motorsport 6 Extra Options initialized.\r\n");
    return 1;
}
