/* Forzavista's hooks, put in while the game runs (the plugin starts after the game's first UI page): every other thread
   is held while code changes, and the change waits while one of them is inside the bytes it replaces.

   An instruction hook makes the site a jump to a stub within rel32 reach of the image:
       push rax; mov rax, <site record>; call [rip+slot] (fv_hook_common: registers saved, fv_hook_dispatch, restored);
       pop rax; <the replaced instructions, a RIP-relative displacement fixed>; jmp <site + length>
   A call hook points the site's rel32 at a stub that jumps to the detour; a pointer hook swaps the pointer. */
#include "plugin.h"
#include <tlhelp32.h>

extern void fv_hook_common(void);
void fv_hook_dispatch(FvContext *context) __attribute__((used));

__asm__(".intel_syntax noprefix\n"
        ".text\n"
        ".globl fv_hook_common\n"
        "fv_hook_common:\n"
        "    push rbp\n"
        "    mov rbp, rsp\n"
        "    pushfq\n"
        "    sub rsp, 0x1b0\n"
        "    and rsp, -16\n"
        "    mov [rsp+136], rax\n"
        "    mov rax, [rbp+16]\n"
        "    mov [rsp+0], rax\n"
        "    mov [rsp+8], rcx\n"
        "    mov [rsp+16], rdx\n"
        "    mov [rsp+24], rbx\n"
        "    lea rax, [rbp+24]\n"
        "    mov [rsp+32], rax\n"
        "    mov rax, [rbp]\n"
        "    mov [rsp+40], rax\n"
        "    mov [rsp+48], rsi\n"
        "    mov [rsp+56], rdi\n"
        "    mov [rsp+64], r8\n"
        "    mov [rsp+72], r9\n"
        "    mov [rsp+80], r10\n"
        "    mov [rsp+88], r11\n"
        "    mov [rsp+96], r12\n"
        "    mov [rsp+104], r13\n"
        "    mov [rsp+112], r14\n"
        "    mov [rsp+120], r15\n"
        "    mov rax, [rbp-8]\n"
        "    mov [rsp+128], rax\n"
        "    movdqu [rsp+144], xmm0\n"
        "    movdqu [rsp+160], xmm1\n"
        "    movdqu [rsp+176], xmm2\n"
        "    movdqu [rsp+192], xmm3\n"
        "    movdqu [rsp+208], xmm4\n"
        "    movdqu [rsp+224], xmm5\n"
        "    movdqu [rsp+240], xmm6\n"
        "    movdqu [rsp+256], xmm7\n"
        "    movdqu [rsp+272], xmm8\n"
        "    movdqu [rsp+288], xmm9\n"
        "    movdqu [rsp+304], xmm10\n"
        "    movdqu [rsp+320], xmm11\n"
        "    movdqu [rsp+336], xmm12\n"
        "    movdqu [rsp+352], xmm13\n"
        "    movdqu [rsp+368], xmm14\n"
        "    movdqu [rsp+384], xmm15\n"
        "    mov rcx, rsp\n"
        "    sub rsp, 32\n"
        "    call fv_hook_dispatch\n"
        "    add rsp, 32\n"
        "    movdqu xmm0, [rsp+144]\n"
        "    movdqu xmm1, [rsp+160]\n"
        "    movdqu xmm2, [rsp+176]\n"
        "    movdqu xmm3, [rsp+192]\n"
        "    movdqu xmm4, [rsp+208]\n"
        "    movdqu xmm5, [rsp+224]\n"
        "    movdqu xmm6, [rsp+240]\n"
        "    movdqu xmm7, [rsp+256]\n"
        "    movdqu xmm8, [rsp+272]\n"
        "    movdqu xmm9, [rsp+288]\n"
        "    movdqu xmm10, [rsp+304]\n"
        "    movdqu xmm11, [rsp+320]\n"
        "    movdqu xmm12, [rsp+336]\n"
        "    movdqu xmm13, [rsp+352]\n"
        "    movdqu xmm14, [rsp+368]\n"
        "    movdqu xmm15, [rsp+384]\n"
        "    mov rax, [rsp+40]\n"
        "    mov [rbp], rax\n"
        "    mov rax, [rsp+0]\n"
        "    mov [rbp+16], rax\n"
        "    mov rax, [rsp+128]\n"
        "    mov [rbp-8], rax\n"
        "    mov rcx, [rsp+8]\n"
        "    mov rdx, [rsp+16]\n"
        "    mov rbx, [rsp+24]\n"
        "    mov rsi, [rsp+48]\n"
        "    mov rdi, [rsp+56]\n"
        "    mov r8, [rsp+64]\n"
        "    mov r9, [rsp+72]\n"
        "    mov r10, [rsp+80]\n"
        "    mov r11, [rsp+88]\n"
        "    mov r12, [rsp+96]\n"
        "    mov r13, [rsp+104]\n"
        "    mov r14, [rsp+112]\n"
        "    mov r15, [rsp+120]\n"
        "    lea rsp, [rbp-8]\n"
        "    popfq\n"
        "    pop rbp\n"
        "    ret\n"
        ".att_syntax prefix\n");

