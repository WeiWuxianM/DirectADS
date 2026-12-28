// DirectADS: a ViceHook plugin for GTA VI story mode. In first person, aiming goes straight to the sights and C goes to
// the other aim. The weapon moves straight to the sights, without the pose that raises it first, and the zoom is smoothed.
//
// Every frame you aim, the game picks a view: 2 = plain aim, 3 = iron sights, 4 = scope. In first person and on foot the
// added code picks it instead. A second piece smooths the zoom where the finished camera is handed over, after the port's
// own field-of-view option, which hooks the call to that function. If a piece does not fit, the others still work.
//
// The weapon is moved by a state machine. When you aim, the game picks the move "idle to aim", and only then "aim to
// sights", because the view is not known yet when it picks. That first move is the raise. Every gun also has a move of its
// own from "idle" straight to "sights". The third piece sits where the game asks which move comes next, and gives it that
// one, for the player's own weapon in first person. Some guns have that move but give it no time, so it would be over at
// once: then it takes as long as the same gun's raise. Nothing in the game's data is changed.
// All of it changes 26 bytes of the running game's memory, and no game file or save.
#include <windows.h>
#include <psapi.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#define VERSION "2.5.1"

namespace {

constexpr uint64_t PLAYER_PED_ID = 0x6471F11FF69D8A77ull;
constexpr uint64_t IS_PED_AIMING_WEAPON = 0xFD2A24DE2B008690ull;
constexpr uint64_t IS_PED_IN_ANY_VEHICLE = 0xE2DA35F466854298ull;
constexpr uint64_t GET_CURRENT_PED_WEAPON = 0x465FE2ABC5781BB4ull;

// Offsets in the game image, build 1.0.2.1. All of the bytes below must match, or the plugin does nothing.
constexpr uint32_t PICK_VIEW = 0x89F8A0, NO_ACTION = 0x89FA75, CONTINUE = 0x89FA7E, TAG_LOOKUP = 0x89FBE5, TAG_TEST = 0x89FBFD,
                   TAGGED = 0x89FC02, UNTAGGED = 0x89FC26, EXIT = 0x89F90D, FIRST_PERSON = 0x527F5C0,
                   PUBLISH = 0xF51CB0, PUBLISH_REST = 0xF51CB9,
                   PICK_MOVE = 0x52D9BB0, PICK_WAITING = 0x52D9FF0, PICK_IDLE = 0x52D9B86, MOVES_FROM = 0x2C326DD,
                   GET_TIME = 0x4EA0E0, FIND_TIME = 0x4EAF00, FIND_RECORD = 0x4EA210, READ_TIME = 0x4E8A27;
constexpr uint32_t IDLE = 0x981F195B;
constexpr uint32_t FP_PED = 0xA02DFD0, FP_FLAG = 0x98C15AC;
constexpr uint32_t PLAYER = 0xAB56E38, WEAPONS = 0xABBE940, CAMERA = 0xA02CF40, PART_COUNT = 0xABBEECC, PART_INDEX = 0xABBEED8, PART_TABLE = 0xABBEEE8,
                   ZOOM = 0xA02CF90;
const uint8_t PICK_VIEW_BYTES[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x48};
const uint8_t LOOKUP_BYTES[] = {0x48, 0x8B, 0x03, 0x8B, 0x4B, 0x0C, 0x8B, 0x44, 0xC8, 0x04, 0x85, 0xC0, 0x78, 0x33, 0x89, 0xC1,
                                0xC1, 0xE9, 0x05, 0x41, 0x8B, 0x4C, 0x8D, 0x18};
const uint8_t TEST_BYTES[] = {0x0F, 0xA3, 0xC1, 0x73, 0x24};  // bt ecx,eax / jae UNTAGGED
const uint8_t TAGGED_BYTES[] = {0x44, 0x89, 0xF0, 0x40, 0x08, 0xE8, 0x0F, 0x84, 0xBD, 0x00, 0x00, 0x00, 0x41, 0x0F, 0xB6, 0xC6,
                                0xB9, 0x04, 0x00, 0x00, 0x00, 0xB3, 0x01, 0x29, 0xC1, 0x89, 0x8E, 0x58, 0x0C, 0x00, 0x00};
const uint8_t FIRST_PERSON_BYTES[] = {0x48, 0x39, 0x0D, 0x09, 0xEA, 0xDA, 0x04, 0x74, 0x03, 0x31, 0xC0, 0xC3};

const uint8_t EXIT_BYTES[] = {0x48, 0x83, 0xC4, 0x48, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5C, 0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC3};
const uint8_t NO_ACTION_BYTES[] = {0x48, 0x85, 0xC0, 0x0F, 0x84, 0x8F, 0xFE, 0xFF, 0xFF, 0x8B, 0x8F, 0x9C, 0x00, 0x00, 0x00};
// mov rax,[rcx+0x28] / mov edx,[rax] / jmp ... : picks the next move of the state machine in rcx
const uint8_t PICK_MOVE_BYTES[] = {0x48, 0x8B, 0x41, 0x28, 0x8B, 0x10, 0xE9, 0x75, 0xEC, 0x20, 0xFB};
const uint8_t PICK_WAITING_BYTES[] = {0x48, 0x89, 0xD9, 0xE8, 0xB8, 0xFB, 0xFF, 0xFF, 0x48, 0x89, 0xC6};  // its first call
const uint8_t PICK_IDLE_BYTES[] = {0x48, 0x89, 0xF1, 0xE8, 0x22, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0};     // and its second
// movzx eax,word [rcx+0x38] / test / je / mov rcx,[rcx+0x30] / ... / cmp [r11+4],edx : where the list of moves is
const uint8_t MOVES_FROM_BYTES[] = {0x0F, 0xB7, 0x41, 0x38, 0x48, 0x85, 0xC0, 0x74, 0x2E, 0x48, 0x8B, 0x49, 0x30};
// mov rdx,[rcx+0x20] / mov r8,[rcx+0x60] / jmp FIND_TIME : how long does the move at +0x20 take, by its record at +0x60
const uint8_t GET_TIME_BYTES[] = {0x48, 0x8B, 0x51, 0x20, 0x4C, 0x8B, 0x41, 0x60, 0xE9, 0x13, 0x0E, 0x00, 0x00};
// The record of a move in a gun's table. rcx = the table, edx = the move.
const uint8_t FIND_RECORD_BYTES[] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x85, 0xC9, 0x74, 0x6B, 0x89, 0xD7, 0x48, 0x89, 0xC8};
const uint8_t READ_TIME_BYTES[] = {0x48, 0x85, 0xF6, 0x74, 0x05, 0xC5, 0xFA, 0x10, 0x46, 0x04};  // the seconds are at +4
const uint8_t PUBLISH_BYTES[] = {0x56, 0x57, 0x48, 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00};

