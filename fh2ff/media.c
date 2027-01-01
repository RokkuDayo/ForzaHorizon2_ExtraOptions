#include "fh2ff/internal.h"
#include "fh2ff/media.h"
#include "shared/loose_media_index.h"
#include "shared/addons.h"
#include "shared/addon_xml.h"
#include "shared/addon_archives.h"
#include "shared/addon_database.h"
#include "shared/carbin_patch.h"
#include "shared/plugins.h"
#include "shared/sha256.h"

/* Media, as FH2's (fh2/media_overrides.c, docs/common/MODS.md): loose files in Mount\mediaoverride and Mount\mediapc stand
   for the game's own (mediaoverride\UI\Scenes\X.xaml for media\UI.zip's Scenes\X.xaml), then each enabled mod's media
   folder (mods\Forza Horizon 2 Presents Fast & Furious\<Mod>\media; later loadorder.txt entries win), then the game's. Each is one of the game's own folder volumes, mounted over
   game:\media\ with the file system's own mount (no hash-manifest check) when the game first looks a file up.

   The Mod Platform (DWrite.dll) does the same in Fast & Furious, for mediaoverride, mediapc, its own layer and its car
   packs: it takes the file system's lookup (CFileSys vtable +0x210, game+0x2EB7208) as the game is mapped and checks
   that it, the lookup's code, operator new, the folder volume's constructor and the folder volume's vtable are the
   game's own; any of them changed and it mounts nothing. So none of those are touched here: the moment of the first
   lookup is taken from the file system's other lookups instead (thunks in their vtable slots that mount once, then
   go straight on), and our volumes have a copy of the folder volume's vtable. Both sets of mounts can be there: the
   mount refuses only the same volume twice (0x121CFD0: volume, path hash and path), and the volumes are sorted by
   priority, highest first (0x12212D0: seta). Ours are below every one of the platform's (its layer 0x7FFFFFFE, packs
   0x7FFFFFF0 down, mediaoverride 0x7FFFFF00 / mediapc 0x7FFFFEFF with the layer, else 0x7FFFFFFE / 0x7FFFFFFD), so its
   order is kept, and a second mediaoverride below its own is the same folder: nothing changes.

   Mods' folders are outside Mount, where the game can't read (Azimuth's file functions take game:\ paths), so as
   FM5's (fm5/mods.c) each is mounted as a game:\ name that isn't on disk, game:\__fh2ff_mods__\NNN\, and the game's imports a folder volume reads files with (GetFileAttributesExA, CreateFile2,
   FindFirstFileExA; CreateFileA, FMOD's sound banks) map those names to the real folders. Only those names: every other
   path goes on to Azimuth as before. A mod's folder is indexed when it is mounted, so a lookup of a file a mod doesn't
   have never reaches the disk. Its files are read only; FindFirstFileExA finds nothing in them, as FH2's mods.

   Also as FH2's: a mod's .zip files anywhere in its media folder are mounted with the game's own zip volume, no
   zipmanifest.xml needed (shared/addon_archives.c: media\Cars\X.zip stands for game:\media\Cars\X\, just below the
   mod's loose files); its .bk2 videos replace the game's (the Bink video system's open, BinkVideoSystem vtable +0x8,
   is given the file's game:\ name instead); and its <name>.carbin.json record patches are applied to the carbin the
   game would read (shared/carbin_patch.c, docs/common/CARBIN.md), from a volume of patched copies just below mediapc whose
   "does a file exist" builds each copy the first time the game asks for it.

   Addresses: the 27 Jul 2015 exe's (FH2's 24 Nov 2015 ones in docs/fh2ff/README.md); each is checked before anything is
   changed, and a difference leaves this off with a line in the log. */

enum {
    FF_ALLOCATE = 0x3286d0,          /* operator new (FH2 0x3229C0) */
    FF_FOLDER_VOLUME = 0x1206420,    /* folder volume constructor (this, const string &folder, bool) (FH2 0x11E05A0) */
    FF_FOLDER_VTABLE_SET = 0x1206475,/* in it: lea rax, [folder volume vtable] */
    FF_FOLDER_VTABLE = 0x2ef3c30,    /* its RTTI locator; the methods follow (FH2 0x2EAB910) */
    FF_FILESYSTEM_VTABLE = 0x2eb6ff8,/* CFileSys's methods (FH2 0x2E6ED18); +0x210 the lookup, the platform's */
    FF_MOUNT = 0x121e030,            /* CFileSys +0x1E8 mount a volume (FH2 0x11F82B0) */
    FF_SORT = 0x12297d0,             /* CFileSys +0x1F8 sort the volumes (FH2 0x12039D0) */
    FF_IMPORT_ATTRIBUTES_A = 0x1df7f18, /* the game's import slots (FH2 0x1DD0F28, 0x1DD1120, 0x1DD1148, 0x1DD11B0) */
    FF_IMPORT_FIND_FIRST_A = 0x1df8128,
    FF_IMPORT_CREATE_FILE2 = 0x1df8150,
    FF_IMPORT_CREATE_FILE_A = 0x1df81b0,
    FF_ZIP_VOLUME = 0x1205c20,       /* zip volume constructor (FH2 0x11DFDA0), 0x1E8 bytes */
    FF_VIDEO_OPEN_SLOT = 0x2ef0968,  /* BinkVideoSystem vtable +0x8 (FH2 0x2EA8650): open(system, out, name, flags) */
    FF_VIDEO_OPEN = 0x11c5ec0,       /* (FH2 0x11A0710) */
    FF_FILE_MODE = 0x1207110,        /* a native open's flags as CreateFile's (FH2 0x11E1290) */
};

/* Our volumes' priorities: highest first (docs/fh2ff/README.md). */
#define PRIORITY_OVERRIDE 0x7ffffe00u
#define PRIORITY_PC 0x7ffffdffu
#define PRIORITY_CARBIN 0x7ffffdfeu   /* patched carbins: below mediaoverride and mediapc, which win, as FH2's */
#define PRIORITY_FIRST_MOD 0x70000001u /* + 2 * its place in loadorder.txt, as FH2's; its zips 0x70000000 + 2n */
#define MAX_MODS 128

/* CFileSys's lookups (each calls the lookup at +0x210) and its open and asynchronous open, and the game's method in
   each slot. The first call of any of them, with the root volume there (+0x68), mounts the folders. */
#define SLOT_COUNT 13
static const struct { unsigned offset, method; } slots[SLOT_COUNT] = {
    {0x38, 0x1210830}, {0x48, 0x1224070}, {0xe8, 0x121fa00}, {0xf8, 0x1217d30}, {0x100, 0x1219900},
    {0x118, 0x121a4e0}, {0x120, 0x1219dc0}, {0x138, 0x1213670}, {0x148, 0x1213b10}, {0x150, 0x12128d0},
    {0x168, 0x1219590}, {0x178, 0x121b8e0}, {0x1a0, 0x121bb10},
};

typedef struct {
    const char *data;
    uintptr_t reserved;
    size_t length, capacity;
} GameString;

typedef void *(*Allocate)(size_t);
typedef void *(*ConstructFolder)(void *, const GameString *, unsigned char);
typedef void (*Reference)(void *);
typedef unsigned char (*MountVolume)(void *, const GameString *, void **, unsigned, unsigned char, unsigned char,
                                     const void *);
typedef void (*SortVolumes)(void *);
typedef unsigned char (*FolderExists)(void *, const GameString *);
typedef void **(*OpenNativeFile)(void *, void **, const GameString *, unsigned, unsigned char, unsigned char, void *);
typedef void **(*OpenVideo)(void *, void **, const char *, unsigned char);

