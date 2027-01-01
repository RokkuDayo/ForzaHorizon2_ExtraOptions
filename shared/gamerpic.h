#pragma once
#include "shared/support.h"

/* The title's activation thunk resolves Xbox classes in the translation
   layer. Only the destination IBuffer comes from the host Windows runtime. */
typedef HRESULT (*PictureFactory)(const wchar_t *, const GUID *, void **);
typedef HRESULT (*PictureGet)(void *, void **);
#define PIC_METHOD(p, i, type) ((type)(*(void ***)(p))[i])
static void picture_release(void *p) {
    if (p) PIC_METHOD(p, 2, ULONG (*)(void *))(p);
}
static HANDLE picture_file(const unsigned char *data, unsigned length, wchar_t *path) {
    wchar_t folder[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, folder);
    if (!n || n > MAX_PATH - 15 || !GetTempFileNameW(folder, L"eop", 0, path)) return NULL;
    HANDLE file =
        CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                    TRUNCATE_EXISTING, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DeleteFileW(path);
        return NULL;
    }
    DWORD written = 0;
    if (!WriteFile(file, data, length, &written, NULL) || written != length) {
        CloseHandle(file);
        return NULL;
    }
    return file;
}
static HANDLE system_gamerpic(PictureFactory activate, wchar_t *path) {
    static const GUID users_iid = {0xb4f23a93, 0x7fc6, 0x4a50, {0xb1, 0x53, 0x95, 0, 0x16, 0x38, 0x9e, 0x50}};
    static const GUID factory_iid = {
        0x71af914d, 0xc10f, 0x484b, {0xbc, 0x50, 0x14, 0xbc, 0x62, 0x3b, 0x3a, 0x27}};
    static const GUID bytes_iid = {0x905a0fef, 0xbc53, 0x11df, {0x8c, 0x49, 0, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
    static const wchar_t cls[] = L"Windows.Storage.Streams.Buffer";
    HMODULE lib = LoadLibraryExW(L"combase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return NULL;
    HRESULT(WINAPI * create)(const wchar_t *, UINT32, void **) =
        (void *)GetProcAddress(lib, "WindowsCreateString");
    HRESULT(WINAPI * destroy)(void *) = (void *)GetProcAddress(lib, "WindowsDeleteString");
    HRESULT(WINAPI * factory)(void *, const GUID *, void **) =
        (void *)GetProcAddress(lib, "RoGetActivationFactory");
    void *hs = NULL, *bf = NULL, *buf = NULL, *access = NULL, *statics = NULL, *list = NULL, *user = NULL,
         *profile = NULL, *op = NULL;
    HANDLE file = NULL;
    unsigned length = 0, capacity = 2 * 1024 * 1024;
    unsigned char *data = NULL;
    typedef HRESULT (*GetAt)(void *, unsigned, void **);
    typedef HRESULT (*GetPicture)(void *, unsigned, void *, void **);
    /* Azimuth completes GetGamerPicAsync into the supplied buffer before
       returning. Never wait on the game thread or consume an empty result. */
    if (create && destroy && factory && SUCCEEDED(create(cls, ARRAY_COUNT(cls) - 1, &hs)) &&
        SUCCEEDED(factory(hs, &factory_iid, &bf)) && bf &&
        SUCCEEDED(PIC_METHOD(bf, 6, GetAt)(bf, capacity, &buf)) && buf &&
        SUCCEEDED(PIC_METHOD(buf, 0, HRESULT (*)(void *, const GUID *, void **))(buf, &bytes_iid, &access)) &&
        access && SUCCEEDED(activate(L"Windows.Xbox.System.User", &users_iid, &statics)) && statics &&
        SUCCEEDED(PIC_METHOD(statics, 9, PictureGet)(statics, &list)) && list &&
        SUCCEEDED(PIC_METHOD(list, 6, GetAt)(list, 0, &user)) && user &&
        SUCCEEDED(PIC_METHOD(user, 9, PictureGet)(user, &profile)) && profile &&
        SUCCEEDED(PIC_METHOD(profile, 14, GetPicture)(profile, 2, buf, &op)) && op &&
        SUCCEEDED(PIC_METHOD(buf, 7, HRESULT (*)(void *, unsigned *))(buf, &length)) && length >= 8 &&
        length <= capacity &&
        SUCCEEDED(PIC_METHOD(access, 3, HRESULT (*)(void *, unsigned char **))(access, &data)) && data &&
        memory_equal(data, "\x89PNG\r\n\x1a\n", 8))
        file = picture_file(data, length, path);
    picture_release(op);
    picture_release(profile);
    picture_release(user);
    picture_release(list);
    picture_release(statics);
    picture_release(access);
    picture_release(buf);
    picture_release(bf);
    if (hs) destroy(hs);
    FreeLibrary(lib);
    return file;
}
#undef PIC_METHOD
