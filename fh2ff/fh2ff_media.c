#include "fh2ff/fh2ff_internal.h"
#include "fh2ff/fh2ff_media.h"
#include "fh2/loose_media_index.h"
#include "shared/addons.h"

/* Media, as FH2's (fh2/media_overrides.c, docs/MODS.md): loose files in Mount\mediaoverride and Mount\mediapc stand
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
   FM5's (fm5/fm5_mods.c) each is mounted as a game:\ name that isn't on disk, game:\__fh2ff_mods__\NNN\, and the game's imports a folder volume reads files with (GetFileAttributesExA, CreateFile2,
   FindFirstFileExA; CreateFileA, FMOD's sound banks) map those names to the real folders. Only those names: every other
   path goes on to Azimuth as before. A mod's folder is indexed when it is mounted, so a lookup of a file a mod doesn't
   have never reaches the disk. Its files are read only; FindFirstFileExA finds nothing in them, as FH2's mods.

   Addresses: the 27 Jul 2015 exe's (FH2's 24 Nov 2015 ones in docs/FH2FF.md); each is checked before anything is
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
};

/* Our volumes' priorities: highest first (docs/FH2FF.md). */
#define PRIORITY_OVERRIDE 0x7ffffe00u
#define PRIORITY_PC 0x7ffffdffu
#define PRIORITY_FIRST_MOD 0x70000001u /* + 2 * its place in loadorder.txt, as FH2's */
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

static int overrides_enabled, io_known;
static volatile LONG mount_thread;
static SRWLOCK mount_lock = SRWLOCK_INIT;
static void *folder_vtable[1 + 0x1f0 / sizeof(void *)];
static FolderExists original_exists;
static LooseMediaIndex *mod_indexes[MAX_MODS];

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

/* 0: not one of our names; 1: ours, *physical the real file (to HeapFree); -1: ours, and no such file. */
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
        if (mod >= MAX_MODS || !addons_media_active((unsigned)mod) || !(folder = addons_media_folder((unsigned)mod)))
            return -1;
    } else
        return -1;
    if (!safe_relative(relative)) return -1;
    if (mod >= 0) {
        const LooseMediaIndex *index = __atomic_load_n(&mod_indexes[mod], __ATOMIC_ACQUIRE);
        char narrow[1024 * 3];
        int n = WideCharToMultiByte(CP_UTF8, 0, relative, -1, narrow, sizeof(narrow), NULL, NULL);
        if (n > 1 && !loose_media_may_exist(index, narrow, (size_t)n - 1)) return -1;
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
    ready = io_known && hook_import(FF_IMPORT_ATTRIBUTES_A, (void *)attributes_a, (void **)&original_attributes) &&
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

static int mount_folder(void *filesystem, const char *folder, unsigned priority) {
    void *storage = ((Allocate)(fh2ff_game + FF_ALLOCATE))(0x50);
    if (!storage) return 0;
    GameString source = borrowed(folder), destination = borrowed("game:\\media\\");
    void *volume = ((ConstructFolder)(fh2ff_game + FF_FOLDER_VOLUME))(storage, &source, 1);
    if (!volume) return 0;
    *(void ***)volume = folder_vtable + 1;
    void **methods = *(void ***)volume;
    ((Reference)methods[0x10 / 8])(volume);
    /* The file system keeps its own reference. Zero flags: no hash-manifest filtering, so new files are found. */
    int mounted = ((MountVolume)(*(void ***)filesystem)[0x1e8 / 8])(filesystem, &destination, &volume, priority, 0, 0,
                                                                    NULL);
    ((Reference)methods[0x18 / 8])(volume);
    return mounted;
}

static void mount_all(void *filesystem) {
    int changed = 0;
    if (overrides_enabled) {
        int over = mount_folder(filesystem, "game:\\mediaoverride\\", PRIORITY_OVERRIDE);
        int pc = mount_folder(filesystem, "game:\\mediapc\\", PRIORITY_PC);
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
            if (mount_folder(filesystem, source, PRIORITY_FIRST_MOD + 2 * i)) {
                ++mounted;
                changed = 1;
            } else
                fh2ff_log_int("MEDIA: a mod's media folder couldn't be mounted; its place in loadorder.txt: ", i + 1);
        }
        if (mounted) fh2ff_log_int("MEDIA: mods' media folders mounted (later loadorder.txt entries win): ", mounted);
    }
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
    folder_vtable[1 + 0xe8 / 8] = (void *)folder_exists;
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        if (!fh2ff_hook_pointer(FF_FILESYSTEM_VTABLE + slots[i].offset, fh2ff_media_thunks[i], &fh2ff_media_original[i])) {
            /* the ones before it go on to the game's methods; nothing is mounted */
            __atomic_store_n(&fh2ff_media_done, 1, __ATOMIC_RELEASE);
            fh2ff_log("MEDIA: the file system's methods couldn't be hooked; nothing is mounted.\r\n");
            return 0;
        }
    }
    fh2ff_log("MEDIA: mounted at the game's first file lookup: mediaoverride > mediapc > mods (last first) > the "
              "game's.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_media = {"Media", start};