/* The thunks (below) read these by name. */
volatile unsigned char fh2ff_media_done __attribute__((used));
void *fh2ff_media_original[SLOT_COUNT] __attribute__((used));
void fh2ff_media_enter(void *filesystem) __attribute__((used));
extern void *const fh2ff_media_thunks[SLOT_COUNT];

/* Each thunk: once mounted, straight to the game's method; before, fh2ff_media_enter(the file system) first, with the
   method's register arguments (rcx, rdx, r8, r9, xmm0-3) kept. */
__asm__(
    ".intel_syntax noprefix\n"
    ".text\n"
    ".irp i,0,1,2,3,4,5,6,7,8,9,10,11,12\n"
    "fh2ff_media_thunk_\\i:\n"
    "    cmp byte ptr [rip + fh2ff_media_done], 0\n"
    "    jne 1f\n"
    "    push rcx\n"
    "    push rdx\n"
    "    push r8\n"
    "    push r9\n"
    "    sub rsp, 0x68\n"
    "    movdqu [rsp + 0x20], xmm0\n"
    "    movdqu [rsp + 0x30], xmm1\n"
    "    movdqu [rsp + 0x40], xmm2\n"
    "    movdqu [rsp + 0x50], xmm3\n"
    "    call fh2ff_media_enter\n"
    "    movdqu xmm0, [rsp + 0x20]\n"
    "    movdqu xmm1, [rsp + 0x30]\n"
    "    movdqu xmm2, [rsp + 0x40]\n"
    "    movdqu xmm3, [rsp + 0x50]\n"
    "    add rsp, 0x68\n"
    "    pop r9\n"
    "    pop r8\n"
    "    pop rdx\n"
    "    pop rcx\n"
    "1:\n"
    "    jmp qword ptr [rip + fh2ff_media_original + 8 * \\i]\n"
    ".endr\n"
    ".section .rdata,\"dr\"\n"
    ".p2align 3\n"
    ".globl fh2ff_media_thunks\n"
    "fh2ff_media_thunks:\n"
    ".irp i,0,1,2,3,4,5,6,7,8,9,10,11,12\n"
    "    .quad fh2ff_media_thunk_\\i\n"
    ".endr\n"
    ".text\n"
    ".att_syntax prefix\n");

static int overrides_enabled, io_known, zips_known, carbins_ready, io_ready, first_mounted;
static volatile LONG mount_thread, seen_revision;
static SRWLOCK mount_lock = SRWLOCK_INIT;
static void *folder_vtable[1 + 0x1f0 / sizeof(void *)], *carbin_vtable[1 + 0x1f0 / sizeof(void *)];
static FolderExists original_exists;
static LooseMediaIndex *mod_indexes[MAX_MODS];
static void *mod_volumes[MAX_MODS], *carbin_volume, *media_filesystem;
static wchar_t carbin_folder[PATH_CAPACITY];
static wchar_t *carbin_physical(const wchar_t *relative);

static char fold(char c) {
    if (c == '/') return '\\';
    return c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
}

/* ---- the game's names for the folders outside Mount ---- */

static wchar_t wfold(wchar_t c) {
    if (c == L'/') return L'\\';
    return c >= L'A' && c <= L'Z' ? (wchar_t)(c + (L'a' - L'A')) : c;
}

/* `text` starts with `prefix` (lower case), whatever the case and slashes. */
static int starts(const wchar_t *text, const char *prefix, unsigned *length) {
    unsigned i = 0;
    for (; prefix[i]; ++i)
        if (wfold(text[i]) != (wchar_t)(unsigned char)prefix[i]) return 0;
    *length = i;
    return 1;
}

static int starts_narrow(const char *text, const char *prefix) {
    for (unsigned i = 0; prefix[i]; ++i)
        if (fold(text[i]) != prefix[i]) return 0;
    return 1;
}

/* A path under a folder of ours: no empty, "." or ".." parts, none ending in a dot or space, no device characters. */
static int safe_relative(const wchar_t *text) {
    unsigned part = 0, i = 0;
    for (;; ++i) {
        wchar_t c = text[i];
        if (!c || c == L'\\' || c == L'/') {
            if (i == part || text[i - 1] == L'.' || text[i - 1] == L' ') return 0;
            if (!c) return i < 1024;
            part = i + 1;
        } else if (c < 32 || c == L':' || c == L'*' || c == L'?' || c == L'<' || c == L'>' || c == L'"' || c == L'|')
            return 0;
    }
}

/* 0: not one of our names; 1: mod, 2: temporary carbin, *physical the real file (to HeapFree); -1: ours, and no such file. */
static int alias_path(const wchar_t *path, wchar_t **physical) {
    unsigned at, more;
    *physical = NULL;
    if (!path || !starts(path, "game:\\__fh2ff_", &at)) return 0;
    const wchar_t *folder = NULL, *relative;
    int mod = -1;
    if (starts(path + at, "mods__\\", &more)) {
        const wchar_t *digits = path + at + more;
        for (unsigned i = 0; i < 3; ++i) {
            if (digits[i] < L'0' || digits[i] > L'9') return -1;
            mod = mod < 0 ? digits[i] - L'0' : mod * 10 + (digits[i] - L'0');
        }
        if (digits[3] != L'\\' && digits[3] != L'/') return -1;
        relative = digits + 4;
        if (mod >= MAX_MODS || !(folder = addons_media_folder((unsigned)mod)))
            return -1;
    } else if (starts(path + at, "carbin__\\", &more)) {
        relative = path + at + more;
        if (!safe_relative(relative)) return -1;
        *physical = carbin_physical(relative);
        return *physical ? 2 : -1;
    } else
        return -1;
    if (!safe_relative(relative)) return -1;
    if (mod >= 0) {
        /* AudioGlobals can be requested before the database accepts the mod. */
        if (!addons_media_active((unsigned)mod) &&
            !((!lstrcmpiW(relative, L"audio\\AudioGlobals.xml") || !lstrcmpiW(relative, L"audio/AudioGlobals.xml")) &&
              addon_xml_early_audio((unsigned)mod))) return -1;
        const LooseMediaIndex *index = __atomic_load_n(&mod_indexes[mod], __ATOMIC_ACQUIRE);
        char narrow[1024 * 3];
        int n = WideCharToMultiByte(CP_UTF8, 0, relative, -1, narrow, sizeof(narrow), NULL, NULL);
        if (n > 1 && loose_media_xml_patch(index, narrow, (size_t)n - 1)) {
            *physical = addon_xml_path((unsigned)mod, relative);
            if (*physical) return 1;
        }
        if (n > 1 && !loose_media_may_exist(index, narrow, (size_t)n - 1)) {
            *physical = plugins_media_file((unsigned)mod, narrow, (size_t)n - 1);
            return *physical ? 1 : -1;
        }
    }
    wchar_t *out = HeapAlloc(GetProcessHeap(), 0, PATH_CAPACITY * sizeof(wchar_t));
    if (!out) return -1;
    if (!path_join(out, folder, relative)) {
        HeapFree(GetProcessHeap(), 0, out);
        return -1;
    }
    for (wchar_t *p = out; *p; ++p)
        if (*p == L'/') *p = L'\\';
    *physical = out;
    return 1;
}

