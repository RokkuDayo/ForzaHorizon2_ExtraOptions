#include "shared/garage_recovery.h"
#include "shared/frame_present.h"
#include "shared/favorites.h"
#include "shared/ini_upgrade.h"
#include "shared/boot_diagnostics.h"
#include "shared/logging.h"
#include "fm5/fm5.h"
#include "fm5/patch.h"
#include "fm5/mods.h"
#include "fm5/carbin.h"
#include "fm5/camera.h"
#include "fm5/manufacturer.h"
#include "fm5/video.h"
#include "fm5/audio.h"
#include "fm5/vehicle.h"
#include "fm5/ui.h"
#include "fm5/driver.h"
#include "fm5/badge.h"
#include "fm5/start.h"
#include "fm5/designs.h"
#include "shared/sha256.h"
#include "shared/support.h"
#ifdef FH2_AZIMUTH
#include "shared/adapters/azimuth_markers.h"
#endif

typedef struct {
    const char *data;
    uintptr_t reserved;
    size_t length, capacity;
} GameString;
typedef unsigned char (*InitializeFiles)(void *);
typedef int (*LoadProfile)(void *, void *, unsigned);
typedef void (*SetVip)(void *, unsigned char);
typedef void *(*ProfileData)(void *);
typedef void *(*Allocate)(size_t);
typedef void *(*ConstructVolume)(void *, const GameString *, unsigned char);
typedef void (*Reference)(void *);
typedef unsigned char (*Mount)(void *, const GameString *, void **, unsigned, unsigned char, unsigned char,
                               const GameString *);
typedef void (*Sort)(void *);
typedef Fm5Site Site;

static unsigned char *image;
static int override_folders_enabled;
static wchar_t override_root[PATH_CAPACITY];
static wchar_t ini_path[PATH_CAPACITY];

#ifdef FH2_TWEAKS_TEST
static int fail_protection = -1;
#endif

static int rejected(const char *reason) {
    status_set(reason);
    log_append(reason);
    log_append("\r\n");
    return 0;
}

static int option(const wchar_t *section, const wchar_t *key) {
    int default_value = CompareStringOrdinal(key, -1, L"E3StartScreen", -1, FALSE) != CSTR_EQUAL;
    wchar_t value[16];
    GetPrivateProfileStringW(section, key, L"", value, ARRAY_COUNT(value), ini_path);
    /* Accept the previous FM5 spelling while publishing FH2's canonical name. */
    if (!value[0] && CompareStringOrdinal(key, -1, L"EnableMediaOverrides", -1, FALSE) == CSTR_EQUAL)
        GetPrivateProfileStringW(section, L"MediaOverrides", L"1", value, ARRAY_COUNT(value), ini_path);
    if (!value[0]) {
        value[0] = default_value ? L'1' : L'0';
        value[1] = 0;
    }
    if (value[0] == L'0' && !value[1]) return 0;
    if (value[0] == L'1' && !value[1]) return 1;
    log_append("CONFIG: invalid boolean; expected 0 or 1, using feature default.\r\n");
    return default_value;
}

static int verify_file_impl(const wchar_t *path) {
    static const unsigned char expected[32] = {
        0x94, 0xda, 0xd2, 0x18, 0x51, 0xd3, 0x35, 0xe9, 0xa3, 0x32, 0x31, 0xdc, 0x2a, 0x1d, 0xe2, 0xec,
        0xd4, 0xb9, 0x3e, 0xef, 0xdf, 0x5f, 0x67, 0x72, 0x08, 0x5b, 0xf6, 0x88, 0x6b, 0xf4, 0x7d, 0xb7};
    return sha256_verify_file(path, 39317504, expected);
}

static int verify_file(const wchar_t *path) {
    uint64_t begin = boot_diag_now();
    int result = verify_file_impl(path);
    boot_diag_end("boot.verify_game_executable", NULL, begin);
    return result;
}

static GameString borrowed(const char *text) {
    return (GameString){text, 0, text_length(text), 31};
}

