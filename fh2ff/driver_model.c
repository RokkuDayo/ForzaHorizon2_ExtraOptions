#include "fh2ff/internal.h"
#include "fh2/driver_options.h"
#include "fh2ff/settings.h"

/* Driver model: the player's driver can be The Stig, as Extra Options' "player character"
   (fh2/driver_options.c) in FH2. Fast & Furious's DriverModels table has the same two models as FH2's
   (default, stig), and media\drivers has both.

    - Each frame a car's render parameters are built by game+0xF8E1E0(car, out, request, flag), called at
      game+0x29BB18. That call is hooked: for the player's car (game+0xF91470's local-driver test, or a car
   with the player's car's owner, +0x4D00: the cinematic copies) the model's name goes into out+0x20 (an MSVC
   std::string, assigned with the game's own game+0x233190), so it's never written to a save or the database.
    - The free-roam driver is made separately, with the name "default" (a std::string made by game+0x2332E0,
   at game+0x13B5943): that call is given the model's name instead.

   FH2FF_ExtraOptions.ini [Driver]: Model=0 (0 the game's, otherwise DriverModels.Id). */

enum {
    BUILD_CALL = 0x29bb18,
    BUILD_CAR = 0xf8e1e0,
    ASSET_CALL = 0x13b5943,
    MAKE_STRING = 0x2332e0,
    IS_LOCAL_DRIVER = 0xf91470,
    ASSIGN = 0x233190,
    PLAYER_MANAGER = 0x3515e60,
    LOCAL_PLAYER = 0x225080,
    PLAYER_CAR = 0x2e0bb0,
    OWNER = 0x4d00
};

typedef struct {
    union {
        char text[16];
        const char *pointer;
    };
    size_t size, capacity;
} MsvcString;

typedef void (*BuildFn)(void *car, unsigned char *out, void *request, unsigned char flag);
typedef void *(*StringFn)(void *out, const char *text, size_t length);
static BuildFn build;
static StringFn make_string;

void *fh2ff_player_car(void) {
    void *manager;
    if (!memory_read_pointer(fh2ff_game + PLAYER_MANAGER, &manager) || !manager) return NULL;
    void *player = ((void *(*)(void *, int))(fh2ff_game + LOCAL_PLAYER))(manager, 0);
    if (!player) return NULL;
    void *car = NULL;
    ((void (*)(void *, void **))(fh2ff_game + PLAYER_CAR))(player, &car);
    if (car) ((void (*)(void *))(*(void ***)car)[3])(car); /* the game keeps its own reference */
    return car;
}

static int is_player(unsigned char *car) {
    if (((unsigned char (*)(void *))(fh2ff_game + IS_LOCAL_DRIVER))(car)) return 1;
    unsigned char *player = fh2ff_player_car();
    if (!player) return 0;
    void *owner = *(void **)(car + OWNER);
    return car == player || (owner && owner == *(void **)(player + OWNER));
}

static int is_player_guarded(unsigned char *car) {
    __try {
        return is_player(car);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void on_build(void *car, unsigned char *out, void *request, unsigned char flag) {
    build(car, out, request, flag);
    char model_name[128];
    driver_model_media(fh2ff_setting(FH2FF_PLAYER_CHARACTER), model_name);
    if (!model_name[0] || !out || !is_player_guarded(car)) return;
    MsvcString source;
    for (unsigned i = 0; i < sizeof(source); ++i)
        ((unsigned char *)&source)[i] = 0;
    source.pointer = model_name;
    source.size = text_length(model_name);
    source.capacity = source.size < 16 ? 16 : source.size; /* capacity >= 16: the text is at `pointer` */
    ((void *(*)(void *, const void *, size_t, size_t))(fh2ff_game + ASSIGN))(out + 0x20, &source, 0,
                                                                             ~(size_t)0);
}

static void *on_asset(void *out, const char *text, size_t length) {
    char model_name[128];
    driver_model_media(fh2ff_setting(FH2FF_PLAYER_CHARACTER), model_name);
    if (model_name[0]) text = model_name, length = text_length(model_name);
    return make_string(out, text, length);
}

static int start(void) {
    if (!fh2ff_calls(BUILD_CALL, BUILD_CAR) || !fh2ff_calls(ASSET_CALL, MAKE_STRING)) {
        fh2ff_log(
            "DRIVER: the game's driver code isn't the 27 Jul 2015 exe's; the driver is the game's.\r\n");
        return 0;
    }
    if (!fh2ff_hook_call(BUILD_CALL, (void *)on_build, (void **)&build) ||
        !fh2ff_hook_call(ASSET_CALL, (void *)on_asset, (void **)&make_string))
        return 0;
    fh2ff_log("DRIVER: player model hooks installed.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_driver_model = {"driver", start};