/* The same for a narrow (UTF-8) path; *wide the converted path when it is ours. */
static int alias_narrow(const char *path, wchar_t **physical) {
    *physical = NULL;
    if (!path || !starts_narrow(path, "game:\\__fh2ff_")) return 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    wchar_t *wide = n > 0 ? HeapAlloc(GetProcessHeap(), 0, (size_t)n * sizeof(wchar_t)) : NULL;
    if (!wide) return -1;
    int result = MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, n) ? alias_path(wide, physical) : -1;
    HeapFree(GetProcessHeap(), 0, wide);
    return result ? result : -1;
}

static int read_only(DWORD access, DWORD disposition) {
    return disposition == OPEN_EXISTING &&
           !(access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE | WRITE_DAC |
                       WRITE_OWNER | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA));
}

static HANDLE refused(wchar_t *physical, DWORD error) {
    if (physical) HeapFree(GetProcessHeap(), 0, physical);
    SetLastError(error);
    return INVALID_HANDLE_VALUE;
}

typedef BOOL(WINAPI *AttributesA)(LPCSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
typedef HANDLE(WINAPI *FindFirstA)(LPCSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
typedef HANDLE(WINAPI *CreateFile2Fn)(LPCWSTR, DWORD, DWORD, DWORD, LPCREATEFILE2_EXTENDED_PARAMETERS);
typedef HANDLE(WINAPI *CreateFileAFn)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static AttributesA original_attributes;
static FindFirstA original_find_first;
static CreateFile2Fn original_create_file2;
static CreateFileAFn original_create_file_a;

static BOOL WINAPI attributes_a(LPCSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID data) {
    wchar_t *physical;
    int ours = alias_narrow(path, &physical);
    if (!ours) return original_attributes(path, level, data);
    /* a mod's media came in since (its database merged): its zips are mounted at the file system's next lookup */
    if ((unsigned)InterlockedCompareExchange(&seen_revision, 0, 0) != addons_media_revision())
        __atomic_store_n(&fh2ff_media_done, 0, __ATOMIC_RELEASE);
    if (ours < 0) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    BOOL result = GetFileAttributesExW(physical, level, data);
    DWORD error = GetLastError();
    HeapFree(GetProcessHeap(), 0, physical);
    SetLastError(error);
    return result;
}

static HANDLE WINAPI find_first_a(LPCSTR path, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS search,
                                  LPVOID filter, DWORD flags) {
    if (!path || !starts_narrow(path, "game:\\__fh2ff_"))
        return original_find_first(path, level, data, search, filter, flags);
    return refused(NULL, ERROR_FILE_NOT_FOUND);
}

static HANDLE open_physical(wchar_t *physical, DWORD access, DWORD sharing, LPSECURITY_ATTRIBUTES security,
                            DWORD disposition, DWORD flags, HANDLE template_file) {
    if (!read_only(access, disposition)) return refused(physical, ERROR_ACCESS_DENIED);
    HANDLE file = CreateFileW(physical, access, sharing | FILE_SHARE_READ, security, disposition,
                              flags ? flags : FILE_ATTRIBUTE_NORMAL, template_file);
    DWORD error = GetLastError();
    HeapFree(GetProcessHeap(), 0, physical);
    SetLastError(error);
    return file;
}

static HANDLE WINAPI create_file2(LPCWSTR path, DWORD access, DWORD sharing, DWORD disposition,
                                  LPCREATEFILE2_EXTENDED_PARAMETERS options) {
    wchar_t *physical;
    int ours = alias_path(path, &physical);
    if (!ours) return original_create_file2(path, access, sharing, disposition, options);
    if (ours < 0) return refused(NULL, ERROR_FILE_NOT_FOUND);
    if (ours == 2) sharing |= FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    return open_physical(physical, access, sharing, options ? options->lpSecurityAttributes : NULL, disposition,
                         options ? options->dwFileAttributes | options->dwFileFlags | options->dwSecurityQosFlags : 0,
                         options ? options->hTemplateFile : NULL);
}

static HANDLE WINAPI create_file_a(LPCSTR path, DWORD access, DWORD sharing, LPSECURITY_ATTRIBUTES security,
                                   DWORD disposition, DWORD flags, HANDLE template_file) {
    wchar_t *physical;
    int ours = alias_narrow(path, &physical);
    if (!ours) return original_create_file_a(path, access, sharing, security, disposition, flags, template_file);
    if (ours < 0) return refused(NULL, ERROR_FILE_NOT_FOUND);
    if (ours == 2) sharing |= FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    return open_physical(physical, access, sharing, security, disposition, flags, template_file);
}

/* The import slot at game+rva is for `name` (its import lookup entry names it): the game's own table, not its
   contents, which are Azimuth's functions. */
static int import_is(unsigned rva, const char *name) {
    unsigned char *game = fh2ff_game;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    if (!memory_read(game, &dos, sizeof(dos)) || !memory_read(game + dos.e_lfanew, &nt, sizeof(nt))) return 0;
    IMAGE_DATA_DIRECTORY imports = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (unsigned at = imports.VirtualAddress; at && at + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= FH2FF_IMAGE_SIZE;
         at += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        IMAGE_IMPORT_DESCRIPTOR d;
        if (!memory_read(game + at, &d, sizeof(d)) || !d.Name) return 0;
        if (!d.FirstThunk || !d.OriginalFirstThunk || rva < d.FirstThunk) continue;
        unsigned index = (rva - d.FirstThunk) / 8, i = 0;
        uint64_t entry = 0;
        for (; i <= index; ++i)
            if (!memory_read(game + d.OriginalFirstThunk + i * 8, &entry, 8) || !entry) break;
        if (i <= index || (rva - d.FirstThunk) % 8 || (entry & IMAGE_ORDINAL_FLAG64) || entry >= FH2FF_IMAGE_SIZE)
            continue;
        char text[32];
        size_t n = text_length(name) + 1;
        return n <= sizeof(text) && memory_read(game + entry + 2, text, n) && memory_equal(text, name, n);
    }
    return 0;
}

static int hook_import(unsigned rva, void *detour, void **original) {
    void *volatile *slot = (void *volatile *)(fh2ff_game + rva);
    DWORD protection, unused;
    if (!*slot || !VirtualProtect((void *)slot, sizeof(void *), PAGE_READWRITE, &protection)) return 0;
    *original = *slot;
    InterlockedExchangePointer(slot, detour);
    VirtualProtect((void *)slot, sizeof(void *), protection, &unused);
    return 1;
}

/* At the first lookup: Azimuth has filled the game's imports by then (the game reads its files through them). */
static int hook_io(void) {
    static int done, ready;
    if (done) return ready;
    done = 1;
    io_ready = ready = io_known && hook_import(FF_IMPORT_ATTRIBUTES_A, (void *)attributes_a, (void **)&original_attributes) &&
            hook_import(FF_IMPORT_FIND_FIRST_A, (void *)find_first_a, (void **)&original_find_first) &&
            hook_import(FF_IMPORT_CREATE_FILE2, (void *)create_file2, (void **)&original_create_file2) &&
            hook_import(FF_IMPORT_CREATE_FILE_A, (void *)create_file_a, (void **)&original_create_file_a);
    if (io_known && !ready) fh2ff_log("MEDIA: the game's file imports couldn't be redirected; mods' media isn't mounted.\r\n");
    return ready;
}

/* ---- mounting ---- */

static GameString borrowed(const char *text) { return (GameString){text, 0, text_length(text), 31}; }

/* The game's folder volume names archive selectors ("<*>0") as files on disk; they aren't (as FH2's and the
   platform's volumes). */
static unsigned char folder_exists(void *volume, const GameString *path) {
    const char *text = path->capacity < 16 ? (const char *)path : path->data;
    for (size_t i = 0; i < path->length; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c < 32 || c == '<' || c == '>' || c == '*' || c == '?' || c == '"' || c == '|') return 0;
    }
    return original_exists(volume, path);
}

/* A car read from one of our volumes (a mod's complete carbin, a patched copy, mediaoverride's) asks that volume for
   its models by their full game:\media\ names; a folder volume can't find those (it would look in
   game:\__fh2ff_mods__\NNN\game:\...). Those go to the whole file system instead, as FH2's (media_overrides.c's
   absolute_media_filesystem). */
static void *absolute_path(const GameString *path) {
    return path->length > 12 && starts_narrow(path->capacity < 16 ? (const char *)path : path->data, "game:\\media\\")
               ? media_filesystem : NULL;
}

typedef DWORD (*FileAttributes)(void *, const GameString *);
typedef unsigned (*FileHash)(void *, const GameString *);
typedef void **(*OpenAsyncFile)(void *, void **, const GameString *, unsigned, void *, unsigned, unsigned, unsigned char);
static FileAttributes original_folder_attributes;
static FileHash original_folder_hash;
static OpenNativeFile original_folder_open;
static OpenAsyncFile original_folder_async;

static int read_mode(unsigned flags) {
    struct { DWORD disposition, access, sharing, attributes; unsigned char valid; } mode;
    ((void *(*)(void *, unsigned))(fh2ff_game + FF_FILE_MODE))(&mode, flags);
    return mode.valid && mode.disposition == OPEN_EXISTING && mode.access == GENERIC_READ;
}

static unsigned char volume_exists(void *volume, const GameString *path) {
    void *fs = absolute_path(path);
    return fs ? ((FolderExists)(*(void ***)fs)[0xe8 / 8])(fs, path) : folder_exists(volume, path);
}

static DWORD volume_attributes(void *volume, const GameString *path) {
    void *fs = absolute_path(path);
    return fs ? ((FileAttributes)(*(void ***)fs)[0xf8 / 8])(fs, path) : original_folder_attributes(volume, path);
}

static unsigned volume_hash(void *volume, const GameString *path) {
    void *fs = absolute_path(path);
    return fs ? ((FileHash)(*(void ***)fs)[0x120 / 8])(fs, path) : original_folder_hash(volume, path);
}

static void **volume_open(void *volume, void **out, const GameString *path, unsigned flags, unsigned char a,
                          unsigned char b, void *extra) {
    void *fs = absolute_path(path);
    if (!fs) return original_folder_open(volume, out, path, flags, a, b, extra);
    *out = NULL;
    return read_mode(flags) ? ((OpenNativeFile)(*(void ***)fs)[0x138 / 8])(fs, out, path, flags, a, b, extra) : out;
}

static void **volume_async(void *volume, void **out, const GameString *path, unsigned flags, void *device, unsigned a,
                           unsigned b, unsigned char c) {
    void *fs = absolute_path(path);
    if (!fs) return original_folder_async(volume, out, path, flags, device, a, b, c);
    *out = NULL;
    return read_mode(flags) ? ((OpenAsyncFile)(*(void ***)fs)[0x148 / 8])(fs, out, path, flags, device, a, b, c) : out;
}

static int mount_folder(void *filesystem, const char *folder, unsigned priority, void **vtable, void **made) {
    void *storage = ((Allocate)(fh2ff_game + FF_ALLOCATE))(0x50);
    if (!storage) return 0;
    GameString source = borrowed(folder), destination = borrowed("game:\\media\\");
    void *volume = ((ConstructFolder)(fh2ff_game + FF_FOLDER_VOLUME))(storage, &source, 1);
    if (!volume) return 0;
    *(void ***)volume = vtable + 1;
    if (made) *made = volume; /* (the file system's reference keeps it) */
    void **methods = *(void ***)volume;
    ((Reference)methods[0x10 / 8])(volume);
    /* The file system keeps its own reference. Zero flags: no hash-manifest filtering, so new files are found. */
    int mounted = ((MountVolume)(*(void ***)filesystem)[0x1e8 / 8])(filesystem, &destination, &volume, priority, 0, 0,
                                                                    NULL);
    ((Reference)methods[0x18 / 8])(volume);
    if (!mounted && made) *made = NULL;
    return mounted;
}

static void retire_carbins(unsigned revision);
static void mount_all(void *filesystem) {
    int changed = 0;
    unsigned revision = addons_media_revision();
    if (first_mounted) goto archives;
    first_mounted = 1;
    media_filesystem = filesystem;
    if (overrides_enabled) {
        int over = mount_folder(filesystem, "game:\\mediaoverride\\", PRIORITY_OVERRIDE, folder_vtable, NULL);
        int pc = mount_folder(filesystem, "game:\\mediapc\\", PRIORITY_PC, folder_vtable, NULL);
        changed |= over | pc;
        fh2ff_log(over && pc ? "MEDIA: mediaoverride and mediapc mounted over game:\\media\\.\r\n"
                             : "MEDIA: mediaoverride or mediapc couldn't be mounted; the game's files are used.\r\n");
    }
    if (hook_io()) {
        unsigned mods = addons_configured() ? addons_count() : 0, mounted = 0;
        if (mods > MAX_MODS) {
            fh2ff_log_int("MEDIA: only the first 128 mods' media is read; mods: ", mods);
            mods = MAX_MODS;
        }
        for (unsigned i = 0; i < mods; ++i) {
            const wchar_t *folder = addons_media_folder(i);
            if (!folder) continue;
            __atomic_store_n(&mod_indexes[i], loose_media_index_create(folder), __ATOMIC_RELEASE);
            char source[] = "game:\\__fh2ff_mods__\\000\\";
            unsigned digit = sizeof("game:\\__fh2ff_mods__\\") - 1;
            source[digit] = (char)('0' + i / 100);
            source[digit + 1] = (char)('0' + i / 10 % 10);
            source[digit + 2] = (char)('0' + i % 10);
            if (mount_folder(filesystem, source, PRIORITY_FIRST_MOD + 2 * i, folder_vtable, &mod_volumes[i])) {
                ++mounted;
                changed = 1;
            } else
                fh2ff_log_int("MEDIA: a mod's media folder couldn't be mounted; its place in loadorder.txt: ", i + 1);
        }
        if (mounted) fh2ff_log_int("MEDIA: mods' media folders mounted (later loadorder.txt entries win): ", mounted);
        if (mods && carbins_ready) {
            if (mount_folder(filesystem, "game:\\__fh2ff_carbin__\\", PRIORITY_CARBIN, carbin_vtable, &carbin_volume))
                changed = 1;
            else
                fh2ff_log("MODS CARBIN: the patched carbins' volume couldn't be mounted; carbin patches aren't read.\r\n");
        }
    }
archives:
    /* mods' zips: those whose media is in use now (a mod with a database once it's merged), each once */
    if (io_ready && zips_known && addons_configured() && addons_count()) changed |= addon_archives_mount(filesystem) > 0;
    if (carbins_ready) retire_carbins(revision);
    InterlockedExchange(&seen_revision, (LONG)revision);
    if (changed) ((SortVolumes)(*(void ***)filesystem)[0x1f8 / 8])(filesystem);
}

void fh2ff_media_enter(void *filesystem) {
    if (__atomic_load_n(&fh2ff_media_done, __ATOMIC_ACQUIRE)) return;
    LONG thread = (LONG)GetCurrentThreadId();
    void *root = NULL;
    /* not while mounting (the mount's own calls), nor before the file system has its root volume */
    if (InterlockedCompareExchange(&mount_thread, 0, 0) == thread ||
        !memory_read((unsigned char *)filesystem + 0x68, &root, sizeof(root)) || !root)
        return;
    AcquireSRWLockExclusive(&mount_lock);
    if (!__atomic_load_n(&fh2ff_media_done, __ATOMIC_ACQUIRE)) {
        InterlockedExchange(&mount_thread, thread);
        mount_all(filesystem);
        InterlockedExchange(&mount_thread, 0);
        __atomic_store_n(&fh2ff_media_done, 1, __ATOMIC_RELEASE);
    }
    ReleaseSRWLockExclusive(&mount_lock);
}

/* ---- carbin patches (docs/common/CARBIN.md), as FH2's (fh2/carbin_runtime.h) ----
   The patched copies' volume (game:\__fh2ff_carbin__\ over game:\media\, just below mediapc) answers "does a file
   exist" for X.carbin when an enabled mod has media\X.carbin.json: the first time, the carbin the game would read
   without it (the first volume below it that has it: the game's car zip, or a mod's complete carbin) is read through
   that volume, each mod's patch from that one on (a later mod's complete carbin replaces earlier patches) is applied,
   and the result is written to mods\Cache\fh2ff-carbins. The game's lookup asks it under the file system's lock, so
   the volume list read here doesn't change meanwhile. The copy's opens are the folder volume's own, through the
   imports above (game:\__fh2ff_carbin__\<path>). A patch that fails leaves the carbin as it was. */

typedef struct CarbinEntry {
    struct CarbinEntry *next;
    unsigned revision;
    int ready;
    HANDLE keeper;
    wchar_t physical[MAX_PATH];
    char relative[];
} CarbinEntry;

static CarbinEntry *volatile carbin_entries;
static SRWLOCK carbin_lock = SRWLOCK_INIT;
static unsigned carbin_count;

static const char *string_text(const GameString *s) { return s->capacity < 16 ? (const char *)s : s->data; }

static int same_text(const char *a, size_t length, const char *b) {
    for (size_t i = 0; i < length; ++i)
        if (!b[i] || fold(a[i]) != fold(b[i])) return 0;
    return !b[length];
}

static int ends_with(const char *text, size_t length, const char *end) {
    size_t n = text_length(end);
    return length >= n && same_text(text + length - n, n, end);
}

/* The patched copy of `relative` (wide, from the imports), if there is one. */
static wchar_t *carbin_physical(const wchar_t *relative) {
    char narrow[1024 * 3];
    int n = WideCharToMultiByte(CP_UTF8, 0, relative, -1, narrow, sizeof(narrow), NULL, NULL);
    if (n < 2) return NULL;
    unsigned revision = addons_media_revision();
    for (CarbinEntry *e = InterlockedCompareExchangePointer((void *volatile *)&carbin_entries, NULL, NULL); e; e = e->next) {
        if (!e->ready || e->revision != revision || !same_text(narrow, (size_t)n - 1, e->relative)) continue;
        size_t bytes = ((size_t)lstrlenW(e->physical) + 1) * sizeof(wchar_t);
        wchar_t *out = HeapAlloc(GetProcessHeap(), 0, bytes);
        if (out) memory_copy(out, e->physical, bytes);
        return out;
    }
    return NULL;
}

static void carbin_log(const wchar_t *path, const char *message) {
    char text[1024];
    int n = path ? WideCharToMultiByte(CP_UTF8, 0, path, -1, text, sizeof(text), NULL, NULL) : 0;
    log_append("MODS CARBIN: ");
    log_append(n > 0 ? text : "[path]");
    log_append(" | ");
    log_append(message);
    log_append("\r\n");
}

/* Mod `mod`'s file at `relative` (media-relative, narrow): its folder's, or one of its plugins' (HeapFree it). */
static wchar_t *mod_file(unsigned mod, const char *relative) {
    char path[1200]; /* (copied in, not initialized: no memcpy here) */
    unsigned at = sizeof("game:\\__fh2ff_mods__\\") - 1;
    size_t n = text_length(relative);
    if (mod >= MAX_MODS || n + at + 5 >= sizeof(path)) return NULL;
    memory_copy(path, "game:\\__fh2ff_mods__\\000\\", at + 5);
    path[at] = (char)('0' + mod / 100);
    path[at + 1] = (char)('0' + mod / 10 % 10);
    path[at + 2] = (char)('0' + mod % 10);
    memory_copy(path + at + 4, relative, n + 1);
    wchar_t *physical;
    if (alias_narrow(path, &physical) <= 0) return NULL;
    DWORD attributes = GetFileAttributesW(physical);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        HeapFree(GetProcessHeap(), 0, physical);
        return NULL;
    }
    return physical;
}

