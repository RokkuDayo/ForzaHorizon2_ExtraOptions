// FM6 method 21 stores LZX blocks with big-endian frame lengths. Supply a
// one-file cabinet to Windows FDI. No archive paths or files reach the OS.
#include <fdi.h>
typedef struct {
    unsigned char *data;
    unsigned size, pos;
} CabStream;
static SRWLOCK cab_lock = SRWLOCK_INIT;
static CabStream cab;
static void *cab_alloc(ULONG size) {
    return allocate_xml(size);
}
static INT_PTR cab_open(char *name, int flags, int mode) {
    (void)name;
    (void)flags;
    (void)mode;
    cab.pos = 0;
    return (INT_PTR)&cab;
}
static int cab_close(INT_PTR handle) {
    (void)handle;
    return 0;
}
static LONG cab_seek(INT_PTR handle, LONG delta, int mode) {
    CabStream *s = (CabStream *)handle;
    int64_t pos = (int64_t)delta + (mode == 2 ? s->size : mode == 1 ? s->pos : 0);
    if (pos < 0 || pos > s->size) return -1;
    return s->pos = (unsigned)pos;
}
static UINT cab_read(INT_PTR handle, void *p, UINT n) {
    CabStream *s = (CabStream *)handle;
    if (n > s->size - s->pos) n = s->size - s->pos;
    memory_copy(p, s->data + s->pos, n);
    s->pos += n;
    return n;
}
static UINT cab_write(INT_PTR handle, void *p, UINT n) {
    CabStream *s = (CabStream *)handle;
    if (n > s->size - s->pos) return (UINT)-1;
    memory_copy(s->data + s->pos, p, n);
    s->pos += n;
    return n;
}
static INT_PTR cab_notify(FDINOTIFICATIONTYPE event, PFDINOTIFICATION note) {
    if (event == fdintCOPY_FILE) return (INT_PTR)note->pv;
    if (event == fdintNEXT_CABINET) return -1;
    return event == fdintCLOSE_FILE_INFO;
}
static int zip_lzx(const unsigned char *src, unsigned packed, unsigned char *dst, unsigned size) {
    unsigned frames = (size + 32767) / 32768;
    unsigned capacity = 68 + packed + frames * 8;
    unsigned char *data = allocate_xml(capacity);
    if (!data) return 0;
    unsigned pos = 68, offset = 0;
    int ok = 0;
    memory_copy(data, "MSCF", 4);
    data[16] = 44;
    data[24] = 3;
    data[25] = 1;
    data[26] = 1;
    data[28] = 1;
    data[36] = 68;
    memory_copy(data + 40, &frames, 2);
    data[42] = 3;
    data[43] = 17;
    memory_copy(data + 44, &size, 4);
    data[60] = 'a';
    for (unsigned i = 0; i < frames; i++) {
        unsigned raw = size - i * 32768;
        if (raw > 32768) raw = 32768;
        if (offset >= packed) goto done;
        if (src[offset] == 255) {
            if (packed - offset < 5 || (unsigned)(src[offset + 1] * 256 + src[offset + 2]) != raw) goto done;
            offset += 3;
        }
        if (packed - offset < 2) goto done;
        unsigned n = src[offset] * 256 + src[offset + 1];
        offset += 2;
        if (!n || n > packed - offset) goto done;
        memory_copy(data + pos + 4, &n, 2);
        memory_copy(data + pos + 6, &raw, 2);
        memory_copy(data + pos + 8, src + offset, n);
        offset += n;
        pos += 8 + n;
    }
    memory_copy(data + 8, &pos, 4);
    AcquireSRWLockExclusive(&cab_lock);
    cab = (CabStream){data, pos, 0};
    CabStream output = {dst, size, 0};
    HMODULE lib = LoadLibraryExW(L"cabinet.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (lib) {
        __typeof__(&FDICreate) create = (void *)GetProcAddress(lib, "FDICreate");
        __typeof__(&FDICopy) copy = (void *)GetProcAddress(lib, "FDICopy");
        __typeof__(&FDIDestroy) destroy = (void *)GetProcAddress(lib, "FDIDestroy");
        ERF error = {0};
        HFDI h = create && copy && destroy ? create(cab_alloc, discard, cab_open, cab_read, cab_write,
                                                    cab_close, cab_seek, -1, &error)
                                           : NULL;
        if (h) {
            ok = copy(h, "a.cab", "", 0, cab_notify, NULL, &output) && output.pos == size;
            destroy(h);
        }
        FreeLibrary(lib);
    }
    cab = (CabStream){0};
    ReleaseSRWLockExclusive(&cab_lock);
done:
    discard(data);
    return ok;
}