// The added code. It is copied to its own page near the game's code, and never calls into this plugin, so unloading the
// plugin is safe at any time. The data sits half a page after the code. Its layout is the struct Page below.
extern "C" const uint8_t dads_begin[], dads_early[], dads_decide[], dads_publish[], dads_pick[], dads_time[], dads_end[];
asm(R"(
.intel_syntax noprefix
.text
.balign 64
.globl dads_begin, dads_early, dads_decide, dads_publish, dads_pick, dads_time, dads_end
.set IDLE, 0x981F195B
.set AIM, 0xB01E2F36
.set SIGHTS, 0x1F007C10
.set HIP, 0x685AA5CD
dads_begin:
.macro FIRST_PERSON_OR no, who=rdi
    cmp byte ptr [rip+d_on], 0
    je \no
    mov rax, [rip+d_ped]
    cmp [rax], \who
    jne \no
    mov rax, [rip+d_fp]
    cmp byte ptr [rax], 0
    je \no
.endm

# The game stops at plain aim while the C action is not registered yet, which is so on the first frame of an aim.
dads_early:
    FIRST_PERSON_OR 1f
    lock inc dword ptr [rip+d_nearly]
    jmp qword ptr [rip+d_continue]
1:  jmp qword ptr [rip+d_exit]

# rdi = ped, rsi = aim, r14b = has iron sights, bpl = has a scope. The view is 2 at this point.
dads_decide:
    bt ecx, eax
    setc dl
    FIRST_PERSON_OR 2f
    mov al, r14b
    or al, bpl
    je 1f
    lock inc dword ptr [rip+d_ndecided]
    cmp byte ptr [rip+d_plain], 0
    jne 3f
    movzx eax, r14b
    mov ecx, 4
    sub ecx, eax
    mov [rsi+0xC58], ecx
3:  jmp qword ptr [rip+d_exit]
1:  lock inc dword ptr [rip+d_nnosights]
2:  test dl, dl
    jne 4f
    jmp qword ptr [rip+d_untagged]
4:  jmp qword ptr [rip+d_tagged]

# rcx = the finished camera, zoom angle at +0x50. A critically damped spring follows it. Cuts and breaks go straight through.
dads_publish:
    cmp byte ptr [rip+d_on], 0
    je 8f
    cmp byte ptr [rip+d_smooth], 0
    je 8f
    mov rax, [rip+d_fp]
    cmp byte ptr [rax], 0
    je 8f
    rdtsc
    shl rdx, 32
    or rdx, rax
    mov r9, [rip+d_last]
    mov [rip+d_last], rdx
    vmovss xmm0, [rcx+0x50]
    test r9, r9
    je 7f
    sub rdx, r9
    js 7f
    vxorps xmm1, xmm1, xmm1
    vcvtsi2ss xmm1, xmm1, rdx
    vmulss xmm1, xmm1, [rip+d_tick]
    vmovss xmm3, [rip+d_gap]
    vucomiss xmm3, xmm1
    jb 7f
    vmovss xmm2, [rip+d_raw]
    vmulss xmm3, xmm2, [rip+d_cut]
    vucomiss xmm3, xmm0
    jb 7f
    vmulss xmm3, xmm0, [rip+d_cut]
    vucomiss xmm3, xmm2
    jb 7f
    vmovss [rip+d_raw], xmm0
    vmulss xmm4, xmm1, [rip+d_omega]
    vmulss xmm3, xmm4, [rip+d_c3]
    vaddss xmm3, xmm3, [rip+d_c2]
    vmulss xmm3, xmm3, xmm4
    vaddss xmm3, xmm3, [rip+d_one]
    vmulss xmm3, xmm3, xmm4
    vaddss xmm3, xmm3, [rip+d_one]
    vmovss xmm4, [rip+d_one]
    vdivss xmm3, xmm4, xmm3
    vmovss xmm2, [rip+d_shown]
    vsubss xmm2, xmm2, xmm0
    vmovss xmm4, [rip+d_speed]
    vmulss xmm5, xmm2, [rip+d_omega]
    vaddss xmm5, xmm5, xmm4
    vmulss xmm5, xmm5, xmm1
    vmulss xmm1, xmm5, [rip+d_omega]
    vsubss xmm4, xmm4, xmm1
    vmulss xmm4, xmm4, xmm3
    vmovss [rip+d_speed], xmm4
    vaddss xmm2, xmm2, xmm5
    vmulss xmm2, xmm2, xmm3
    vaddss xmm0, xmm0, xmm2
    vmovss [rip+d_shown], xmm0
    vmovss [rcx+0x50], xmm0
    jmp 9f
7:  vmovss [rip+d_raw], xmm0
    vmovss [rip+d_shown], xmm0
    mov dword ptr [rip+d_speed], 0
    jmp 9f
8:  mov qword ptr [rip+d_last], 0
9:  push rsi                        # the function's own first instructions, then the rest of it
    push rdi
    sub rsp, 0xF8
    jmp qword ptr [rip+d_publish]

# Which move comes next? rcx = the state machine. The game's own answer comes first. If that is "aim", coming from idle or
# from firing at the hip, look for this gun's move from the same state to "sights", and give that one instead.
# A move: from +4, to +8, its poses +0x28, their number +0x30. The machine's definition is at +8: moves +0x30, number +0x38.
dads_pick:
    sub rsp, 0x28
    mov [rsp+0x20], rcx
    call qword ptr [rip+d_pick]
    mov rcx, [rsp+0x20]
    test rax, rax
    je 9f
    cmp byte ptr [rip+d_on], 0
    je 9f
    cmp rcx, [rip+d_machine]
    jne 9f
    mov rdx, [rip+d_fp]
    cmp byte ptr [rdx], 0
    je 9f
    cmp dword ptr [rip+d_direct], 0
    je 7f
    cmp byte ptr [rip+d_plain], 0
    jne 7f
    cmp byte ptr [rip+d_blind], 0
    jne 7f
    cmp dword ptr [rax+8], AIM
    jne 7f
    mov r8d, [rax+4]
    cmp r8d, SIGHTS                 # from the sights back to "aim", before the view was picked even once in this aim?
    jne 3f
    mov edx, [rip+d_ndecided]
    add edx, [rip+d_nnosights]
    cmp edx, [rip+d_atswap]
    jne 7f
    lock inc dword ptr [rip+d_nheld]
    xor eax, eax                    # not yet: the game does not know the view. It asks again in the next frame
    jmp 9f
3:
    cmp r8d, IDLE
    je 1f
    cmp r8d, HIP
    jne 7f
1:  mov r10, [rcx+8]
    movzx edx, word ptr [r10+0x38]
    mov r10, [r10+0x30]
2:  dec edx
    js 7f
    mov r9, [r10]
    add r10, 8
    cmp [r9+4], r8d
    jne 2b
    cmp dword ptr [r9+8], SIGHTS
    jne 2b
    cmp word ptr [r9+0x30], 1
    jne 2b
    mov r11, [r9+0x28]
    mov r11, [r11]
    cmp dword ptr [r11], SIGHTS
    jne 2b
    mov [rip+d_raise], rax
    mov rax, r9
    mov [rip+d_swapped], rax
    mov edx, [rip+d_ndecided]
    add edx, [rip+d_nnosights]
    mov [rip+d_atswap], edx
    lock inc dword ptr [rip+d_nraises]
    mov r11d, 1
    jmp 8f
7:  xor r11d, r11d
8:  mov edx, 1                      # keep the last 16 for the log
    lock xadd [rip+d_nmoves], edx
    and edx, 15
    shl edx, 4
    lea r8, [rip+d_moves]
    add r8, rdx
    mov [r8], rax
    mov [r8+8], r11
9:  add rsp, 0x28
    ret

# How long does a move take? rcx = the state machine, rdx = the move, r8 = its record. If it is the move given above and it
# has no time of its own, answer with the time of the raise it stands in for.
dads_time:
    sub rsp, 0x48
    mov [rsp+0x20], rcx
    mov [rsp+0x28], rdx
    call qword ptr [rip+d_time]
    mov rcx, [rsp+0x20]
    mov rdx, [rsp+0x28]
    test rdx, rdx
    je 9f
    cmp rcx, [rip+d_machine]
    jne 9f
    cmp rdx, [rip+d_swapped]
    jne 9f
    cmp byte ptr [rip+d_on], 0
    je 9f
    cmp dword ptr [rip+d_direct], 0
    je 9f
    vxorps xmm0, xmm0, xmm0
    test rax, rax
    je 1f
    vmovss xmm0, [rax+4]
1:  vmovss [rip+d_had], xmm0
    vmovss [rip+d_used], xmm0
    vucomiss xmm0, [rip+d_least]
    ja 9f
    mov [rsp+0x30], rax
    mov rax, [rip+d_raise]
    mov edx, [rax]
    mov rcx, [rcx+0x58]
    call qword ptr [rip+d_record]
    test rax, rax
    je 2f
    mov r8, rax
    mov rcx, [rsp+0x20]
    mov rdx, [rip+d_raise]
    call qword ptr [rip+d_time]
    test rax, rax
    je 2f
    vmovss xmm0, [rax+4]
    vucomiss xmm0, [rip+d_least]
    jbe 2f
    vmovss [rip+d_used], xmm0
    jmp 9f
2:  mov rax, [rsp+0x30]
9:  add rsp, 0x48
    ret

.org dads_begin + 0x800
d_magic:     .ascii "DirectADS page7\0"
d_on:        .byte 0
d_plain:     .byte 0
d_smooth:    .byte 0
             .byte 0                # parts, only used by the plugin
d_nearly:    .long 0
d_ndecided:  .long 0
d_nnosights: .long 0
d_ped:       .quad 0
d_fp:        .quad 0
d_continue:  .quad 0
d_exit:      .quad 0
d_tagged:    .quad 0
d_untagged:  .quad 0
d_publish:   .quad 0
d_last:      .quad 0
d_pick:      .quad 0
d_machine:   .quad 0
d_direct:    .long 0
d_nraises:   .long 0
d_nmoves:    .long 0
d_blind:     .long 0
d_moves:     .fill 32, 8, 0
d_time:      .quad 0
d_record:    .quad 0
d_swapped:   .quad 0
d_raise:     .quad 0
d_atswap:    .long 0
d_nheld:     .long 0
d_had:       .float 0
d_used:      .float 0
d_least:     .float 0.05
             .long 0
d_tick:      .float 0
d_omega:     .float 0
d_raw:       .float 0
d_shown:     .float 0
d_speed:     .float 0
d_gap:       .float 0.2
d_cut:       .float 1.5
d_c3:        .float 0.235
d_c2:        .float 0.48
d_one:       .float 1
dads_end:
.att_syntax prefix
)");