static int read_patch(const wchar_t *path, JsonDocument *doc) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER bytes = {0};
    char *data = NULL;
    DWORD read = 0;
    if (GetFileSizeEx(file, &bytes) && bytes.QuadPart > 0 && bytes.QuadPart <= 16 * 1024 * 1024) {
        data = HeapAlloc(GetProcessHeap(), 0, (size_t)bytes.QuadPart + 1);
        if (data && (!ReadFile(file, data, (DWORD)bytes.QuadPart, &read, NULL) || read != (DWORD)bytes.QuadPart)) {
            HeapFree(GetProcessHeap(), 0, data);
            data = NULL;
        }
    }
    CloseHandle(file);
    if (!data) return 0;
    data[read] = 0;
    return addon_json_parse(doc, data, read);
}

static int sha_matches(const JsonValue *root, const unsigned char digest[32]) {
    const JsonValue *sha = addon_json_get(root, "base_sha256");
    if (!sha || sha->kind == JSON_NULL) return 1;
    if (sha->kind != JSON_STRING || sha->length != 64) return -1;
    int matches = 1;
    for (unsigned i = 0; i < 32; ++i) {
        unsigned value = 0;
        for (unsigned j = 0; j < 2; ++j) {
            char c = sha->text[i * 2 + j];
            unsigned digit = c >= '0' && c <= '9' ? (unsigned)(c - '0')
                             : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                             : c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10) : 99;
            if (digit > 15) return -1;
            value = value * 16 + digit;
        }
        if (value != digest[i]) matches = 0;
    }
    return matches;
}

