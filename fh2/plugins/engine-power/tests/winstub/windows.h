/* Minimal stand-in for <windows.h>: only what fh2_plugin.h and EO_EnginePower.c
 * use. It lets the plugin be compiled and tested without the Windows SDK (the
 * Linux host test, or a bare clang cross build). Builds meant for release should
 * use the real headers that ship with Zig or mingw-w64. */
#ifndef EP_WINSTUB_WINDOWS_H
#define EP_WINSTUB_WINDOWS_H
#include <stddef.h>
#include <stdint.h>

typedef int BOOL;
typedef unsigned int UINT;
typedef uint32_t DWORD;
typedef uint64_t ULONGLONG;
typedef void *LPVOID;
typedef void *HANDLE;
typedef void *HMODULE;
typedef HMODULE HINSTANCE;

#define TRUE 1
#define FALSE 0
#define WINAPI

#ifdef _WIN32
#define EP_STUB_IMPORT __declspec(dllimport)
#else
#define EP_STUB_IMPORT
#define __declspec(x)
#endif

EP_STUB_IMPORT UINT GetPrivateProfileIntW(const wchar_t *section, const wchar_t *key, int fallback,
                                          const wchar_t *file);
EP_STUB_IMPORT ULONGLONG GetTickCount64(void);
#endif