constexpr uint32_t AT_DATA = 0x800;
const char MAGIC[16] = "DirectADS page7";
struct Page {
    char magic[16];
    volatile uint8_t on, plain, smooth, parts;  // parts: 1 = the zoom is smoothed, 2 = the raise can be skipped
    volatile uint32_t early, decided, noSights;
    uint64_t ped, fp, next, exit, tagged, untagged, publish, last, pick;
    volatile uint64_t machine;                          // the state machine of the player's weapon
    volatile uint32_t direct, raises, moves, blind;     // blind: this gun has no sights
    volatile struct { uint64_t move, changed; } lastMoves[16];
    uint64_t time, record;
    volatile uint64_t swapped, raise;                   // the last move that was given, and the raise it stands in for
    volatile uint32_t atSwap, held;                     // held: how often the way back to "aim" was put off
    volatile float had, used, least;                    // seconds: the move's own time, the time it got, too short to keep
    uint32_t unused;
    volatile float tick, omega, raw, shown, speed;
};
static_assert(offsetof(Page, ped) == 32 && offsetof(Page, pick) == 96 && offsetof(Page, direct) == 112 &&
              offsetof(Page, lastMoves) == 128 && offsetof(Page, time) == 384 && offsetof(Page, tick) == 440, "must match the assembly above");