/* The volume the game would read game:\media\<relative> from without the patched copies (*owner its mod, or -1),
   and its bytes. Called under the file system's lock (its list at +0x30..+0x38: 56-byte entries, sorted highest
   first: +0 priority, +8 volume, +0x10 where it's mounted, an MSVC string). */
static unsigned char *carbin_base(const char *relative, size_t *size, int *owner) {
    unsigned char *fs = media_filesystem, *begin, *end;
    *owner = -1;
    if (!fs || !memory_read_pointer(fs + 0x30, (void **)&begin) || !memory_read_pointer(fs + 0x38, (void **)&end) ||
        end <= begin || (size_t)(end - begin) % 56 || (size_t)(end - begin) > 56 * 8192)
        return NULL;
    char full[1100];
    size_t length = 12 + text_length(relative);
    if (length >= sizeof(full)) return NULL;
    memory_copy(full, "game:\\media\\", 12);
    memory_copy(full + 12, relative, length - 12 + 1);
    for (unsigned char *e = begin; e < end; e += 56) {
        unsigned priority = *(unsigned *)e;
        void *volume = *(void **)(e + 8);
        if (!volume || volume == carbin_volume || priority >= PRIORITY_CARBIN) continue;
        size_t mount_length = *(size_t *)(e + 0x20), capacity = *(size_t *)(e + 0x28);
        const char *mount = capacity >= 16 ? *(const char **)(e + 0x10) : (const char *)(e + 0x10);
        if (!mount || !mount_length || mount_length >= length) continue;
        size_t same = 0;
        while (same < mount_length && fold(full[same]) == fold(mount[same])) ++same;
        if (same != mount_length) continue;
        const char *sub = full + mount_length;
        if (mount[mount_length - 1] != '\\' && mount[mount_length - 1] != '/') {
            if (*sub != '\\' && *sub != '/') continue;
            ++sub;
        }
        GameString name = borrowed(sub);
        if (!((FolderExists)(*(void ***)volume)[0xe8 / 8])(volume, &name)) continue;
        for (unsigned i = 0; i < MAX_MODS; ++i)
            if (mod_volumes[i] == volume) *owner = (int)i;
        if (*owner < 0) *owner = addon_archives_volume_addon(volume);
        void *file = NULL;
        unsigned char *data = NULL;
        ((OpenNativeFile)(*(void ***)volume)[0x138 / 8])(volume, &file, &name, 0x8000001b, 1, 0, NULL);
        if (file) {
            void **methods = *(void ***)file;
            unsigned bytes = ((unsigned (*)(void *))methods[0xd8 / 8])(file);
            if (bytes && bytes <= 32 * 1024 * 1024) data = HeapAlloc(GetProcessHeap(), 0, bytes);
            if (data && ((unsigned (*)(void *, void *, unsigned))methods[0x90 / 8])(file, data, bytes) != bytes) {
                HeapFree(GetProcessHeap(), 0, data);
                data = NULL;
            }
            if (data) *size = bytes;
            ((Reference)methods[0x18 / 8])(file);
        }
        return data;
    }
    return NULL;
}

