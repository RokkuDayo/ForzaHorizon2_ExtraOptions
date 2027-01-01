#ifdef FH2_TWEAKS_TEST
static unsigned char *test_renderer;
#endif
static unsigned char *render_asset;

// The renderer clamps the requested level to the view range after applying
// the presentation mask. Override both requested and resolved levels here.
static unsigned finish_photo_lod(unsigned char *renderer, unsigned char *view, unsigned char *levels,
                                 unsigned char level) {
    unsigned char *active = __atomic_load_n(&render_asset, __ATOMIC_ACQUIRE);
    if (active && *(unsigned char **)(renderer + 0x1278) == active && (active[0xa0] & 1)) {
        levels[0] = level = 0xff;
    }
    levels[1] = level;
    return view[0x2d0] | ((unsigned)level << 8);
}

unsigned photo_render_lod(unsigned char *renderer, unsigned char *view, unsigned char *levels) {
    unsigned char level =
        ((unsigned char (*)(void *, void *, void *))(game_image + 0x1384b90))(renderer, view, levels);
    return finish_photo_lod(renderer, view, levels, level);
}

// World and showroom Photo Mode share this override. Keep the normal
// levels resident until the showroom layer has finished streaming.
static struct {
    unsigned char *presentation, *renderer, *asset, *preview_car;
    unsigned short mask;
    unsigned char enabled, added, shown, refreshed;
    uint64_t next;
} photo_lod;

// Run on the presentation thread. On exit preserve any intervening requests.
static void photo_layer_command(unsigned char *renderer, unsigned char *params) {
    unsigned char *asset = *(unsigned char **)(renderer + 0x1278);
    if (!asset) return;
    unsigned short wanted = *(unsigned short *)(asset + 0xa2);
    int remove = params[8];
    if (!!(wanted & 1) != remove) return;
    unsigned short requested = remove ? (wanted & ~1u) : 1;
#ifdef FH2_TWEAKS_TEST
    if (renderer == test_renderer) {
        *(unsigned short *)(asset + 0xa2) = remove ? requested : wanted | requested;
        return;
    }
#endif
    ((void (*)(void *, unsigned short, unsigned char))(game_image + 0x11b3dd0))(asset, requested, remove);
}

static int photo_layer_request(unsigned char *p, unsigned char *renderer, unsigned char remove) {
    if (p == renderer) {
        unsigned char params[16] = {0};
        params[8] = remove;
        photo_layer_command(renderer, params);
        return 1;
    }
    // Same deferred parameter allocation and lifetime as proxy slot 0x180.
    unsigned char *args =
        ((unsigned char *(*)(void *, unsigned))(game_image + 0x125d740))(*(void **)(p - 8), 16);
    if (!args) return 0;
    *(void **)args = game_image + 0x2ebe798;
    *(unsigned short *)(args + 8) = remove;
    ((void (*)(void *, void *, void *, unsigned, void *, unsigned char))(game_image + 0x107fd70))(
        p - 16, (void *)photo_layer_command, renderer, 16, args, 1);
    return 1;
}

static void photo_lod_update(unsigned char *car, int restore) {
    unsigned char *p = NULL, *r = NULL, *asset = NULL;
    void **vt = NULL;
    void *type = NULL;
    if (!car || !memory_read_pointer(car + 0x4d38, (void **)&p) || !p ||
        !memory_read_pointer(p, (void **)&vt) || !vt)
        return;
    r = p;
    if ((void *)vt == game_image + 0x2ebe7e0 || (void *)vt == game_image + 0x2ebef68) {
        if (!memory_read_pointer(p + 8, (void **)&r) || !r) return;
    }
    if (!memory_read_pointer(r, &type) ||
        (type != game_image + 0x2ec1450 && type != game_image + 0x2ec2b70) ||
        !memory_read_pointer(r + 0x1278, (void **)&asset) || !asset)
        return;
    unsigned short layers[2], mask;
    unsigned char enabled;
    if (!memory_read(asset + 0xa0, layers, sizeof(layers)) || !memory_read(r + 0x1b64, &mask, 2) ||
        !memory_read(asset + 0x4b90, &enabled, 1))
        return;
    if (!photo_lod.asset && !restore) {
        photo_lod.presentation = p;
        photo_lod.renderer = r;
        photo_lod.asset = asset;
        __atomic_store_n(&render_asset, asset, __ATOMIC_RELEASE);
        photo_lod.mask = mask;
        photo_lod.enabled = enabled;
        if (!(layers[1] & 1)) photo_lod.added = photo_layer_request(p, r, 0);
    }
    if (photo_lod.presentation != p || photo_lod.renderer != r || photo_lod.asset != asset) return;
    typedef void (*Enable)(void *, unsigned char);
    typedef void (*SetMask)(void *, unsigned short);
    if (restore) {
        if (photo_lod.shown) {
            ((SetMask)vt[0x180 / 8])(p, photo_lod.mask);
            ((Enable)vt[0x188 / 8])(p, photo_lod.enabled);
        }
        // Garage, Autoshow and Car Meet keep rendering the same presentation across the fade.
        // Its queued draws (13af6de) still reference layer resources. Restore
        // visibility above and let the scene retire them with the car.
        if (photo_lod.added && !parts.preview) photo_layer_request(p, r, 1);
    } else if (layers[0] & 1) {
        if (!enabled || mask != 1) {
            ((Enable)vt[0x188 / 8])(p, 1);
            ((SetMask)vt[0x180 / 8])(p, 1);
            photo_lod.shown = 1;
            photo_lod.refreshed = 0;
        } else if (!photo_lod.refreshed) {
            photo_lod.refreshed = 1;
            photo_environment_invalidate(parts.page);
        }
    }
}