enum { MAX_SITES = 8, STUB_SIZE = 64, CALL_STUB_SIZE = 16, POOL_SIZE = 0x10000 };
typedef struct {
    unsigned rva;
    FvInstructionFn fn;
} Site;
static Site sites[MAX_SITES];
static unsigned site_count;
static unsigned char *pool;
static unsigned pool_used;

void fv_hook_dispatch(FvContext *context) {
    Site *site = (Site *)(uintptr_t)context->reserved;
    site->fn(context);
}

int fv_code_is(unsigned rva, const void *bytes, unsigned size) {
    unsigned char actual[64];
    return size <= sizeof actual && memory_read(fv_game + rva, actual, size) && memory_equal(actual, bytes, size);
}

/* executable memory a rel32 reaches from the image */
static unsigned char *stub_allocate(unsigned size) {
    if (!pool || pool_used + size > POOL_SIZE) {
        uintptr_t base = (uintptr_t)fv_game, low = base > 0x70000000u ? base - 0x70000000u : 0x10000u;
        pool = NULL;
        for (uintptr_t at = (low + 0xffffu) & ~(uintptr_t)0xffffu; at < base + 0x70000000u; at += 0x10000u) {
            if (at > base - 0x1000000u && at < base + FV_IMAGE_SIZE + 0x1000000u) continue;
            pool = VirtualAlloc((void *)at, POOL_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (pool) break;
        }
        if (!pool) return NULL;
        pool_used = 0;
    }
    unsigned char *stub = pool + pool_used;
    pool_used += (size + 15u) & ~15u;
    return stub;
}

static int rel32(const unsigned char *from, const unsigned char *to, int *distance) {
    intptr_t d = (intptr_t)to - (intptr_t)from;
    if (d > 0x7fffffff || d < -0x7fffffffLL - 1) return 0;
    *distance = (int)d;
    return 1;
}

/* The other threads held, none inside [from, to); their count, or -1. */
static HANDLE held[4096];
static int hold_others(uintptr_t from, uintptr_t to) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return -1;
    DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    int count = 0, busy = 0;
    THREADENTRY32 entry;
    entry.dwSize = sizeof entry;
    for (BOOL more = Thread32First(snapshot, &entry); more && count < (int)ARRAY_COUNT(held); more = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != pid || entry.th32ThreadID == self) continue;
        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, entry.th32ThreadID);
        if (!thread) continue;
        if (SuspendThread(thread) == (DWORD)-1) {
            CloseHandle(thread);
            continue;
        }
        CONTEXT c;
        ZeroMemory(&c, sizeof c);
        c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(thread, &c) && c.Rip >= from && c.Rip < to) busy = 1;
        held[count++] = thread;
    }
    CloseHandle(snapshot);
    if (busy) {
        while (count--) ResumeThread(held[count]), CloseHandle(held[count]);
        return -1;
    }
    return count;
}

/* `size` bytes over the game's code, the other threads held */
static int write_code(unsigned char *target, const void *bytes, unsigned size) {
    DWORD protection, unused;
    if (!VirtualProtect(target, size, PAGE_EXECUTE_READWRITE, &protection)) return 0;
    int count = -1, written = 0;
    for (int tries = 0; tries < 50 && count < 0; ++tries)
        if ((count = hold_others((uintptr_t)target, (uintptr_t)target + size)) < 0) Sleep(1);
    if (count >= 0) {
        memory_copy(target, bytes, size);
        FlushInstructionCache(GetCurrentProcess(), target, size);
        while (count-- > 0) ResumeThread(held[count]), CloseHandle(held[count]);
        written = 1;
    }
    VirtualProtect(target, size, protection, &unused);
    return written;
}