/* Keep the temporary file alive for this media revision. Native readers
   have independent file positions and can outlive the keeper. */
static int carbin_save(CarbinEntry *entry, const unsigned char *data, size_t size) {
    if (size > MAXDWORD || !GetTempFileNameW(carbin_folder, L"ff", 0, entry->physical)) return 0;
    HANDLE file = CreateFileW(entry->physical, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DeleteFileW(entry->physical);
        return 0;
    }
    DWORD wrote = 0;
    if (!WriteFile(file, data, (DWORD)size, &wrote, NULL) || wrote != size) {
        CloseHandle(file);
        return 0;
    }
    entry->keeper = file;
    return 1;
}

static void retire_carbins(unsigned revision) {
    /* Entries are published once and retained for lock-free lookups. Do not
       take the build lock here: building a carbin can re-enter the filesystem. */
    CarbinEntry *first = InterlockedCompareExchangePointer((void *volatile *)&carbin_entries, NULL, NULL);
    for (CarbinEntry *e = first; e; e = e->next) {
        if (e->revision == revision) continue;
        HANDLE keeper = InterlockedExchangePointer((void *volatile *)&e->keeper, NULL);
        if (keeper) CloseHandle(keeper);
    }
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int FfTestMediaSetup(const wchar_t *exe,const wchar_t *host) {
    addons_configure_fh2ff(exe,host);
    if(!addons_layout_prepare())return 0;
    addons_cache_configure(host,1,0);
    unsigned count=addons_count();
    for(unsigned i=0;i<count && i<MAX_MODS;i++){
        loose_media_index_destroy(mod_indexes[i]);
        const wchar_t *folder=addons_media_folder(i);
        mod_indexes[i]=folder?loose_media_index_create(folder):NULL;
    }
    return count;
}
__declspec(dllexport) int FfTestResolve(const char *name,wchar_t *out) {
    wchar_t *file=NULL;
    int result=alias_narrow(name,&file);
    if(file){lstrcpyW(out,file);HeapFree(GetProcessHeap(),0,file);}
    return result;
}
__declspec(dllexport) int FfTestCarbinLifetime(void) {
    static const char name[] = "test.carbin";
    CarbinEntry *e = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*e) + sizeof name);
    if (!e) return 0;
    memory_copy(e->relative, name, sizeof name);
    e->revision = addons_media_revision();
    if (!carbin_save(e, (const unsigned char *)"abc", 3)) {
        HeapFree(GetProcessHeap(), 0, e);
        return 0;
    }
    e->ready = 1;
    e->next = carbin_entries;
    carbin_entries = e;
    HANDLE a = create_file_a("game:\\__fh2ff_carbin__\\test.carbin", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE b = create_file2(L"game:\\__fh2ff_carbin__\\test.carbin", GENERIC_READ, 0, OPEN_EXISTING, NULL);
    retire_carbins(e->revision + 1);
    DWORD n;
    char c;
    int ok = ReadFile(a, &c, 1, &n, NULL) && n == 1 && c == 'a';
    if (a != INVALID_HANDLE_VALUE) CloseHandle(a);
    ok = ok && ReadFile(b, &c, 1, &n, NULL) && n == 1 && c == 'a';
    if (b != INVALID_HANDLE_VALUE) CloseHandle(b);
    carbin_entries = e->next;
    ok = ok && GetFileAttributesW(e->physical) == INVALID_FILE_ATTRIBUTES;
    HeapFree(GetProcessHeap(), 0, e);
    return ok;
}
#endif

static int carbin_build(CarbinEntry *entry) {
    const char *relative = entry->relative;
    char patch_name[1100];
    size_t length = text_length(relative);
    if (length + 6 > sizeof(patch_name)) return 0;
    memory_copy(patch_name, relative, length);
    memory_copy(patch_name + length, ".json", 6);
    unsigned mods = addons_count();
    if (mods > MAX_MODS) mods = MAX_MODS;
    wchar_t *patches[MAX_MODS];
    int any = 0;
    for (unsigned i = 0; i < mods; ++i) any |= (patches[i] = addons_media_active(i) ? mod_file(i, patch_name) : NULL) != NULL;
    if (!any && !addon_ids_changed(-1)) return 0;
    size_t bytes = 0;
    int owner = -1, applied = 0;
    unsigned char *data = carbin_base(relative, &bytes, &owner);
    if (data && !any && !(owner >= 0 && addon_ids_changed(owner))) {
        HeapFree(GetProcessHeap(), 0, data);
        data = NULL;
    }
    unsigned char digest[32] = {0};
    unsigned source_ordinal = 0, final_ordinal = 0;
    if (data) {
        Sha256Context sha;
        sha256_initialize(&sha);
        sha256_update(&sha, data, bytes);
        sha256_finalize(&sha, digest);
        if (bytes >= 23) memory_copy(&source_ordinal, data + 19, 4);
        final_ordinal = source_ordinal;
        if (owner >= 0 && addon_ids_changed(owner)) {
            final_ordinal = addon_ids_lookup((unsigned)owner, "Data_Car", "Id", source_ordinal);
            if (!carbin_remap_ids(data, bytes, addon_ids_carbin_value, (void *)(uintptr_t)(unsigned)owner)) {
                HeapFree(GetProcessHeap(), 0, data);
                data = NULL;
            } else
                applied = 1;
        }
    }
    for (unsigned i = 0; i < mods; ++i) {
        if (!patches[i]) continue;
        if ((int)i < owner)
            carbin_log(patches[i], "skipped: later mod supplies a complete carbin");
        else if (!data)
            carbin_log(patches[i], "skipped: base carbin could not be read");
        else {
            JsonDocument doc = {0};
            const char *error = NULL;
            unsigned char *merged = NULL;
            size_t merged_size = 0;
            void *temporary = NULL;
            if (!read_patch(patches[i], &doc))
                error = doc.error ? doc.error : "could not read patch (16 MiB maximum)";
            else {
                int match = sha_matches(doc.root, digest);
                if (match < 0)
                    error = "invalid base_sha256";
                else {
                    if (!match) carbin_log(patches[i], "WARNING: base SHA-256 differs; attempting record merge");
                    if (!addon_ids_carbin_json(i, doc.root, &temporary))
                        error = "ID reference remapping failed";
                    else if (carbin_patch_apply(data, bytes, doc.root, &merged, &merged_size, &error)) {
                        HeapFree(GetProcessHeap(), 0, data);
                        data = merged;
                        bytes = merged_size;
                        ++applied;
                        unsigned remapped = addon_ids_lookup(i, "Data_Car", "Id", source_ordinal);
                        if (remapped != source_ordinal) final_ordinal = remapped;
                        carbin_log(patches[i], "record patch applied");
                    }
                }
            }
            if (error) carbin_log(patches[i], error);
            addon_json_free(&doc);
            addon_ids_free_temporary(temporary);
        }
        HeapFree(GetProcessHeap(), 0, patches[i]);
    }
    if (data && applied && bytes >= 23) memory_copy(data + 19, &final_ordinal, 4);
    int ready = applied && carbin_save(entry, data, bytes);
    if (applied && !ready) log_append("MODS CARBIN: the patched copy couldn't be written; the carbin is used as it is.\r\n");
    if (data) HeapFree(GetProcessHeap(), 0, data);
    return ready;
}