struct VhPad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };

struct {
    void (*scriptRegister)(HMODULE, void (*)());
    void (*scriptUnregister)(HMODULE);
    void (*scriptWait)(DWORD);
    void (*nativeInit)(uint64_t);
    void (*nativePush64)(uint64_t);
    uint64_t* (*nativeCall)();
    BOOL (*nativeExists)(uint64_t);
    void (*logLine)(const char*);
    // These may be missing.
    void (*showNotification)(const char*);
    BOOL (*getPadState)(VhPad*);
} hook;

HMODULE g_self;
uint8_t* g_base = nullptr;
Page* volatile g_page = nullptr;

template <typename F>
bool load(HMODULE dll, const char* name, F& out) {
    FARPROC p = GetProcAddress(dll, name);
    std::memcpy(&out, &p, sizeof(p));
    return p != nullptr;
}

bool loadHook() {
    HMODULE dll = GetModuleHandleW(L"ViceHook.dll");
    if (!dll) return false;
    load(dll, "showNotification", hook.showNotification);
    load(dll, "getPadState", hook.getPadState);
    return load(dll, "scriptRegister", hook.scriptRegister) &&
           load(dll, "scriptUnregister", hook.scriptUnregister) && load(dll, "scriptWait", hook.scriptWait) &&
           load(dll, "nativeInit", hook.nativeInit) && load(dll, "nativePush64", hook.nativePush64) &&
           load(dll, "nativeCall", hook.nativeCall) && load(dll, "nativeExists", hook.nativeExists) &&
           load(dll, "logLine", hook.logLine);
}

// Reads that fail instead of crashing when the game has moved or freed something.
bool peek(const void* at, void* out, size_t n) {
    SIZE_T got = 0;
    return reinterpret_cast<uintptr_t>(at) >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), at, out, n, &got) && got == n;
}
template <typename T>
T get(uint64_t at) {
    T v{};
    if (!peek(reinterpret_cast<const void*>(at), &v, sizeof(v))) return T{};
    return v;
}
template <size_t N>
bool same(uint32_t rva, const uint8_t (&want)[N]) {
    uint8_t have[N];
    return peek(g_base + rva, have, N) && !std::memcmp(have, want, N);
}

uint8_t* findImage() {
    HMODULE mods[1024];
    DWORD need = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) return nullptr;
    for (DWORD i = 0; i < need / sizeof(HMODULE) && i < 1024; i++) {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(mods[i], path, MAX_PATH);
        const wchar_t* name = wcsrchr(path, L'\\');
        if (name && !_wcsnicmp(name + 1, L"larp-image-", 11)) return reinterpret_cast<uint8_t*>(mods[i]);
    }
    return nullptr;
}

uint8_t* pageNear(uint8_t* at) {
    for (int64_t d = 0x10000; d < 0x7F000000; d += 0x10000)
        for (int64_t s : {-d, d}) {
            auto want = (reinterpret_cast<uintptr_t>(at) + s) & ~static_cast<uintptr_t>(0xFFFF);
            void* p = VirtualAlloc(reinterpret_cast<void*>(want), 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return static_cast<uint8_t*>(p);
        }
    return nullptr;
}

// Swaps up to 8 bytes that sit in one aligned group of 8, in one go, so no thread can see half of it.
bool swap(uint8_t* at, const void* to, size_t n) {
    auto group = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(at) & ~uintptr_t{7});
    DWORD old;
    if (at + n > group + 8 || !VirtualProtect(group, 8, PAGE_EXECUTE_READWRITE, &old)) return false;
    uint64_t v;
    std::memcpy(&v, group, 8);
    std::memcpy(reinterpret_cast<uint8_t*>(&v) + (at - group), to, n);
    *reinterpret_cast<volatile uint64_t*>(group) = v;
    VirtualProtect(group, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), group, 8);
    return true;
}

// Is the game's code here as expected? If not, the log says where and what is there instead.
template <size_t N>
bool expect(const char* what, uint32_t rva, const uint8_t (&want)[N]) {
    if (same(rva, want)) return true;
    uint8_t have[N] = {};
    peek(g_base + rva, have, N);
    char line[260];
    int n = snprintf(line, sizeof(line), "DirectADS: the code for %s (%X) is different:", what, rva);
    for (size_t i = 0; i < N && n < 250; i++) n += snprintf(line + n, sizeof(line) - n, " %02X", have[i]);
    hook.logLine(line);
    return false;
}

bool g_smooths = false, g_skips = false;

