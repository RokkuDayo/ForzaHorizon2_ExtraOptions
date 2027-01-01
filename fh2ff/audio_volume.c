#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

/* Audio: a master volume, and the game's own audio sliders really silent at 0, as Extra Options'
   (fh2/audio_volume.c, docs/fh2/AUDIO_ZERO_VOLUME_NOTES.md) in FH2.

    - Master volume: the FMOD master channel group's volume (the engine, [game+0x36C6BE8] with vtable
   0x2EBBB78, its studio +0x7F0 -> core (game+0x1AC1460) -> master channel group (game+0x19BE800) -> setVolume
   (game+0x19BD460)).
    - Silent at 0: the game's Audio options (music, effects, voices, cars, tyres) still mix in a little at 0;
   a category at 0 is muted with its VCA's fader (found by its GUID, the same in Fast & Furious's
      MasterBank.strings.bank, with game+0x1AC16E0), sent through FMOD's own command queue as the game's
      setFaderLevel is (the queue's helpers game+0x1B124B0 ... game+0x1B12670, command vtable game+0x2372FF8),
   never written into a live mixer. The engine's audio options (AudioEngineFmod::SetAudioOptions, its vtable
   slot game+0x2EBBBF8) and the snapshot manager's update (game+0x2EBE788) are hooked: the first says which
   categories are at 0, the second applies the mutes and the volume on the audio's own thread.

   FH2FF_ExtraOptions.ini [In-game]: MasterVolume=100. */

enum {
    ENGINE = 0x36c6be8,
    ENGINE_VTABLE = 0x2ebbb78,
    GET_CORE = 0x1ac1460,
    GET_VCA = 0x1ac16e0,
    MASTER_GROUP = 0x19be800,
    SET_VOLUME = 0x19bd460,
    LOCK_CONTEXT = 0x1b124b0,
    SCOPE_ENTER = 0x1b12620,
    QUEUE_FULL = 0x1b14360,
    QUEUE_ALLOC = 0x1b12e50,
    QUEUE_SUBMIT = 0x1b13ab0,
    SCOPE_LEAVE = 0x1b12670,
    FADER_COMMAND = 0x2372ff8,
    OPTIONS_SLOT = 0x2ebbbf8,
    OPTIONS = 0x1045590,
    MIXER_SLOT = 0x2ebe788,
    MIXER = 0x1049d60
};

/* The game's five Audio Options VCAs (MasterBank.strings.bank): music, effects, voices, cars, tyres. */
static const unsigned char categories[5][16] = {
    {0x63, 0xd9, 0x65, 0x4f, 0x9a, 0xbb, 0xb8, 0x49, 0x80, 0xce, 0x16, 0xe9, 0xf3, 0xd7, 0x44, 0x0a},
    {0x65, 0x9e, 0xba, 0xc7, 0xb0, 0xd3, 0x8c, 0x4c, 0x95, 0x27, 0x65, 0xa1, 0x2d, 0xb6, 0x68, 0xc0},
    {0x45, 0x6d, 0x36, 0x6d, 0xfd, 0x47, 0xb9, 0x4d, 0xbf, 0x31, 0x19, 0x0b, 0x14, 0x1d, 0x09, 0xb5},
    {0x4b, 0xc3, 0x1c, 0x4b, 0xba, 0x60, 0xa3, 0x4d, 0x8d, 0x4f, 0xbf, 0x88, 0x80, 0xd5, 0x33, 0x54},
    {0x98, 0xf1, 0x89, 0x95, 0x4b, 0xb3, 0xf2, 0x41, 0x97, 0x4e, 0x86, 0x8a, 0x2c, 0x0a, 0x12, 0xc5}};

static volatile LONG version = 1;
static volatile LONG desired_mutes; /* the categories at 0, as the game's options last said */
static unsigned applied;            /* the audio thread's */
static void *mix_engine;
static LONG volume_applied;
static ULONGLONG next_try;

typedef void (*OptionsFn)(void *engine, const void *options);
typedef void (*MixerFn)(void *manager);
static OptionsFn options_original;
static MixerFn mixer_original;

static unsigned char *engine(void) {
    unsigned char *e;
    void *table;
    if (!memory_read_pointer(fh2ff_game + ENGINE, (void **)&e) || !e || !memory_read_pointer(e, &table) ||
        table != fh2ff_game + ENGINE_VTABLE)
        return NULL;
    return e;
}