/* The patched copies' volume's "does a file exist". */
static unsigned char carbin_exists(void *volume, const GameString *path) {
    (void)volume;
    void *fs = absolute_path(path);
    if (fs) return ((FolderExists)(*(void ***)fs)[0xe8 / 8])(fs, path);
    const char *text = string_text(path);
    size_t length = path->length;
    if (length < 8 || length > 1000 || !ends_with(text, length, ".carbin")) return 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c < 32 || c == ':' || c == '<' || c == '>' || c == '*' || c == '?' || c == '"' || c == '|') return 0;
    }
    unsigned revision = addons_media_revision();
    int ready = -1;
    AcquireSRWLockShared(&carbin_lock);
    for (CarbinEntry *e = carbin_entries; e; e = e->next)
        if (e->revision == revision && same_text(text, length, e->relative)) {
            ready = e->ready;
            break;
        }
    ReleaseSRWLockShared(&carbin_lock);
    if (ready >= 0) return (unsigned char)ready;
    AcquireSRWLockExclusive(&carbin_lock);
    for (CarbinEntry *e = carbin_entries; e; e = e->next)
        if (e->revision == revision && same_text(text, length, e->relative)) {
            ready = e->ready;
            break;
        }
    if (ready < 0 && carbin_count < 4096) {
        CarbinEntry *entry = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*entry) + length + 1);
        if (entry) {
            memory_copy(entry->relative, text, length);
            for (size_t i = 0; i < length; ++i)
                if (entry->relative[i] == '/') entry->relative[i] = '\\';
            entry->revision = revision;
            ready = entry->ready = carbin_build(entry);
            ++carbin_count;
            entry->next = carbin_entries;
            InterlockedExchangePointer((void *volatile *)&carbin_entries, entry);
        }
    }
    ReleaseSRWLockExclusive(&carbin_lock);
    return ready > 0;
}

/* ---- videos: a mod's media\X.bk2 (or mediaoverride's) for the game's ---- */

static OpenVideo original_video;
static char *video_names[64];
static unsigned video_count;
static SRWLOCK video_lock = SRWLOCK_INIT;