// Returns nullptr when the aiming works, or the reason it stayed off. The smoothing is extra: without it the aiming stays.
const char* install() {
    if (!expect("picking the view", PICK_VIEW, PICK_VIEW_BYTES) || !expect("the tag lookup", TAG_LOOKUP, LOOKUP_BYTES) ||
        !expect("the sights", TAGGED, TAGGED_BYTES) || !expect("the way out", EXIT, EXIT_BYTES) ||
        !expect("first person", FIRST_PERSON, FIRST_PERSON_BYTES))
        return "this game build is different";
    uint8_t* at = g_base + TAG_TEST;
    if (at[0] == 0xE9) {  // still there from before a plugin reload
        int32_t rel;
        std::memcpy(&rel, at + 1, 4);
        uint8_t* page = at + 5 + rel - (dads_decide - dads_begin);
        char magic[16] = {};
        if (!peek(page + AT_DATA, magic, 16) || std::memcmp(magic, MAGIC, 16))
            return "another mod, or an older DirectADS, changed the same code. Restart the game";
        g_page = reinterpret_cast<Page*>(page + AT_DATA);
        g_smooths = g_page->parts & 1;
        g_skips = g_page->parts & 2;
        return nullptr;
    }
    if (!expect("the tag test", TAG_TEST, TEST_BYTES)) return "this game build is different";
    uint8_t* page = pageNear(at);
    if (!page) return "no free memory near the game code";
    std::memcpy(page, dads_begin, dads_end - dads_begin);
    Page* d = reinterpret_cast<Page*>(page + AT_DATA);
    auto rva = [](uint32_t r) { return reinterpret_cast<uint64_t>(g_base + r); };
    d->ped = rva(FP_PED); d->fp = rva(FP_FLAG); d->next = rva(CONTINUE); d->exit = rva(EXIT);
    d->tagged = rva(TAGGED); d->untagged = rva(UNTAGGED); d->publish = rva(PUBLISH_REST);
    d->pick = rva(PICK_MOVE); d->time = rva(FIND_TIME); d->record = rva(FIND_RECORD);
    auto distance = [&](uint8_t* from, const uint8_t* to) { return static_cast<int32_t>(page + (to - dads_begin) - (from + 4)); };
    uint8_t jump[5] = {0xE9};
    int32_t rel = distance(at + 1, dads_decide);
    std::memcpy(jump + 1, &rel, 4);
    DWORD old;
    if (!VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old)) return VirtualFree(page, 0, MEM_RELEASE), "the game code is locked";
    std::memcpy(at, jump, 5);
    VirtualProtect(at, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
    g_page = d;

    rel = distance(g_base + NO_ACTION + 5, dads_early);
    if (!expect("the first frame", NO_ACTION, NO_ACTION_BYTES) || !swap(g_base + NO_ACTION + 5, &rel, 4))
        hook.logLine("DirectADS: the first frame of an aim is left as it was");
    rel = distance(g_base + PUBLISH + 1, dads_publish);
    std::memcpy(jump + 1, &rel, 4);
    g_smooths = expect("the camera", PUBLISH, PUBLISH_BYTES) && swap(g_base + PUBLISH, jump, 5);
    if (!g_smooths) hook.logLine("DirectADS: the zoom is left as it was");
    // The time goes first: it does nothing until a move is given. Then the two calls that ask for the next move. Each
    // changes in one go, and one without the other only means a raise now and then.
    if (expect("picking a move", PICK_MOVE, PICK_MOVE_BYTES) && expect("the first call for it", PICK_WAITING, PICK_WAITING_BYTES) &&
        expect("the second call for it", PICK_IDLE, PICK_IDLE_BYTES) && expect("the list of moves", MOVES_FROM, MOVES_FROM_BYTES) &&
        expect("the time of a move", GET_TIME, GET_TIME_BYTES) && expect("finding its record", FIND_RECORD, FIND_RECORD_BYTES) &&
        expect("reading its time", READ_TIME, READ_TIME_BYTES)) {
        rel = distance(g_base + GET_TIME + 9, dads_time);
        g_skips = swap(g_base + GET_TIME + 9, &rel, 4);
        rel = distance(g_base + PICK_WAITING + 4, dads_pick);
        g_skips = g_skips && swap(g_base + PICK_WAITING + 4, &rel, 4);
        rel = distance(g_base + PICK_IDLE + 4, dads_pick);
        g_skips = swap(g_base + PICK_IDLE + 4, &rel, 4) && g_skips;
    }
    if (!g_skips) hook.logLine("DirectADS: the raise is left as it was");
    d->parts = static_cast<uint8_t>(g_smooths | g_skips << 1);
    return nullptr;
}

struct Settings { bool enabled = true, direct = true; int smoothMs = 140; int keys[8] = {'C', VK_MBUTTON}; };

int keyCode(const char* name) {
    static const struct { const char* name; int vk; } NAMES[] = {
        {"Mouse1", VK_LBUTTON}, {"Mouse2", VK_RBUTTON}, {"Mouse3", VK_MBUTTON}, {"Mouse4", VK_XBUTTON1}, {"Mouse5", VK_XBUTTON2},
        {"Shift", VK_SHIFT}, {"Ctrl", VK_CONTROL}, {"Alt", VK_MENU}, {"Space", VK_SPACE}, {"Enter", VK_RETURN}, {"Tab", VK_TAB},
        {"CapsLock", VK_CAPITAL}, {"Backspace", VK_BACK}};
    if (name[0] && !name[1] && isalnum(static_cast<unsigned char>(name[0]))) return toupper(static_cast<unsigned char>(name[0]));
    for (auto& n : NAMES) if (!_stricmp(n.name, name)) return n.vk;
    return 0;
}

// The key for the other aim is the one the port calls RS in bindings.ini.
void readKeys(const wchar_t* path, Settings& s) {
    FILE* f = _wfopen(path, L"r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* p = line + strspn(line, " \t");
        if (_strnicmp(p, "RS", 2)) continue;
        p += 2; p += strspn(p, " \t");
        if (*p != '=') continue;
        int keys[8] = {}, n = 0;
        for (char* t = strtok(p + 1, " \t\r\n,"); t && n < 8; t = strtok(nullptr, " \t\r\n,"))
            if (int vk = keyCode(t)) keys[n++] = vk;
        if (n) std::memcpy(s.keys, keys, sizeof(keys));
        break;
    }
    fclose(f);
}