// Hold the showroom car through the exit fade, even if the orbit camera
// has already detached. Never fall back to the parked world car.
static void photo_lod_apply(int restore) {
    if (parts.preview == 2) {
        // Borrow the local target retained before the orbit camera detached.
        if (parts.meet_car) photo_lod_update(parts.meet_car, restore);
        return;
    }
    if (parts.preview == 1) {
        if (!photo_lod.preview_car && !restore) {
            unsigned char *camera = part_ptr(part_ptr(game_image, 0x34e4588), 8);
            unsigned char *type = part_ptr(camera, 0);
            if (type != game_image + 0x2d50700 && type != game_image + 0x2d50900) return;
            unsigned char *car = garage_target(part_ptr(camera, 0x10));
            if (!car) return;
            ((void (*)(void *))(*(void ***)car)[2])(car);
            photo_lod.preview_car = car;
        }
        if (photo_lod.preview_car) photo_lod_update(photo_lod.preview_car, restore);
        return;
    }
    unsigned char *car = autodrive_game_get_car();
    if (car) {
        photo_lod_update(car, restore);
        autodrive_game_release_car(car);
    }
}

static void photo_lod_tick(void) {
    uint64_t now = clock_milliseconds();
    if (now < photo_lod.next) return;
    photo_lod.next = now + 200;
    photo_lod_apply(0);
}

static void photo_lod_finish(void) {
    __atomic_store_n(&render_asset, NULL, __ATOMIC_RELEASE);
    if (photo_lod.asset) photo_lod_apply(1);
    if (photo_lod.preview_car) autodrive_game_release_car(photo_lod.preview_car);
    photo_lod = (__typeof__(photo_lod)){0};
}

#ifdef FH2_TWEAKS_TEST
static void test_enable(unsigned char *r, unsigned char enabled) {
    (*(unsigned char **)(r + 0x1278))[0x4b90] = enabled;
}
static void test_mask(unsigned char *r, unsigned short mask) {
    *(unsigned short *)(r + 0x1b64) = mask;
}
__declspec(dllexport) int Fh2TestPhotoLods(int resident, int preview) {
    static unsigned char car[0x4d40], renderer[0x1b68], asset[0x4b98];
    static void *vt[50];
    unsigned char *saved = game_image;
    game_image = (unsigned char *)((uintptr_t)vt - 0x2ec1450);
    test_renderer = renderer;
    vt[48] = (void *)test_mask;
    vt[49] = (void *)test_enable;
    *(void **)(car + 0x4d38) = renderer;
    *(void ***)renderer = vt;
    *(void **)(renderer + 0x1278) = asset;
    unsigned short *layers = (unsigned short *)(asset + 0xa0);
    unsigned short *mask = (unsigned short *)(renderer + 0x1b64);
    *mask = 2;
    asset[0x4b90] = resident;
    layers[0] = 2;
    layers[1] = 2 | resident;
    int previous = parts.preview;
    void *previous_meet = parts.meet_car;
    parts.meet_car = NULL;
    parts.preview = 2;
    photo_lod_apply(0);
    int untouched = !photo_lod.asset && layers[1] == (2 | resident);
    parts.preview = preview == 2 ? 2 : 1;
    if (preview == 2)
        parts.meet_car = car;
    else
        photo_lod.preview_car = car;
    photo_lod_tick();
    unsigned char levels[2] = {0, 0};
    car[0x2d0] = 0x48;
    int ok = untouched && *mask == 2 && layers[1] == 3 && finish_photo_lod(renderer, car, levels, 0) == 0x48;
    layers[0] = 3;
    layers[1] |= 4;
    photo_lod_apply(0);
    ok = ok && *mask == 1 && asset[0x4b90] && finish_photo_lod(renderer, car, levels, 0) == 0xff48 &&
         levels[0] == 255 && levels[1] == 255 && finish_photo_lod(car, car, levels, 2) == 0x248;
    if (preview == 2)
        photo_lod_finish();
    else if (preview)
        photo_lod_apply(1);
    else {
        parts.preview = 0;
        photo_lod_update(car, 1);
    }
    parts.meet_car = previous_meet;
    parts.preview = previous;
    __atomic_store_n(&render_asset, NULL, __ATOMIC_RELEASE);
    photo_lod = (__typeof__(photo_lod)){0};
    ok = ok && finish_photo_lod(renderer, car, levels, 0) == 0x48;
    game_image = saved;
    test_renderer = NULL;
    return ok && *mask == 2 && asset[0x4b90] == resident && layers[1] == (6 | resident | !!preview);
}
#endif