static int readable_image(unsigned char *base) {
    uintptr_t cursor = (uintptr_t)base, end = cursor + FM5_IMAGE_SIZE;
    if (!base || end < cursor) return 0;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION region;
        if (VirtualQuery((void *)cursor, &region, sizeof(region)) != sizeof(region) ||
            region.State != MEM_COMMIT || region.AllocationBase != base ||
            (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return 0;
        DWORD protection = region.Protect & 0xff;
        if (protection != PAGE_READONLY && protection != PAGE_READWRITE && protection != PAGE_WRITECOPY &&
            protection != PAGE_EXECUTE_READ && protection != PAGE_EXECUTE_READWRITE &&
            protection != PAGE_EXECUTE_WRITECOPY)
            return 0;
        uintptr_t next = (uintptr_t)region.BaseAddress + region.RegionSize;
        if (next <= cursor) return 0;
        cursor = next;
    }
    return 1;
}

static int mount_folder(void *filesystem, const char *folder, unsigned priority) {
    void *storage = ((Allocate)(image + 0x1cdbb0))(0x50);
    if (!storage) return 0;
    GameString source = borrowed(folder), destination = borrowed("game:\\media\\");
    void *volume = ((ConstructVolume)(image + 0x794a50))(storage, &source, 1);
    if (!volume) return 0;
    void **methods = *(void ***)volume;
    ((Reference)methods[0x08 / 8])(volume);
    void **fs_methods = *(void ***)filesystem;
    /* FM5's native CMultiVolume retains the reference and owns all subsequent
       reads, async work and destruction. Zero flags disable hash.manifest
       filtering, so files newly added to these folders are visible too. */
    int success = ((Mount)fs_methods[0x1a8 / 8])(filesystem, &destination, &volume, priority, 0, 0, NULL);
    if (success) fm5_index_override(volume, override_root, priority == 0x7ffffffd);
    ((Reference)methods[0x10 / 8])(volume);
    return success;
}

static unsigned char initialize_files(void *filesystem) {
    unsigned char result = ((InitializeFiles)(image + 0x5fe0e0))(filesystem);
    if (!result) {
        log_append("FILES: native initialization failed; override mounts skipped.\r\n");
        return result;
    }
    int override =
        !override_folders_enabled || mount_folder(filesystem, "game:\\mediaoverride\\", 0x7ffffffe);
    int pc = !override_folders_enabled || mount_folder(filesystem, "game:\\mediapc\\", 0x7ffffffd);
    ((Sort)(*(void ***)filesystem)[0x1b8 / 8])(filesystem);
    fm5_mods_files(filesystem);
    fm5_mods_builtin_files(image);
    fm5_badge_files(filesystem);
    log_append(override && pc ? "FILES: override mounts ready.\r\n"
                              : "FILES: an override mount failed; native asset fallback retained.\r\n");
    return result;
}

static int load_profile(void *profile, void *owner, unsigned mode) {
    int result = ((LoadProfile)(image + 0x1a0490))(profile, owner, mode);
    if (result == 0) {
        /* This call is the local user's successful profile-load boundary. The
           network VIP callback need not run when playing offline. Synchronize
           the stored Main/IsVip value AND the native gamer-data flag before
           the caller publishes them to badge and reward consumers. */
        void *manager = *(void **)((unsigned char *)profile + 0x48);
        void *data = ((ProfileData)(*(void ***)manager)[0xe8 / 8])(manager);
        unsigned char flags = *((unsigned char *)data + 0x228);
        ((SetVip)(image + 0x1a12f0))(profile, (unsigned char)(flags | 1));
        log_append("VIP: profile synced.\r\n");
    }
    return result;
}

/* Startup-only transaction: check every enabled site before making any changes,
   acquire all write permissions first, and restore original bytes on failure. */
static int apply(Site *sites, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        unsigned char actual[16];
        if (sites[i].size > sizeof(actual) || !memory_read(image + sites[i].rva, actual, sites[i].size) ||
            !memory_equal(actual, sites[i].original, sites[i].size))
            return 0;
    }
    unsigned protected = 0;
    for (; protected < count; ++protected) {
#ifdef FH2_TWEAKS_TEST
        if ((int)protected == fail_protection) break;
#endif
        Site *site = sites + protected;
        if (!VirtualProtect(image + site->rva, site->size, PAGE_EXECUTE_READWRITE, &site->protection)) break;
    }
    if (protected != count) {
        while (protected) {
            Site *site = sites + --protected;
            DWORD unused;
            VirtualProtect(image + site->rva, site->size, site->protection, &unused);
        }
        return 0;
    }
    for (unsigned i = 0; i < count; ++i)
        memory_copy(image + sites[i].rva, sites[i].replacement, sites[i].size);
    int success = FlushInstructionCache(GetCurrentProcess(), image, FM5_IMAGE_SIZE) != 0;
    /* Reverse order matters when two sites share a page: the first saved
       protection is the one that restores the page's original protection. */
    for (unsigned i = count; i; --i) {
        Site *site = sites + i - 1;
        DWORD unused;
        if (!VirtualProtect(image + site->rva, site->size, site->protection, &unused)) success = 0;
    }
    if (!success) {
        for (unsigned i = 0; i < count; ++i) {
            Site *site = sites + i;
            DWORD unused;
            if (VirtualProtect(image + site->rva, site->size, PAGE_EXECUTE_READWRITE, &unused))
                memory_copy(image + site->rva, site->original, site->size);
        }
        FlushInstructionCache(GetCurrentProcess(), image, FM5_IMAGE_SIZE);
        for (unsigned i = count; i; --i) {
            Site *site = sites + i - 1;
            DWORD unused;
            VirtualProtect(image + site->rva, site->size, site->protection, &unused);
        }
    }
    return success;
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
    ((void (*)(void *, const GearViewport *))(*(void ***)renderer)[5])(renderer, &rect);
}
static unsigned prepare_gear_graph(Site *sites, const wchar_t *directory) {
    static wchar_t path[PATH_CAPACITY];
    if (!option(L"Frontend", L"FixGearingGraph") || !path_join(path, directory, L"data\\azimuth.ini"))
        return 0;
    gear_height = GetPrivateProfileIntW(L"title-7b35d917", L"resolution", 1080, path);
    if (gear_height == 1080 || gear_height < 360 || gear_height > 16384) return 0;
    /* TransGraphRenderer builds its viewport in 1080p layout units at rbp-40h.
       Replace only the by-value copy and SetViewport call, preserving the
       native push/pop. The verified 18-byte span needs two patch records. */
    unsigned char code[] = {0x48, 0x8d, 0x55, 0xc0, 0x48, 0xb8, 0,    0,    0,
                            0,    0,    0,    0,    0,    0xff, 0xd0, 0x90, 0x90};
    void *callback = (void *)gear_viewport;
    memory_copy(code + 6, &callback, 8);
    sites[0] =
        (Site){.rva = 0x52175b, .size = 8, .original = {0x48, 0x8b, 0x01, 0xc5, 0xf8, 0x29, 0x44, 0x24}};
    sites[1] = (Site){.rva = 0x521763,
                      .size = 10,
                      .original = {0x30, 0xc5, 0xfb, 0x11, 0x4c, 0x24, 0x40, 0xff, 0x50, 0x28}};
    memory_copy(sites[0].replacement, code, 8);
    memory_copy(sites[1].replacement, code + 8, 10);
    return 2;
}