Settings readSettings() {
    // ViceHook runs plugins from a temporary copy, so the ini is found beside ViceHook.dll.
    Settings s;
    wchar_t ini[MAX_PATH + 32];
    DWORD n = GetModuleFileNameW(GetModuleHandleW(L"ViceHook.dll"), ini, MAX_PATH);
    wchar_t* slash = n && n < MAX_PATH ? wcsrchr(ini, L'\\') : nullptr;
    if (!slash) return s;
    wcscpy(slash + 1, L"..\\bindings.ini");
    readKeys(ini, s);
    wcscpy(slash + 1, L"DirectADS.ini");
    s.enabled = GetPrivateProfileIntW(L"DirectADS", L"Enabled", 1, ini) != 0;
    s.direct = GetPrivateProfileIntW(L"DirectADS", L"SkipRaise", 1, ini) != 0;
    int ms = static_cast<int>(GetPrivateProfileIntW(L"DirectADS", L"SmoothZoomMs", 140, ini));
    s.smoothMs = ms < 0 ? 0 : ms > 1000 ? 1000 : ms;
    return s;
}

// Seen since the last call? Only while the game is the window in front.
struct Buttons {
    bool was = false;
    uint64_t lastPress = 0;
    bool pressed(const Settings& s, bool front) {
        bool down = false, tapped = false;
        for (int vk : s.keys) {
            if (!vk) continue;
            SHORT k = GetAsyncKeyState(vk);
            down |= (k & 0x8000) != 0;
            tapped |= (k & 1) != 0;
        }
        VhPad pad = {};
        if (hook.getPadState && hook.getPadState(&pad)) down |= (pad.buttons & 0x0080) != 0;  // right stick click
        bool hit = front && !was && (down || tapped);
        was = down;
        uint64_t now = GetTickCount64();
        if (!hit || now - lastPress < 120) return false;
        lastPress = now;
        return true;
    }
};

struct Ped { uint64_t a, b; };
Ped playerPed() {
    hook.nativeInit(PLAYER_PED_ID);
    uint64_t* r = hook.nativeCall();
    return {r[0], r[1]};
}
bool ask(uint64_t id, Ped p, int more) {
    hook.nativeInit(id);
    hook.nativePush64(p.a);
    hook.nativePush64(p.b);
    while (more--) hook.nativePush64(0);
    return (hook.nativeCall()[0] & 0xFF) != 0;
}
uint32_t weaponOf(Ped p) {
    alignas(16) uint64_t weapon[4] = {};
    hook.nativeInit(GET_CURRENT_PED_WEAPON);
    for (uint64_t v : {p.a, p.b, reinterpret_cast<uint64_t>(weapon), uint64_t{0}, uint64_t{0}}) hook.nativePush64(v);
    hook.nativeCall();
    return static_cast<uint32_t>(weapon[0]);
}

// What the game is doing now, read the way its own code reads it.
struct Now {
    uint32_t view = 0, pose = 0, hold = 0, weapon = 0;  // weapon: the id of the one in hand
    int sights = 0;
    bool first = false;
    float zoom = 0;
    uint64_t ped = 0, machine = 0, gun = 0;             // gun: the object in the world
};
Now look() {
    Now s;
    uint64_t b = reinterpret_cast<uint64_t>(g_base), ped = get<uint64_t>(b + PLAYER);
    s.zoom = get<float>(b + ZOOM);
    s.first = ped && get<uint64_t>(b + FP_PED) == ped && get<uint8_t>(b + FP_FLAG);
    uint32_t id = ped ? get<uint32_t>(ped + 0x9C) : 0, count = get<uint32_t>(b + PART_COUNT);
    if ((id & 0x3E0000) != 0x60000) return s;
    uint64_t index = get<uint64_t>(b + PART_INDEX), table = get<uint64_t>(b + PART_TABLE);
    auto part = [&](uint32_t i) -> uint64_t {
        uint16_t slot = 0xFFFF;
        peek(reinterpret_cast<void*>(index + (uint64_t{id & 0x1FFFF} * count + i) * 2), &slot, 2);
        return slot == 0xFFFF ? 0 : get<uint64_t>(table + i * 16) + slot * get<uint64_t>(table + i * 16 + 8);
    };
    if (uint64_t info = part(0x33))
        if (uint64_t aim = get<uint64_t>(info + 0x10A8)) s.view = get<uint32_t>(aim + 0xC58);
    if (uint64_t c = part(0x2C)) {
        if (uint64_t rec = get<uint64_t>(c + 0x1E68)) s.sights = get<uint8_t>(rec + 0x12);
        if (uint64_t body = get<uint64_t>(c + 0x1EB0)) s.pose = get<uint32_t>(body + 0xE8);
    }
    s.ped = ped;
    if (uint64_t w = part(0x4B)) {
        s.hold = get<uint32_t>(w + 0x17FC);
        s.machine = get<uint64_t>(w + 0x1718);
        s.weapon = s.machine ? get<uint32_t>(s.machine + 4) : 0;
        // The game's own lookup of a weapon: the generation in the id must match.
        uint64_t all = s.weapon ? get<uint64_t>(b + WEAPONS) : 0;
        uint32_t i = s.weapon & 0x1FFFF;
        if (all && i != 0x1FFFF && (get<uint32_t>(get<uint64_t>(all + 0x28) + i * 4) ^ s.weapon) <= 0x1FFFF)
            s.gun = get<uint64_t>(get<uint64_t>(all) + uint64_t{i} * get<uint32_t>(all + 8) + 0x340);
    }
    return s;
}