int fv_hook_instruction(unsigned rva, const void *expect, unsigned length, int rip_disp, FvInstructionFn fn) {
    unsigned char actual[16];
    if (length < 5 || length > 16 || site_count == MAX_SITES || !fv_code_is(rva, expect, length)) return 0;
    unsigned char *at = fv_game + rva, *stub = stub_allocate(STUB_SIZE);
    if (!stub || !memory_read(at, actual, length)) return 0;
    Site *site = &sites[site_count];
    site->rva = rva, site->fn = fn;
    unsigned char *p = stub;
    *p++ = 0x50;              /* push rax */
    *p++ = 0x48, *p++ = 0xb8; /* mov rax, imm64 */
    uint64_t record = (uint64_t)(uintptr_t)site;
    memory_copy(p, &record, 8), p += 8;
    unsigned char *call = p;
    *p++ = 0xff, *p++ = 0x15, p += 4; /* call [rip+slot] */
    *p++ = 0x58;                      /* pop rax */
    unsigned char *moved = p;
    memory_copy(p, actual, length);
    if (rip_disp >= 0) {
        if ((unsigned)rip_disp + 4 > length) return 0;
        int d;
        memory_copy(&d, moved + rip_disp, 4);
        int64_t fixed = (int64_t)d + ((intptr_t)(at + length) - (intptr_t)(moved + length));
        if (fixed > 0x7fffffff || fixed < -0x7fffffffLL - 1) return 0;
        d = (int)fixed;
        memory_copy(moved + rip_disp, &d, 4);
    }
    p += length;
    int back;
    *p = 0xe9;
    if (!rel32(p + 5, at + length, &back)) return 0;
    memory_copy(p + 1, &back, 4), p += 5;
    uint64_t common = (uint64_t)(uintptr_t)fv_hook_common;
    unsigned char *slot = (unsigned char *)(((uintptr_t)p + 7) & ~(uintptr_t)7);
    memory_copy(slot, &common, 8);
    int slot_distance = (int)(slot - (call + 6));
    memory_copy(call + 2, &slot_distance, 4);
    FlushInstructionCache(GetCurrentProcess(), stub, STUB_SIZE);
    unsigned char jump[16];
    int to_stub;
    if (!rel32(at + 5, stub, &to_stub)) return 0;
    for (unsigned i = 0; i < length; ++i) jump[i] = 0x90;
    jump[0] = 0xe9;
    memory_copy(jump + 1, &to_stub, 4);
    if (!write_code(at, jump, length)) return 0;
    ++site_count;
    return 1;
}

int fv_hook_call(unsigned rva, void *detour, void **original) {
    unsigned char *at = fv_game + rva, code[5];
    int old_distance, new_distance;
    if (!memory_read(at, code, 5) || code[0] != 0xe8) return 0;
    memory_copy(&old_distance, code + 1, 4);
    unsigned char *stub = stub_allocate(CALL_STUB_SIZE);
    if (!stub) return 0;
    uint64_t target = (uint64_t)(uintptr_t)detour;
    stub[0] = 0xff, stub[1] = 0x25; /* jmp [rip+0] */
    stub[2] = stub[3] = stub[4] = stub[5] = 0;
    memory_copy(stub + 6, &target, 8);
    FlushInstructionCache(GetCurrentProcess(), stub, CALL_STUB_SIZE);
    if (!rel32(at + 5, stub, &new_distance)) return 0;
    if (original) *original = at + 5 + old_distance;
    code[0] = 0xe8;
    memory_copy(code + 1, &new_distance, 4);
    return write_code(at, code, 5);
}

int fv_hook_pointer(unsigned slot_rva, void *detour, void **original) {
    void *volatile *slot = (void *volatile *)(fv_game + slot_rva);
    void *old;
    DWORD protection, unused;
    if (((uintptr_t)slot & 7) || !memory_read((const void *)slot, &old, sizeof old) ||
        !VirtualProtect((void *)slot, sizeof(void *), PAGE_READWRITE, &protection))
        return 0;
    if (original) *original = old;
    InterlockedExchangePointer((void *volatile *)slot, detour);
    VirtualProtect((void *)slot, sizeof(void *), protection, &unused);
    return 1;
}