int fm5_initialize(unsigned title_id, unsigned char *game, const wchar_t *executable,
                   const wchar_t *directory) {
    if (title_id != FM5_TITLE_ID) return 0;
    if (!path_join(ini_path, directory, L"FM5_ExtraOptions.ini") ||
        !log_title_start(directory, L"FM5_ExtraOptions.log", "Forza Motorsport 5"))
        return 0;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    if (!memory_read(game, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 64 ||
        dos.e_lfanew > 4096 || !memory_read(game + dos.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.TimeDateStamp != FM5_TIMESTAMP || nt.OptionalHeader.SizeOfImage != FM5_IMAGE_SIZE ||
        !readable_image(game) || !verify_file(executable))
        return rejected("REFUSED: unsupported or modified FM5 executable; no FM5 patches applied.");
    ini_upgrade(ini_path, INI_FM5, log_append);
    log_title_settings(ini_path);
    if (!option(L"Global", L"Enabled")) {
        status_set("OK: FM5 Extra Options disabled in FM5_ExtraOptions.ini.");
        log_append(status_get());
        log_append("\r\n");
        return 1;
    }
    image = game;
    log_append(EO_LOG_SECTION("FEATURES"));
    static Site sites[275];
    unsigned count = 0;
    count += prepare_gear_graph(sites + count, directory);
    if (option(L"Frontend", L"UnlockMenuFrameRate")) {
        static const unsigned slots[] = {0x22c3090, 0x22c34d0};
        void *original = image + 0x711620, *replacement = frame_present_mode;
        for (unsigned i = 0; i < ARRAY_COUNT(slots); ++i) {
            Site *site = &sites[count++];
            *site = (Site){.rva = slots[i], .size = 8};
            memory_copy(site->original, &original, 8);
            memory_copy(site->replacement, &replacement, 8);
        }
    }
    if (option(L"Frontend", L"SkipIntro")) {
        /* Follow all three native DisableSplashIntro=true paths, including the
           normal completion notification. The press-start screen is retained. */
        sites[count++] = (Site){0x13a345, 6, {0x0f, 0x85, 0x48, 3, 0, 0}, {0xe9, 0x49, 3, 0, 0, 0x90}, 0};
        sites[count++] = (Site){0x13a82c, 2, {0x75, 0x0b}, {0xeb, 0x0b}, 0};
        sites[count++] = (Site){0x13b9d5, 2, {0x74, 0x2d}, {0x90, 0x90}, 0};
        /* The early renderer installs its own legal background before the
           splash queue exists. Use its native no-intro loading background;
           keep renderer creation and all startup work after it intact. */
        sites[count++] = (Site){0x13c59f, 2, {0x75, 0x5e}, {0xeb, 0x5e}, 0};
        log_append("INTRO: skip enabled.\r\n");
    }
    if (option(L"Frontend", L"EnableMarketplace")) {
        /* Enable the UI property and its matching button action only. Never
           forge global connectivity, catalog responses or purchase results. */
        sites[count++] = (Site){.rva = 0x362bf4,
                                .size = 7,
                                .original = {0x0f, 0xb6, 0x05, 0x73, 0x09, 0x27, 0x02},
                                .replacement = {0xb8, 1, 0, 0, 0, 0x90, 0x90}};
        sites[count++] =
            (Site){.rva = 0x366025, .size = 2, .original = {0x74, 0x09}, .replacement = {0x90, 0x90}};
        log_append("MARKETPLACE: offline access enabled.\r\n");
    }
    if (option(L"Compatibility", L"DisableParentalLocks")) {
        /* CGamerProfile's UGC (247) and multiplayer (254) requests store
           their results in distinct fields. Use the native Allowed value:
           3, what each request's own already-privileged path writes
           (0x7d5745 for +0x40, 0x7d58b5 for +0x3c). 4 is the pending value
           the callers set before the request (0x7d59a2, 0x7d59c2); the
           Multiplayer gate (0x377b70) keeps polling it, so the tile would
           never open. */
        sites[count++] = (Site){0x7d5670,
                                10,
                                {0x48, 0x89, 0x4c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30},
                                {0xc7, 0x41, 0x40, 3, 0, 0, 0, 0xc3, 0x90, 0x90},
                                0};
        sites[count++] = (Site){0x7d57e0,
                                10,
                                {0x48, 0x89, 0x4c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30},
                                {0xc7, 0x41, 0x3c, 3, 0, 0, 0, 0xc3, 0x90, 0x90},
                                0};
        log_append("PARENTAL: local UGC and multiplayer privileges allowed.\r\n");
    }
    if (option(L"Content", L"OfflineVIP")) {
        /* Preserve the incoming gamer flags in EBP while enabling VIP bit 0.
           ESI is the separate boolean used by the native profile-value setter. */
        sites[count++] = (Site){0x1a130e,
                                13,
                                {0x0f, 0xb6, 0xea, 0x48, 0x8b, 0xf9, 0x0f, 0xb6, 0xf2, 0x40, 0x80, 0xe6, 1},
                                {0x89, 0xd5, 0x83, 0xcd, 1, 0x48, 0x8b, 0xf9, 0xbe, 1, 0, 0, 0},
                                0};
        Site thunk = {0x22e9f2,
                      12,
                      {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc},
                      {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0},
                      0};
        uintptr_t callback = (uintptr_t)load_profile;
        memory_copy(thunk.replacement + 2, &callback, sizeof(callback));
        sites[count++] = thunk;
        Site call = {0x22ea79, 5, {0xe8, 0x12, 0x1a, 0xf7, 0xff}, {0xe8, 0, 0, 0, 0}, 0};
        int32_t delta = (int32_t)(0x22e9f2 - 0x22ea79 - 5);
        memory_copy(call.replacement + 1, &delta, sizeof(delta));
        sites[count++] = call;
        log_append("VIP: offline sync enabled.\r\n");
    }
    size_t root_length = lstrlenW(executable);
    while (root_length && executable[root_length - 1] != L'\\' && executable[root_length - 1] != L'/')
        --root_length;
    if (root_length && root_length < PATH_CAPACITY) {
        memory_copy(override_root, executable, root_length * sizeof(wchar_t));
        override_root[root_length] = 0;
    }
    unsigned mod_sites =
        fm5_mods_prepare(game, sites + count, executable, directory, option(L"Mods", L"DatabaseCache"));
    log_append(EO_LOG_SECTION("MEDIA AND INTERFACE"));
    count += mod_sites;
    const unsigned recovery_stub = 0x1f30d4;
    Site recovery = {recovery_stub, 12, {0}, {0}, 0};
    for (unsigned j = 0; j < 12; ++j) recovery.original[j] = 0xcc;
    garage_thunk(recovery.replacement, 0x30);
    sites[count++] = recovery;

    // Profile initialization reads the saved build before the purchase check.
    // Keep both RSP-relative arguments and redirect the IsCarInstalled query.
    const unsigned early = 0x1d333a;
    Site args = {early, 13,
                 {0x48,0x8b,0x01,0x4c,0x8d,0x44,0x24,0x70,0x48,0x8d,0x94,0x24,0x80},
                 {0x4c,0x8d,0x44,0x24,0x70,0x48,0x8d,0x94,0x24,0x80,0x01,0,0}, 0};
    Site dispatch = {early + 13, 6, {0x01,0,0,0xff,0x50,0x30}, {0xe8,0,0,0,0,0x90}, 0};
    int32_t delta = (int32_t)(recovery_stub - (early + 18));
    memory_copy(dispatch.replacement + 1, &delta, 4);
    sites[count++] = args;
    sites[count++] = dispatch;

    for (unsigned i = 0; i < 2; ++i) {
        unsigned site = i ? 0x1f2e48 : 0x1f2dae;
        GarageCall call;
        garage_call(&call, 0x30, i ? 0xf0 : 0xe8, recovery_stub - site);
        // FM5's transaction holds up to 16 bytes per site.
        for (unsigned pos = 0; pos < call.size; pos += 16) {
            Site part = {site + pos, pos ? call.size - pos : 16, {0}, {0}, 0};
            memory_copy(part.original, call.original + pos, part.size);
            memory_copy(part.replacement, call.code + pos, part.size);
            sites[count++] = part;
        }
    }
    override_folders_enabled = option(L"Files", L"EnableMediaOverrides");
    {
        Site thunk = {0x5cf963,
                      12,
                      {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc},
                      {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0},
                      0};
        uintptr_t callback = (uintptr_t)initialize_files;
        memory_copy(thunk.replacement + 2, &callback, sizeof(callback));
        sites[count++] = thunk;
        Site call = {0x5cfc68, 5, {0xe8, 0x73, 0xe4, 2, 0}, {0xe8, 0, 0, 0, 0}, 0};
        int32_t delta = (int32_t)(0x5cf963 - 0x5cfc68 - 5);
        memory_copy(call.replacement + 1, &delta, sizeof(delta));
        sites[count++] = call;
        log_append(
            "FILES: mounts scheduled.\r\n");
    }
    if (option(L"Frontend", L"AllRimsCategory")) {
        count += fm5_rims_prepare(game, sites + count);
        log_append("RIMS: all categories enabled.\r\n");
    }
    count += fm5_camera_prepare(game, sites + count, directory, 1, 1, log_append);
    log_append("CAMERA: drift, FOV and motion blur enabled.\r\n");
    favorites_open_ini(directory, L"FM5_ExtraOptions.ini");
    count += fm5_manufacturer_prepare(game, sites + count, log_append, ini_path);
    log_append("MANUFACTURERS: grid enabled.\r\n");
    fm5_camera_menu_hide_level_faster(option(L"Frontend", L"HideLevelFasterNotification"));
    fm5_camera_menu_hide_drivatar_designs(option(L"Frontend", L"HideDrivatarDesignsButton"));
    fm5_start_configure(option(L"Frontend", L"E3StartScreen"));
    count += fm5_camera_menu_prepare(game, sites + count, 1, 1, log_append);
    count += fm5_vehicle_prepare(game, sites + count, ini_path);
    count += fm5_video_prepare(game, sites + count, directory, log_append);
    count += fm5_audio_prepare(game, sites + count);
    count += fm5_ui_prepare(game, sites + count, ini_path);
    // Both shop switches start at part 4. Move rear wing (9) into each
    // switch's visible-car case so the separate comparison can handle body kits (2).
    sites[count++] = (Site){0x494c05, 1, {1}, {0}, 0};
    sites[count++] = (Site){0x494b3f, 3, {0x83, 0xf9, 9}, {0x83, 0xf9, 2}, 0}; // VisualState_Aero
    sites[count++] = (Site){0x498595, 1, {1}, {0}, 0};
    sites[count++] = (Site){0x498570, 3, {0x83, 0xfa, 9}, {0x83, 0xfa, 2}, 0}; // ShowCar

    count += fm5_driver_prepare(game, sites + count, mod_sites != 0);
    count += fm5_badge_prepare(game, sites + count, directory);
    count += fm5_designs_prepare(game, sites + count, log_append);
    unsigned livery_sites = 0;
    int local_liveries = GetPrivateProfileIntW(L"Experiments", L"LocalDrivatarLiveries", 0, ini_path) != 0;
    if (local_liveries) {
        int maximum = (int)GetPrivateProfileIntW(L"Experiments", L"MaxDrivatarLiveries", 6, ini_path);
        if (maximum > 0)
            livery_sites =
                fm5_local_liveries_prepare(game, sites + count, directory, (unsigned)maximum, log_append);
        count += livery_sites;
    }
    log_append(EO_LOG_SECTION("INITIALIZATION"));
    if (!apply(sites, count))
        return rejected("REFUSED: FM5 patch bytes or page protections changed; no FM5 patches applied.");
    fm5_shutter_start(game);
    if (local_liveries)
        log_append(
            livery_sites
                ? "LOCAL DESIGNS: FM5 local Drivatar liveries enabled.\r\n"
                : "LOCAL DESIGNS: FM5 local Drivatar liveries unavailable. Check the lineup cap and save path.\r\n");
#ifdef FH2_AZIMUTH
    if (option(L"Compatibility", L"GenerateMissingSaveCommits")) {
        uint64_t begin = boot_diag_now();
        azimuth_repair_title_markers((unsigned char *)GetModuleHandleW(NULL), FM5_TITLE_ID, log_append);
        boot_diag_end("boot.generate_missing_save_commits", NULL, begin);
    }
#endif
    status_set("OK: FM5 Extra Options initialized (7B35D917).");
    log_append(status_get());
    log_append("\r\n");
    return 1;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int Fm5TestInitialize(unsigned title, void *game, const wchar_t *path,
                                            const wchar_t *directory) {
    return fm5_initialize(title, game, path, directory);
}
__declspec(dllexport) void Fm5TestProtectionFailure(int index) {
    fail_protection = index;
}
#endif