// One log line per change of view, with the zoom over the next second. Shows how smooth it is.
struct Trace {
    int lines = 0;
    bool open = false;
    uint32_t from = 0, gun = 0;
    Now at;
    uint64_t t0 = 0;
    int sightsAt = -1, sightsWere = 0, len = 0;
    float last = 0;
    char curve[700];
    uint32_t early = 0, decided = 0, none = 0;
    static uint64_t us() {
        LARGE_INTEGER f, c;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&c);
        return static_cast<uint64_t>(c.QuadPart) * 1000000 / static_cast<uint64_t>(f.QuadPart);
    }
    void close() {
        if (!open) return;
        open = false;
        char line[1100];
        snprintf(line, sizeof(line), "DirectADS: view %u>%u %s gun %08X sights %s%d ms, "
                 "early %u decided %u nosights %u raises skipped so far %u, zoom%s", from, at.view, at.first ? "first" : "third", gun,
                 sightsAt < 0 ? "unchanged " : "changed +", sightsAt < 0 ? 0 : sightsAt,
                 g_page->early - early, g_page->decided - decided, g_page->noSights - none, g_page->raises, curve);
        hook.logLine(line);
        lines++;
    }
    void step(const Now& s, uint32_t view, uint32_t weapon) {
        if (s.view != view) {
            close();
            if (lines < 150) {
                open = true;
                from = view; at = s; t0 = us(); gun = weapon; sightsAt = -1; len = 0; curve[0] = 0; last = -99;
                early = g_page->early; decided = g_page->decided; none = g_page->noSights;
            }
        }
        if (open) {
            int ms = static_cast<int>((us() - t0) / 1000);
            if (sightsAt < 0 && s.sights != sightsWere) sightsAt = ms;
            float d = s.zoom - last;
            if ((d > .15f || d < -.15f) && ms < 1200 && len < 680) {
                len += snprintf(curve + len, sizeof(curve) - len, " %d:%.1f", ms, static_cast<double>(s.zoom));
                last = s.zoom;
            }
            if (ms > 6000) close();
        }
        sightsWere = s.sights;
    }
};

// Logs each move the game picked for the weapon, and each pose the body took.
struct MoveLog {
    uint32_t done = 0, pose = 0;
    uint64_t before = 0;
    int lines = 0;
    bool aiming = false;
    uint64_t pressed = 0;
    static const char* name(uint32_t h, char (&buf)[12]) {
        if (h == IDLE) return "idle";
        if (h == 0xB01E2F36) return "aim";
        if (h == 0x1F007C10) return "sights";
        if (h == 0x685AA5CD) return "hip";
        snprintf(buf, sizeof(buf), "%08X", h);
        return buf;
    }
    void step(const Now& s) {
        bool down = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        if (down && !aiming) pressed = Trace::us();
        aiming = down;
        int ms = pressed ? static_cast<int>((Trace::us() - pressed) / 1000) : -1;
        char a[12], b[12], line[300];
        uint32_t n = g_page->moves;
        if (n - done > 16) done = n - 16;
        for (; done != n; done++) {
            uint64_t move = g_page->lastMoves[done & 15].move, changed = g_page->lastMoves[done & 15].changed;
            if (move == before || lines >= 400) continue;  // it is asked again until the move starts
            before = move;
            lines++;
            int k = snprintf(line, sizeof(line), "DirectADS: move %08X, %s to %s%s, %d ms after the button", get<uint32_t>(move),
                             name(get<uint32_t>(move + 4), a), name(get<uint32_t>(move + 8), b), changed ? ", instead of the raise" : "", ms);
            if (changed) snprintf(line + k, sizeof(line) - k, ". Its own time %.0f ms, takes %.0f ms, way back put off %u times so far",
                                  static_cast<double>(g_page->had) * 1000, static_cast<double>(g_page->used) * 1000, g_page->held);
            hook.logLine(line);
        }
        if (s.pose != pose && s.first && lines++ < 400) {
            snprintf(line, sizeof(line), "DirectADS: pose %s to %s, held %08X, view %u, %d ms after the button", name(pose, a), name(s.pose, b), s.hold, s.view, ms);
            hook.logLine(line);
        }
        pose = s.pose;
    }
};

// Measures where the gun points and sits, as seen from the camera, once an aim has settled. One log line per aim, standing
// and walking apart. It only reads. It also runs with Enabled=0, to compare with the game's own aim.
struct GunCheck {
    struct Sum {
        int n = 0;
        double sum[4] = {}, low[4], high[4];
        void add(const double (&v)[4]) {
            for (int i = 0; i < 4; i++) {
                sum[i] += v[i];
                low[i] = n && low[i] < v[i] ? low[i] : v[i];
                high[i] = n && high[i] > v[i] ? high[i] : v[i];
            }
            n++;
        }
        int print(char* to, size_t size, const char* name) const {
            if (!n) return snprintf(to, size, " %s: none.", name);
            return snprintf(to, size, " %s %d: right %.2f (%.2f to %.2f) up %.2f (%.2f to %.2f) deg, right %.1f (%.1f to %.1f) up %.1f (%.1f to %.1f) mm.", name, n,
                            sum[0] / n, low[0], high[0], sum[1] / n, low[1], high[1], sum[2] / n, low[2], high[2], sum[3] / n, low[3], high[3]);
        }
    };
    Sum still, moving;
    uint64_t t0 = 0, lastUs = 0;
    float at[3] = {};
    double speed = 0, gap = 0;
    uint32_t view = 0, gun = 0;
    int lines = 0;
    static double dot(const float* a, const float* b) { return double{a[0]} * b[0] + double{a[1]} * b[1] + double{a[2]} * b[2]; }
    void close(bool on) {
        if (still.n + moving.n >= 5 && lines++ < 150) {
            char line[700];
            int k = snprintf(line, sizeof(line), "DirectADS: gun check, view %u, gun %08X, mod %s, zoom off by %.2f at most.", view, gun, on ? "on" : "off", gap);
            k += still.print(line + k, sizeof(line) - k, "standing");
            moving.print(line + k, sizeof(line) - k, "walking");
            hook.logLine(line);
        }
        still = {}; moving = {}; gap = 0;
    }
    void step(const Now& s, uint32_t weapon, bool on) {
        uint64_t us = Trace::us();
        struct { float right[4], ahead[4], up[4], at[4]; } cam, obj;
        float me[3];
        bool ok = s.ped && peek(reinterpret_cast<void*>(s.ped + 0x70), me, 12);
        if (ok && lastUs && us > lastUs) {
            double d[3] = {double{me[0]} - at[0], double{me[1]} - at[1], double{me[2]} - at[2]};
            double v = __builtin_sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * 1e6 / static_cast<double>(us - lastUs);
            speed += (v - speed) * .3;
        }
        if (ok) std::memcpy(at, me, 12);
        lastUs = us;
        if (s.view != view || !s.first) { close(on); view = s.first ? s.view : 0; t0 = us; gun = weapon; }
        if (view < 2 || us - t0 < 900000 || !s.gun) return;
        if (!peek(g_base + CAMERA, &cam, sizeof(cam)) || !peek(reinterpret_cast<void*>(s.gun + 0x40), &obj, sizeof(obj))) return;
        // The barrel is the axis of the gun nearest to where the camera looks.
        const float* axes[3] = {obj.right, obj.ahead, obj.up};
        double best = 0;
        const float* barrel = nullptr;
        for (auto* a : axes) if (double d = dot(a, cam.ahead); d * d > best * best) best = d, barrel = a;
        if (!barrel || best * best < .5) return;
        double turn = best < 0 ? -57.29578 : 57.29578;
        float from[3] = {obj.at[0] - cam.at[0], obj.at[1] - cam.at[1], obj.at[2] - cam.at[2]};
        double v[4] = {dot(barrel, cam.right) * turn, dot(barrel, cam.up) * turn, dot(from, cam.right) * 1000, dot(from, cam.up) * 1000};
        for (double x : v) if (!(x > -1e4 && x < 1e4)) return;
        if (speed < .15) still.add(v);
        else if (speed > .5) moving.add(v);
        if (g_page) {
            double z = double{g_page->raw} - double{g_page->shown};
            z = z < 0 ? -z : z;
            if (z > gap) gap = z;
        }
    }
};

