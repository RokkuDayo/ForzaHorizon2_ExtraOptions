#include "fh2ff/internal.h"

/* Hooks in the game's code and data. Everything here runs once, at the start, before the game's threads do,
   so the writes need no care about code being executed while it's changed.

   An instruction hook turns the instructions at the site into a 5-byte jump to a stub that is allocated
   within reach of the image (a rel32 jump):

       push rax
       mov rax, <the site's record>
       call [rip+slot]          ; fh2ff_hook_common: saves the registers, calls fh2ff_hook_dispatch, loads
   them back pop rax <the replaced instructions, with a RIP-relative displacement fixed> jmp <the site + its
   length> slot: dq fh2ff_hook_common */

extern void fh2ff_hook_common(void);

__asm__(".intel_syntax noprefix\n"
        ".text\n"
        ".globl fh2ff_hook_common\n"
        "fh2ff_hook_common:\n"
        "    push rbp\n"
        "    mov rbp, rsp\n"
        "    pushfq\n"
        "    sub rsp, 0x1b0\n"
        "    and rsp, -16\n"
        "    mov [rsp+136], rax\n" /* reserved: the site's record */
        "    mov rax, [rbp+16]\n"  /* the code's rax, pushed by the stub */
        "    mov [rsp+0], rax\n"
        "    mov [rsp+8], rcx\n"
        "    mov [rsp+16], rdx\n"
        "    mov [rsp+24], rbx\n"
        "    lea rax, [rbp+24]\n" /* the code's rsp: above the stub's push and the call's return address */
        "    mov [rsp+32], rax\n"
        "    mov rax, [rbp]\n" /* the code's rbp */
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
        "    mov rax, [rbp-8]\n" /* rflags */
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
        "    call fh2ff_hook_dispatch\n"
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
        "    mov rax, [rsp+40]\n" /* rbp, popped below */
        "    mov [rbp], rax\n"
        "    mov rax, [rsp+0]\n" /* rax, popped by the stub */
        "    mov [rbp+16], rax\n"
        "    mov rax, [rsp+128]\n" /* rflags, popped below */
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

enum { MAX_SITES = 24, MAX_CALLBACKS = 4, STUB_SIZE = 64, CALL_STUB_SIZE = 16, POOL_SIZE = 0x10000 };

typedef struct {
    unsigned rva, length;
    int rip_disp;
    unsigned char expected[16], installed[16];
    Fh2ffInstructionFn fns[MAX_CALLBACKS];
    unsigned count;
} Site;

static Site sites[MAX_SITES];
static unsigned site_count;
static unsigned char *pool;
static unsigned pool_used;

void fh2ff_hook_dispatch(Fh2ffContext *context) __attribute__((used));
void fh2ff_hook_dispatch(Fh2ffContext *context) {
    Site *site = (Site *)(uintptr_t)context->reserved;
    for (unsigned i = 0; i < site->count; ++i)
        site->fns[i](context);
}

/* Executable memory a rel32 reaches from the image. */
static unsigned char *stub_allocate(unsigned size) {
    if (!pool || pool_used + size > POOL_SIZE) {
        uintptr_t base = (uintptr_t)fh2ff_game, low = base > 0x70000000u ? base - 0x70000000u : 0x10000u;
        pool = NULL;
        for (uintptr_t at = (low + 0xffffu) & ~(uintptr_t)0xffffu; at < base + 0x70000000u; at += 0x10000u) {
            if (at > base - 0x1000000u && at < base + FH2FF_IMAGE_SIZE + 0x1000000u) continue;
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

/* Write `size` bytes over game memory. */
static int write_game(unsigned char *target, const void *bytes, unsigned size) {
    DWORD protection, unused;
    if (!VirtualProtect(target, size, PAGE_EXECUTE_READWRITE, &protection)) return 0;
    memory_copy(target, bytes, size);
    FlushInstructionCache(GetCurrentProcess(), target, size);
    VirtualProtect(target, size, protection, &unused);
    return 1;
}

static int rel32_reaches(const unsigned char *from, const unsigned char *to, int *distance) {
    intptr_t difference = (intptr_t)to - (intptr_t)from;
    if (difference > 0x7fffffff || difference < -0x7fffffffLL - 1) return 0;
    *distance = (int)difference;
    return 1;
}

int fh2ff_hook_instruction(unsigned rva, const void *expect, unsigned length, int rip_disp,
                           Fh2ffInstructionFn fn) {
    unsigned char actual[16];
    if (!expect || !fn || length < 5 || length > 16 || rva > FH2FF_IMAGE_SIZE - length) return 0;
    /* Shared callbacks must agree on the relocated instruction. */
    for (unsigned i = 0; i < site_count; ++i) {
        if (sites[i].rva != rva) continue;
        if (sites[i].count == MAX_CALLBACKS || sites[i].length != length || sites[i].rip_disp != rip_disp ||
            !memory_equal(sites[i].expected, expect, length) ||
            !fh2ff_code_is(rva, sites[i].installed, length))
            return 0;
        sites[i].fns[sites[i].count++] = fn;
        return 1;
    }
    if (!fh2ff_code_is(rva, expect, length)) return 0;
    if (site_count == MAX_SITES) return 0;
    unsigned char *at = fh2ff_game + rva, *stub = stub_allocate(STUB_SIZE);
    if (!stub) return 0;
    if (!memory_read(at, actual, length)) return 0;
    Site *site = &sites[site_count];
    site->rva = rva;
    site->fns[0] = fn;
    site->count = 1;
    unsigned char *p = stub;
    *p++ = 0x50; /* push rax */
    *p++ = 0x48;
    *p++ = 0xb8; /* mov rax, imm64 */
    uint64_t record = (uint64_t)(uintptr_t)site;
    memory_copy(p, &record, 8);
    p += 8;
    unsigned char *call = p;
    *p++ = 0xff;
    *p++ = 0x15;
    p += 4;      /* call [rip+slot]: filled below */
    *p++ = 0x58; /* pop rax */
    unsigned char *moved = p;
    memory_copy(p, actual, length);
    if (rip_disp >= 0) {
        if ((unsigned)rip_disp + 4 > length) return 0;
        int displacement;
        memory_copy(&displacement, moved + rip_disp, 4);
        int64_t fixed = (int64_t)displacement + ((intptr_t)(at + length) - (intptr_t)(moved + length));
        if (fixed > 0x7fffffff || fixed < -0x7fffffffLL - 1) return 0;
        displacement = (int)fixed;
        memory_copy(moved + rip_disp, &displacement, 4);
    }
    p += length;
    int back;
    *p = 0xe9;
    if (!rel32_reaches(p + 5, at + length, &back)) return 0;
    memory_copy(p + 1, &back, 4);
    p += 5;
    uint64_t common = (uint64_t)(uintptr_t)fh2ff_hook_common;
    unsigned char *slot = (unsigned char *)(((uintptr_t)p + 7) & ~(uintptr_t)7);
    memory_copy(slot, &common, 8);
    int slot_distance = (int)(slot - (call + 6));
    memory_copy(call + 2, &slot_distance, 4);
    unsigned char jump[16];
    int to_stub;
    if (!rel32_reaches(at + 5, stub, &to_stub)) return 0;
    for (unsigned i = 0; i < length; ++i)
        jump[i] = 0x90;
    jump[0] = 0xe9;
    memory_copy(jump + 1, &to_stub, 4);
    site->length = length;
    site->rip_disp = rip_disp;
    memory_copy(site->expected, actual, length);
    memory_copy(site->installed, jump, length);
    FlushInstructionCache(GetCurrentProcess(), stub, STUB_SIZE);
    if (!write_game(at, jump, length)) return 0;
    ++site_count;
    return 1;
}

int fh2ff_hook_call(unsigned rva, void *detour, void **original) {
    unsigned char *at = fh2ff_game + rva, code[5];
    int old_distance, new_distance;
    if (!memory_read(at, code, 5) || code[0] != 0xe8) return 0;
    memory_copy(&old_distance, code + 1, 4);
    unsigned char *stub = stub_allocate(CALL_STUB_SIZE);
    if (!stub) return 0;
    uint64_t target = (uint64_t)(uintptr_t)detour;
    stub[0] = 0xff;
    stub[1] = 0x25; /* jmp [rip+0] */
    memory_copy(stub + 2, (int[]){0}, 4);
    memory_copy(stub + 6, &target, 8);
    if (!rel32_reaches(at + 5, stub, &new_distance)) return 0;
    code[0] = 0xe8;
    memory_copy(code + 1, &new_distance, 4);
    FlushInstructionCache(GetCurrentProcess(), stub, CALL_STUB_SIZE);
    if (original) *original = at + 5 + old_distance;
    return write_game(at, code, 5);
}

int fh2ff_hook_pointer(unsigned slot_rva, void *detour, void **original) {
    void **slot = (void **)(fh2ff_game + slot_rva);
    void *old;
    if (!memory_read(slot, &old, sizeof(old))) return 0;
    if (original) *original = old;
    return write_game((unsigned char *)slot, &detour, sizeof(detour));
}

int fh2ff_patch_bytes(unsigned rva, const void *expect, const void *bytes, unsigned size) {
    return fh2ff_code_is(rva, expect, size) && write_game(fh2ff_game + rva, bytes, size);
}

int fh2ff_write_bytes(unsigned rva, const void *bytes, unsigned size) {
    return write_game(fh2ff_game + rva, bytes, size);
}