/* FMOD's setFaderLevel for a VCA, through its command queue. */
static int fader(void *studio, void *strip, int mute) {
    void *context = NULL, *scope = NULL, *command = NULL;
    int result = ((int (*)(void *, void **))(fh2ff_game + LOCK_CONTEXT))(studio, &context);
    if (result) return result;
    if (!((unsigned char *)context)[0xfd]) return 0x65;
    result = ((int (*)(void **, void *))(fh2ff_game + SCOPE_ENTER))(&scope, context);
    if (!result) {
        unsigned char *queue = *(unsigned char **)((unsigned char *)context + 0x78);
        command = queue + 0x200;
        if (!((unsigned char (*)(void *))(fh2ff_game + QUEUE_FULL))(queue))
            result = ((int (*)(void *, void **, unsigned))(fh2ff_game + QUEUE_ALLOC))(
                *(void **)(queue + 0x1e8), &command, 0x20);
        if (!result && command) {
            unsigned char *bytes = command;
            *(void **)bytes = fh2ff_game + FADER_COMMAND;
            *(unsigned long long *)(bytes + 8) = 0x20;
            *(unsigned *)(bytes + 0x10) = (unsigned)(uintptr_t)strip;
            *(float *)(bytes + 0x18) = mute ? 0.0f : 1.0f;
            result = ((int (*)(void *, void *))(fh2ff_game + QUEUE_SUBMIT))(queue, command);
        }
    }
    ((int (*)(void **))(fh2ff_game + SCOPE_LEAVE))(&scope);
    return result;
}

static void refresh(unsigned char *e) {
    if (e != mix_engine) mix_engine = e, applied = 0, next_try = 0, volume_applied = 0;
    void *studio = *(void **)(e + 0x7f0);
    if (!studio) return;
    unsigned desired = (unsigned)desired_mutes;
    unsigned changed = desired ^ applied;
    if (changed && GetTickCount64() >= next_try) {
        for (int i = 0; i < 5; ++i)
            if (changed & (1u << i)) {
                void *strip = NULL;
                int status = ((int (*)(void *, const void *, unsigned, void **))(fh2ff_game + GET_VCA))(
                    studio, categories[i], 0, &strip);
                if (!status && strip && !fader(studio, strip, (desired >> i) & 1))
                    applied = (applied & ~(1u << i)) | (desired & (1u << i));
            }
        next_try = GetTickCount64() + 500;
    }
    LONG v = version;
    if (v != volume_applied) {
        void *core = NULL, *master = NULL;
        if (!((int (*)(void *, void **))(fh2ff_game + GET_CORE))(studio, &core) && core &&
            !((int (*)(void *, void **))(fh2ff_game + MASTER_GROUP))(core, &master) && master) {
            ((int (*)(void *, float))(fh2ff_game + SET_VOLUME))(master,
                                                                fh2ff_setting(FH2FF_MASTER_VOLUME) / 100.0f);
            volume_applied = v;
        }
    }
}

static void on_mixer(void *manager) {
    __try {
        unsigned char *e = engine();
        if (e) refresh(e);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    mixer_original(manager);
}

static void on_options(void *e, const void *options) {
    options_original(e, options);
    unsigned mutes = 0;
    for (int i = 0; i < 5; ++i) {
        float level;
        if (memory_read((const unsigned char *)options + 0xc + i * 4, &level, sizeof(level)) && level <= 0)
            mutes |= 1u << i;
    }
    desired_mutes = (LONG)mutes;
    InterlockedIncrement(&version); /* the options set the master group's volume too: ours again after */
}

/* The Audio page changed the master volume: the mixer sets it again. */
void fh2ff_audio_changed(void) {
    InterlockedIncrement(&version);
}

/* Redirect only this checkpoint event's virtual dispatch. Leave the shared audio manager intact. */
static void ignore_checkpoint(void *manager, void *event) {
    (void)manager;
    (void)event;
}
static void checkpoint(Fh2ffContext *ctx) {
    static void *const muted[] = {NULL, (void *)ignore_checkpoint};
    if (!fh2ff_setting(FH2FF_CHECKPOINT)) ctx->r8 = (uintptr_t)muted;
}

static int start(void) {
    void *options_slot, *mixer_slot;
    if (!memory_read_pointer(fh2ff_game + OPTIONS_SLOT, &options_slot) ||
        !memory_read_pointer(fh2ff_game + MIXER_SLOT, &mixer_slot) || options_slot != fh2ff_game + OPTIONS ||
        mixer_slot != fh2ff_game + MIXER) {
        fh2ff_log("AUDIO: the audio engine's code isn't the 27 Jul 2015 exe's; the audio is the game's.\r\n");
        return 0;
    }
    if (!fh2ff_code_is(0x76097b, "\x4c\x8b\x03\x48\x8b\xd0\x48\x8b\xcb\x41\xff\x50\x08", 13) ||
        !fh2ff_hook_instruction(0x76097e, "\x48\x8b\xd0\x48\x8b\xcb", 6, -1, checkpoint) ||
        !fh2ff_hook_pointer(OPTIONS_SLOT, (void *)on_options, (void **)&options_original) ||
        !fh2ff_hook_pointer(MIXER_SLOT, (void *)on_mixer, (void **)&mixer_original))
        return 0;
    fh2ff_log("AUDIO: volume hooks installed.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_audio_volume = {"audio", start};