/* The game's name for a file that is there (a game:\ path of Mount's, through the game's import). */
static int game_file_exists(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    AttributesA attributes = *(AttributesA *)(fh2ff_game + FF_IMPORT_ATTRIBUTES_A);
    return attributes && attributes(path, GetFileExInfoStandard, &data) &&
           !(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

/* A kept copy of `name` (the video system may keep the pointer). */
static const char *video_name(const char *name) {
    const char *result = NULL;
    AcquireSRWLockExclusive(&video_lock);
    for (unsigned i = 0; i < video_count && !result; ++i)
        if (same_text(name, text_length(name), video_names[i])) result = video_names[i];
    if (!result && video_count < ARRAY_COUNT(video_names)) {
        size_t n = text_length(name) + 1;
        char *copy = HeapAlloc(GetProcessHeap(), 0, n);
        if (copy) {
            memory_copy(copy, name, n);
            result = video_names[video_count++] = copy;
            log_append("MODS VIDEO: ");
            log_append(copy);
            log_append("\r\n");
        }
    }
    ReleaseSRWLockExclusive(&video_lock);
    return result;
}

static const char *video_redirect(const char *filename) {
    if (!filename) return NULL;
    const char *p = filename;
    if (starts_narrow(p, "game:\\")) p += 6;
    while (*p == '\\' || *p == '/') ++p;
    if (!starts_narrow(p, "media\\")) return NULL;
    p += 6;
    char relative[600];
    size_t n = 0;
    for (; *p; ++p) {
        char c = *p == '/' ? '\\' : *p;
        if (c == '\\' && (!n || relative[n - 1] == '\\')) continue; /* (the game names some with doubled slashes) */
        if (n + 1 >= sizeof(relative)) return NULL;
        relative[n++] = c;
    }
    relative[n] = 0;
    wchar_t wide[600];
    if (n < 5 || !ends_with(relative, n, ".bk2") ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, relative, -1, wide, ARRAY_COUNT(wide)) ||
        !safe_relative(wide))
        return NULL;
    char name[700];
    if (overrides_enabled) {
        static const char *const folders[] = {"game:\\mediaoverride\\", "game:\\mediapc\\"};
        for (unsigned i = 0; i < 2; ++i) {
            size_t f = text_length(folders[i]);
            memory_copy(name, folders[i], f);
            memory_copy(name + f, relative, n + 1);
            if (game_file_exists(name)) return video_name(name);
        }
    }
    if (!io_ready || !addons_configured()) return NULL;
    for (unsigned i = addons_count() < MAX_MODS ? addons_count() : MAX_MODS; i; --i) {
        wchar_t *physical = addons_media_active(i - 1) ? mod_file(i - 1, relative) : NULL;
        if (!physical) continue;
        HeapFree(GetProcessHeap(), 0, physical);
        char *at = name;
        memory_copy(at, "game:\\__fh2ff_mods__\\000\\", 26);
        at[21] = (char)('0' + (i - 1) / 100);
        at[22] = (char)('0' + (i - 1) / 10 % 10);
        at[23] = (char)('0' + (i - 1) % 10);
        memory_copy(at + 25, relative, n + 1);
        return video_name(name);
    }
    return NULL;
}

static void **open_video(void *system, void **out, const char *filename, unsigned char flags) {
    const char *redirect = video_redirect(filename);
    return original_video(system, out, redirect ? redirect : filename, flags);
}

static int make_folder(wchar_t *path, const wchar_t *name) {
    if (!path_join(path, path, name)) return 0;
    if (!CreateDirectoryW(path,NULL) && GetLastError()!=ERROR_ALREADY_EXISTS) return 0;
    DWORD attributes=GetFileAttributesW(path);
    return attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY) &&
           !(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
}

/* mods\Cache\fh2ff-carbins beside the settings. Files are deleted on final close. */
static int prepare_carbin_folder(void) {
    const wchar_t *ini = fh2ff_ini_path();
    size_t length = (size_t)lstrlenW(ini);
    while (length && ini[length - 1] != L'\\' && ini[length - 1] != L'/') --length;
    if (length < 2 || length >= PATH_CAPACITY) return 0;
    memory_copy(carbin_folder, ini, (length - 1) * sizeof(wchar_t));
    carbin_folder[length - 1] = 0;
    if (!make_folder(carbin_folder, L"mods") || !make_folder(carbin_folder, L"Cache") ||
        !make_folder(carbin_folder, L"fh2ff-carbins"))
        return 0;
    return lstrlenW(carbin_folder) <= MAX_PATH - 15;
}

/* ---- start ---- */

static int pointer_is(unsigned rva, unsigned target) {
    void *value;
    return memory_read_pointer(fh2ff_game + rva, &value) && value == fh2ff_game + target;
}

static int start(void) {
    overrides_enabled = fh2ff_ini_int(L"Files", L"EnableMediaOverrides", 1) != 0;
    static const unsigned char allocate[] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83,
                                             0xec, 0x20, 0x8b, 0x15, 0x10, 0xfd, 0x28, 0x03};
    static const unsigned char construct[] = {0x48, 0x89, 0x4c, 0x24, 0x08, 0x56, 0x57, 0x41,
                                              0x56, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7, 0x44};
    static const unsigned char vtable_set[] = {0x48, 0x8d, 0x05, 0xbc, 0xd7, 0xce, 0x01}; /* lea rax, [0x2EF3C38] */
    int known = fh2ff_code_is(FF_ALLOCATE, allocate, sizeof(allocate)) &&
                fh2ff_code_is(FF_FOLDER_VOLUME, construct, sizeof(construct)) &&
                fh2ff_code_is(FF_FOLDER_VTABLE_SET, vtable_set, sizeof(vtable_set)) &&
                /* the folder volume's add reference, release and "does a file exist" */
                pointer_is(FF_FOLDER_VTABLE + 8 + 0x10, 0x132c450) && pointer_is(FF_FOLDER_VTABLE + 8 + 0x18, 0x13aa400) &&
                pointer_is(FF_FOLDER_VTABLE + 8 + 0xe8, 0x121f9f0) &&
                /* and its attributes, hash, open and asynchronous open (FH2 0x11F1D20, 0x11F3E60, 0x11ED470, 0x11ED9B0) */
                pointer_is(FF_FOLDER_VTABLE + 8 + 0xf8, 0x1217b00) && pointer_is(FF_FOLDER_VTABLE + 8 + 0x120, 0x1219c40) &&
                pointer_is(FF_FOLDER_VTABLE + 8 + 0x138, 0x1213240) && pointer_is(FF_FOLDER_VTABLE + 8 + 0x148, 0x1213780) &&
                pointer_is(FF_FILESYSTEM_VTABLE + 0x1e8, FF_MOUNT) && pointer_is(FF_FILESYSTEM_VTABLE + 0x1f8, FF_SORT);
    for (unsigned i = 0; known && i < SLOT_COUNT; ++i) known = pointer_is(FF_FILESYSTEM_VTABLE + slots[i].offset, slots[i].method);
    if (!known) {
        fh2ff_log("MEDIA: the game's file system isn't as expected; mediaoverride, mediapc and mods' media aren't "
                  "mounted.\r\n");
        return 0;
    }
    io_known = import_is(FF_IMPORT_ATTRIBUTES_A, "GetFileAttributesExA") &&
               import_is(FF_IMPORT_FIND_FIRST_A, "FindFirstFileExA") && import_is(FF_IMPORT_CREATE_FILE2, "CreateFile2") &&
               import_is(FF_IMPORT_CREATE_FILE_A, "CreateFileA");
    if (!io_known)
        fh2ff_log("MEDIA: the game's file imports aren't as expected; mods' media isn't mounted.\r\n");
    memory_copy(folder_vtable, fh2ff_game + FF_FOLDER_VTABLE, sizeof(folder_vtable));
    original_exists = (FolderExists)folder_vtable[1 + 0xe8 / 8];
    original_folder_attributes = (FileAttributes)folder_vtable[1 + 0xf8 / 8];
    original_folder_hash = (FileHash)folder_vtable[1 + 0x120 / 8];
    original_folder_open = (OpenNativeFile)folder_vtable[1 + 0x138 / 8];
    original_folder_async = (OpenAsyncFile)folder_vtable[1 + 0x148 / 8];
    folder_vtable[1 + 0xe8 / 8] = (void *)volume_exists;
    folder_vtable[1 + 0xf8 / 8] = (void *)volume_attributes;
    folder_vtable[1 + 0x120 / 8] = (void *)volume_hash;
    folder_vtable[1 + 0x138 / 8] = (void *)volume_open;
    folder_vtable[1 + 0x148 / 8] = (void *)volume_async;
    memory_copy(carbin_vtable, folder_vtable, sizeof(carbin_vtable));
    carbin_vtable[1 + 0xe8 / 8] = (void *)carbin_exists;
    /* mods' zips: the game's zip volume (as FH2's 0x11DFDA0; allocated 0x1E8 bytes and made with 0x8000001B by the
       game's own zip mounts, 0xFF7D81) */
    static const unsigned char zip[] = {0x48, 0x8b, 0xc4, 0x48, 0x89, 0x48, 0x08, 0x57, 0x41, 0x54, 0x41, 0x55};
    static const unsigned char file_mode[] = {0x8b, 0xc2, 0x4c, 0x8b, 0xc1, 0xc6, 0x41, 0x10, 0x01, 0x83, 0xe0, 0x07};
    if (!fh2ff_code_is(FF_FILE_MODE, file_mode, sizeof(file_mode))) {
        fh2ff_log("MEDIA: the game's file mode code isn't as expected; mediaoverride, mediapc and mods' media aren't "
                  "mounted.\r\n");
        return 0;
    }
    zips_known = io_known && fh2ff_code_is(FF_ZIP_VOLUME, zip, sizeof(zip));
    if (zips_known)
        addon_archives_bind_fh2ff(fh2ff_game);
    else if (io_known)
        fh2ff_log("MEDIA: the game's zip volume isn't as expected; mods' zips aren't mounted.\r\n");
    int mods_enabled=fh2ff_ini_int(L"Mods",L"Enabled",1)!=0;
    carbins_ready = mods_enabled && io_known && prepare_carbin_folder();
    if (mods_enabled && io_known && !carbins_ready)
        fh2ff_log("MODS CARBIN: mods\\Cache\\fh2ff-carbins couldn't be made; carbin patches aren't read.\r\n");
    if (pointer_is(FF_VIDEO_OPEN_SLOT, FF_VIDEO_OPEN)) {
        if (!fh2ff_hook_pointer(FF_VIDEO_OPEN_SLOT, (void *)open_video, (void **)&original_video))
            fh2ff_log("MODS VIDEO: the video system couldn't be hooked; videos aren't replaced.\r\n");
    } else
        fh2ff_log("MODS VIDEO: the video system isn't as expected; videos aren't replaced.\r\n");
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        if (!fh2ff_hook_pointer(FF_FILESYSTEM_VTABLE + slots[i].offset, fh2ff_media_thunks[i], &fh2ff_media_original[i])) {
            /* the ones before it go on to the game's methods; nothing is mounted */
            __atomic_store_n(&fh2ff_media_done, 1, __ATOMIC_RELEASE);
            fh2ff_log("MEDIA: the file system's methods couldn't be hooked; nothing is mounted.\r\n");
            return 0;
        }
    }
    fh2ff_log("MEDIA: override hook installed.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_media = {"Media", start};