HWND gameInFront() {
    HWND w = GetForegroundWindow();
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId() ? w : nullptr;
}

void scriptMain() {
    Settings set = readSettings();
    bool on = set.enabled;
    const char* why = on ? nullptr : "Enabled=0 in DirectADS.ini";
    for (uint64_t id : {PLAYER_PED_ID, IS_PED_AIMING_WEAPON, IS_PED_IN_ANY_VEHICLE, GET_CURRENT_PED_WEAPON})
        if (on && !hook.nativeExists(id)) why = "this game build lacks a function it needs", on = false;
    g_base = findImage();
    if (on && !g_base) why = "the game image was not found", on = false;
    char line[200];
    int calm = 0, idle = 0, presses = 0;
    bool greeted = false, plain = false;
    uint32_t gun = 0, view = 0;
    uint64_t us0 = Trace::us(), tsc0 = __builtin_ia32_rdtsc();
    Trace trace;
    MoveLog moves;
    GunCheck check;
    uint32_t noSights = 0, blind[16] = {}, blinds = 0;
    Buttons buttons;
    for (;;) {
        if (!on) {
            snprintf(line, sizeof(line), "DirectADS " VERSION ": off, %s", why);
            hook.logLine(line);
            for (;;) {
                hook.scriptWait(g_base && !set.enabled ? 0 : 1000);
                if (!g_base || set.enabled) continue;
                Now s = look();
                if (s.view && !view) gun = weaponOf(playerPed());
                check.step(s, gun, false);
                view = s.view;
            }
        }
        hook.scriptWait(0);
        Ped me = playerPed();
        if (!me.a && !me.b) continue;
        if (!g_page) {
            // The code is only used while aiming, so it is changed when you have not aimed for a moment.
            calm = ask(IS_PED_AIMING_WEAPON, me, 0) || look().view ? 0 : calm + 1;
            if (calm < 30) continue;
            why = install();
            if (why) { on = false; continue; }
            snprintf(line, sizeof(line), "DirectADS " VERSION ": on, zoom smoothing %d ms, raise %s, other-aim keys %d %d", g_smooths ? set.smoothMs : 0,
                     g_skips && set.direct ? "skipped" : "kept",
                     set.keys[0], set.keys[1]);
            hook.logLine(line);
            g_page->direct = set.direct;
            noSights = g_page->noSights;  // it may have counted before a plugin reload
        }
        if (!greeted && hook.showNotification) hook.showNotification("DirectADS is on: aim goes to the sights, C goes to the other aim");
        greeted = true;

        // The added code counts processor ticks. Measure how long one takes, more exactly as time goes by.
        uint64_t us = Trace::us() - us0;
        if (us > 100000 && us < 20000000) {
            g_page->tick = static_cast<float>(us * 1e-6 / static_cast<double>(__builtin_ia32_rdtsc() - tsc0));
            g_page->omega = set.smoothMs ? 3900.f / static_cast<float>(set.smoothMs) : 0;  // 90% of a step is done after smoothMs
            g_page->smooth = set.smoothMs > 0;
        }

        bool foot = !ask(IS_PED_IN_ANY_VEHICLE, me, 3);
        Now s = look();
        // A gun without any sights keeps its raise. The game finds that out during the first aim with it.
        if (g_page->noSights != noSights) {
            noSights = g_page->noSights;
            bool known = false;
            for (uint32_t id : blind) known |= id == s.weapon;
            if (!known) blind[blinds++ & 15] = s.weapon;
        }
        bool without = false;
        for (uint32_t id : blind) without |= s.weapon && id == s.weapon;
        g_page->blind = without;
        g_page->machine = s.machine;
        g_page->on = foot;
        HWND window = gameInFront();
        idle = s.view ? 0 : idle + 1;
        if (idle > 3) plain = false;  // the next aim starts in the sights again
        if (buttons.pressed(set, window != nullptr) && idle <= 3 && s.first && foot) {
            plain = !plain;
            if (presses++ < 40) hook.logLine(plain ? "DirectADS: C, to the other aim" : "DirectADS: C, to the sights");
        }
        g_page->plain = plain;
        if (s.view && !view) gun = weaponOf(me);
        trace.step(s, view, gun);
        moves.step(s);
        check.step(s, gun, true);
        view = s.view;
    }
}

}  // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        if (!loadHook()) return FALSE;
        hook.scriptRegister(module, scriptMain);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_page) g_page->on = 0;  // back to the game's normal behaviour
        if (hook.scriptUnregister) hook.scriptUnregister(g_self);
    }
    return TRUE;
}
