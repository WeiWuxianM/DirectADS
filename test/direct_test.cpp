// Runs the game's own "pick a view" function, from the game image on disk, before and after the mod.
// Built twice: with -DSTUB as the stand-in ViceHook.dll, without it as the test. direct_test.exe IMAGE PLUGIN CASE
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#ifdef STUB
#define EXPORT extern "C" __declspec(dllexport)
static void (*g_main)();
static uint64_t g_id, g_ret[16], g_args[16];
static int g_n;
static HANDLE g_thread;
extern "C" { __declspec(dllexport) volatile LONG g_stop = 0, g_frames = 0, g_vehicle = 0, g_aiming = 0, g_bad = 0, g_on = 0, g_off = 0, g_lines = 0, g_draws = 0, g_pad = 0, g_moveLines = 0, g_checkOn = 0, g_checkOff = 0, g_checkWalk = 0; }
EXPORT void scriptRegister(HMODULE, void (*m)()) { g_main = m; }
EXPORT void scriptUnregister(HMODULE) {}
EXPORT void scriptWait(DWORD) { InterlockedIncrement(&g_frames); if (g_stop) ExitThread(0); Sleep(1); }
EXPORT void nativeInit(uint64_t id) { g_id = id; g_n = 0; }
EXPORT void nativePush64(uint64_t v) { if (g_n < 16) g_args[g_n++] = v; }
EXPORT BOOL nativeExists(uint64_t) { return TRUE; }
EXPORT void logLine(const char* s) {
    std::printf("log: %s\n", s); g_lines++;
    if (std::strstr(s, "move 00000003, idle to sights, instead of the raise")) g_moveLines++;
    if (std::strstr(s, "gun check, view 3, gun E685E32F") && std::strstr(s, "right 1.00 (1.00 to 1.00) up 0.50 (0.50 to 0.50) deg, right 30.0 (30.0 to 30.0) up -50.0 (-50.0 to -50.0) mm")) {
        (std::strstr(s, "mod on") ? g_checkOn : g_checkOff)++;
        const char* w = std::strstr(s, "walking"); if (w && std::strstr(w, "right 1.00")) g_checkWalk++;
    }
    if (std::strstr(s, "2.5.1: on")) g_on++;
    if (std::strstr(s, "2.5.1: off")) g_off++;
}
EXPORT void showNotification(const char*) {}
EXPORT void drawLine(float, float, float, float, float, uint32_t) { g_draws++; }
EXPORT BOOL getPadState(void* p) { std::memset(p, 0, 12); *static_cast<WORD*>(p) = g_pad ? 0x0080 : 0; return TRUE; }
EXPORT uint64_t* nativeCall() {
    std::memset(g_ret, 0, sizeof(g_ret));
    bool ped = g_n >= 2 && g_args[0] == 0x11 && g_args[1] == 0x22;
    if (g_id == 0x6471F11FF69D8A77ull) { if (g_n) g_bad++; g_ret[0] = 0x11; g_ret[1] = 0x22; }
    else if (g_id == 0xFD2A24DE2B008690ull) { if (g_n != 2 || !ped) g_bad++; g_ret[0] = 0xAB00 | g_aiming; }
    else if (g_id == 0xE2DA35F466854298ull) { if (g_n != 5 || !ped) g_bad++; g_ret[0] = 0xAB00 | g_vehicle; }
    else if (g_id == 0x465FE2ABC5781BB4ull) { if (g_n != 5 || !ped || g_args[2] % 16) g_bad++; else *reinterpret_cast<uint32_t*>(g_args[2]) = 0xE685E32F; }
    else g_bad++;
    return g_ret;
}
static DWORD WINAPI run(void*) { g_main(); return 0; }
EXPORT void testStart() { g_stop = 0; g_thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr); }
EXPORT void testStop() { g_stop = 1; WaitForSingleObject(g_thread, 5000); }
#else
static uint8_t* B;
static int g_fail = 0;
static void check(const char* what, bool ok) { std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what); g_fail += !ok; }

// Fake game data
alignas(16) static uint8_t ped[0x1000], aim[0x1000], info[0x4000], weaponPart[0x2000], holder[0x400], extra[0x1000], weapon[0x100], kind[0x400],
    gunA[0x100], gunB[0x100], gunC[0x100], gunD[0x400], inputs[0x1000], actC[0x40], actZ[0x40];
static uint16_t index_[4 * 0x60];
static uint64_t table[0x60 * 2], active[4];
static uint32_t tags[32];
static bool s_scope, s_registered = true;
static void* registered() { return s_registered ? actC : nullptr; }
static void* s_frame; static float s_zoomOut; static int s_published;
static void published(uint8_t* f) { s_frame = f; std::memcpy(&s_zoomOut, f + 0x50, 4); s_published++; }
// Stand-ins for the keyboard and the window, put in the plugin's import table.
static volatile int s_key, s_tap; static volatile bool s_front = true;
static SHORT WINAPI fakeKey(int vk) {
    if (vk != 'K') return 0;
    SHORT r = static_cast<SHORT>((s_key ? 0x8000 : 0) | (s_tap ? 1 : 0)); s_tap = 0; return r;
}
static HWND WINAPI fakeWindow() { return reinterpret_cast<HWND>(s_front ? 0x1234 : 0x9999); }
static DWORD WINAPI fakeOwner(HWND w, DWORD* pid) { *pid = w == reinterpret_cast<HWND>(0x1234) ? GetCurrentProcessId() : 4; return 1; }
static int hookImports(HMODULE m) {
    auto b = reinterpret_cast<uint8_t*>(m); auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(b + reinterpret_cast<IMAGE_DOS_HEADER*>(b)->e_lfanew);
    auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress); int n = 0;
    struct { const char* name; void* f; } want[] = {{"GetAsyncKeyState", reinterpret_cast<void*>(fakeKey)}, {"GetForegroundWindow", reinterpret_cast<void*>(fakeWindow)},
        {"GetWindowThreadProcessId", reinterpret_cast<void*>(fakeOwner)}};
    for (; d->Name; d++) {
        auto names = reinterpret_cast<IMAGE_THUNK_DATA*>(b + d->OriginalFirstThunk); auto at = reinterpret_cast<IMAGE_THUNK_DATA*>(b + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, at++) for (auto& w : want)
            if (!IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) && !std::strcmp(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(b + names->u1.AddressOfData)->Name, w.name)) {
                DWORD old; VirtualProtect(at, 8, PAGE_READWRITE, &old); at->u1.Function = reinterpret_cast<uint64_t>(w.f); n++;
            }
    }
    return n;
}
template <typename T> static void put(void* at, T v) { std::memcpy(at, &v, sizeof(v)); }
static uint64_t P(void* p) { return reinterpret_cast<uint64_t>(p); }

static uint64_t yes() { return 1; }
static uint64_t none() { return 0; }
static void* theWeapon() { return weapon; }
static void* theExtras() { return extra; }
static uint64_t hasScope() { return s_scope; }
static void replace(uint32_t rva, void* f) {
    uint8_t j[12] = {0x48, 0xB8}; uint64_t a = P(f); std::memcpy(j + 2, &a, 8); j[10] = 0xFF; j[11] = 0xE0;
    std::memcpy(B + rva, j, 12);
}
struct Case { int type, iron, scope, tagged, first, vehicle, c, z, late; };  // late: the C action is not registered yet
static uint32_t pick(const Case& k) {
    put<uint32_t>(kind + 4, k.type);
    put<uint32_t>(kind + 0x18, 1u << 1 | (k.tagged ? 1u << 2 : 0));  // tag 1: a gun. tag 2: starts in the sights
    gunD[0x35A] = k.iron ? 0x4F : 0x47;
    s_scope = k.scope;
    s_registered = !k.late;
    B[0x98C15A0 + 8 + 4] = static_cast<uint8_t>(k.first);
    int n = 0;
    active[n++] = P(extra);
    if (k.c) active[n++] = P(actC);
    if (k.z) active[n++] = P(actZ);
    put<uint32_t>(inputs + 0xE94, n);
    put<uint32_t>(aim + 0xC58, 77);
    reinterpret_cast<void (*)(void*)>(B + 0x89F8A0)(aim);
    uint32_t v; std::memcpy(&v, aim + 0xC58, 4);
    return v;
}
template <typename F> static F sym(HMODULE m, const char* n) { FARPROC p = GetProcAddress(m, n); F f; std::memcpy(&f, &p, sizeof(f)); return f; }

// The weapon's state machine. Its data is made up the way the game lays it out. The game's own code picks from it: the two
// places that ask for the next move, and the whole of the picking. Only the wish ("does the player want this?") is a stand-in.
constexpr uint32_t IDLE = 0x981F195B, AIM = 0xB01E2F36, SIGHTS = 0x1F007C10, HIP = 0x685AA5CD, OTHER = 0x5DA46B68;
struct Node { uint32_t pose; float share; uint8_t more[0x20]; };
struct Way { uint32_t id, from, to; uint8_t a[0x1C]; Node** nodes; uint16_t count; uint8_t b[14]; };
static_assert(offsetof(Way, nodes) == 0x28 && offsetof(Way, count) == 0x30);
static Node nAim{AIM, 1, {}}, nSights{SIGHTS, 1, {}}, nIdle{IDLE, 1, {}}, nHip{HIP, 1, {}};
static Node *lAim[] = {&nAim}, *lSights[] = {&nSights}, *lIdle[] = {&nIdle}, *lHip[] = {&nHip}, *lTwo[] = {&nAim, &nSights};
static Way toHip{1, IDLE, HIP, {}, lHip, 1, {}}, toAim{2, IDLE, AIM, {}, lAim, 1, {}}, toSights{3, IDLE, SIGHTS, {}, lSights, 1, {}},
    aimSights{4, AIM, SIGHTS, {}, lSights, 1, {}}, sightsAim{5, SIGHTS, AIM, {}, lAim, 1, {}}, sightsIdle{6, SIGHTS, IDLE, {}, lIdle, 1, {}},
    hipAim{7, HIP, AIM, {}, lAim, 1, {}}, hipSights{8, HIP, SIGHTS, {}, lSights, 1, {}}, otherAim{9, OTHER, AIM, {}, lAim, 1, {}},
    otherSights{10, OTHER, SIGHTS, {}, lSights, 1, {}}, oddSights{11, IDLE, SIGHTS, {}, lAim, 1, {}}, longSights{12, IDLE, SIGHTS, {}, lTwo, 2, {}};
static Way *full[] = {&toHip, &toAim, &aimSights, &sightsAim, &sightsIdle, &hipAim, &otherAim, &otherSights, &toSights, &hipSights},
    *without[] = {&toHip, &toAim, &aimSights, &sightsAim, &sightsIdle, &hipAim}, *odd[] = {&toAim, &oddSights, &longSights};
alignas(16) static uint8_t machine[0x200], other[0x200], machineDef[0x80], bodyPart[0x3000], body[0x500], npc[0x1000];
static uint32_t stateNow[4];
static uint32_t s_wish; static Way* s_started; static void* s_by;
static uint64_t wished(void*, Way* w) { return w->to == s_wish; }
static void started(void* m, Way* w) { s_by = m; s_started = w; }
// The machine is in a state and the player wants another. Which move does the game start? Asked in both ways the game has.
static Way* moves(uint32_t from, uint32_t wish, uint8_t* m = machine, Way** list = full, int n = 10) {
    Way* got[2];
    for (int k = 0; k < 2; k++) {
        put(m + 8, P(machineDef)); put(m + 0x28, P(stateNow)); stateNow[0] = from; s_wish = wish; s_started = nullptr; s_by = nullptr;
        put<uint32_t>(m, 0x1FFFF); put<uint64_t>(m + 0x48, 0); put<uint64_t>(m + 0x50, 0); put<uint32_t>(m + 0xC4, k ? 3 : 0);
        put(machineDef + 0x30, P(list)); put<uint16_t>(machineDef + 0x38, n);
        reinterpret_cast<void (*)(void*)>(B + (k ? 0x52D9B70 : 0x52D9FD0))(m);
        got[k] = s_started;
        if (s_started && s_by != m) return nullptr;
    }
    static Way differ{};
    return got[0] == got[1] ? got[0] : &differ;
}
static Way s_copies[12]; static Way* const s_all[] = {&toHip, &toAim, &toSights, &aimSights, &sightsAim, &sightsIdle, &hipAim, &hipSights, &otherAim, &otherSights, &oddSights, &longSights};
// Each gun's table of times: a sorted list of moves, each with a record. Read by the game's own lookup.
struct Time { uint32_t a; float seconds, more[2]; };
struct Entry { uint32_t move, pad; Time* time; };
alignas(16) static uint8_t timeTable[0x40]; static Time s_time[13]; static Entry s_entry[12];
static void times(float raise, float direct) {
    for (int i = 0; i < 12; i++) { s_entry[i] = {static_cast<uint32_t>(i + 1), 0, &s_time[i + 1]}; s_time[i + 1] = {0, .2f, {}}; }
    s_time[2].seconds = s_time[7].seconds = raise; s_time[3].seconds = s_time[8].seconds = direct;
    put(timeTable + 0x18, P(s_entry)); put<uint16_t>(timeTable + 0x20, 12); put(machine + 0x58, P(timeTable)); put(other + 0x58, P(timeTable));
}
static void* timeOf(void*, void*, void* record) { return record; }  // the game picks a variant here, from live data
static float secondsOf(Way& w, uint8_t* m = machine) {
    put(m + 0x20, P(&w)); put(m + 0x60, P(&s_time[w.id]));
    return reinterpret_cast<Time* (*)(void*)>(B + 0x4EA0E0)(m)->seconds;
}
// A whole aim, frame by frame, in the game's own update of the state machine. In the first frame the game does not know the
// view yet, as in the recorded aims. A follower notes the moves that start, and how far each got.
static uint8_t s_kept[12]; static uint32_t s_seen[8]; static int s_seenN; static uint8_t follow[0x20], s_owner[0x1000];
static void follows(void*, uint8_t* e) { uint32_t k; std::memcpy(&k, e, 4); Way* w; std::memcpy(&w, e + 0x18, 8); if (k == 1 && s_seenN < 8) s_seen[s_seenN++] = w->id; }
static void* anOwner(uint32_t) { return s_owner; }
static bool aims(std::initializer_list<uint32_t> want, float needMs, void (*known)()) {
    uint8_t stand[12], stand2[12]; std::memcpy(stand, B + 0x4E8A50, 12); std::memcpy(stand2, B + 0x4F3A220, 12);
    std::memcpy(B + 0x4E8A50, s_kept, 12); replace(0x4F3A220, reinterpret_cast<void*>(anOwner));
    static uint32_t names[14] = {IDLE, SIGHTS, AIM, HIP, OTHER}; static struct State { uint32_t hash, type; uint32_t more[16]; } states[5]; static State* list[5];
    for (int i = 0; i < 5; i++) { states[i].hash = names[i]; states[i].type = i == 0 ? 1 : i == 4 ? 8 : 9; list[i] = &states[i]; }
    put(machine + 8, P(machineDef)); put(machineDef + 0x20, P(list)); put<uint16_t>(machineDef + 0x28, 5); put(machineDef + 0x30, P(full)); put<uint16_t>(machineDef + 0x38, 10);
    put<uint32_t>(machine, 0x20001); uint32_t held; std::memcpy(&held, machine + 4, 4); put<uint32_t>(machine + 4, 0x1FFFF);
    put(machine + 0x28, P(&states[0])); put<uint64_t>(machine + 0x20, 0); put<uint64_t>(machine + 0x48, 0); put<uint64_t>(machine + 0x50, 0);
    put<uint64_t>(machine + 0x68, 0); put<uint32_t>(machine + 0xC4, 3); put<float>(machine + 0x38, 0);
    put(follow + 8, P(reinterpret_cast<void*>(follows))); put(follow, P(follow)); put(machine + 0x130, P(follow)); put<uint16_t>(machine + 0x138, 1);
    s_seenN = 0; float at = -1; s_wish = AIM;
    for (int i = 0; i < 60; i++) {
        put<float>(machine + 0x3C, .01f);
        reinterpret_cast<void (*)(void*)>(B + 0x52D9A50)(machine);
        uint32_t phase; std::memcpy(&phase, machine + 0xC4, 4); uint64_t state; std::memcpy(&state, machine + 0x28, 8);
        if (at < 0 && phase != 1 && state == P(&states[1])) at = i * 10.f;
        if (!i) { s_wish = SIGHTS; known(); }
    }
    std::memcpy(B + 0x4E8A50, stand, 12); std::memcpy(B + 0x4F3A220, stand2, 12); put<uint16_t>(machine + 0x138, 0); put<uint32_t>(machine + 4, held);
    std::printf("      moves:"); for (int i = 0; i < s_seenN; i++) std::printf(" %u", s_seen[i]); std::printf(", in the sights after %.0f ms\n", at);
    return s_seenN == static_cast<int>(want.size()) && std::equal(want.begin(), want.end(), s_seen) && std::fabs(at - needMs) <= 20;
}
static void lookOnce() { pick({9, 1, 0, 0, 1, 0, 0, 0, 0}); }
static LONG CALLBACK crashed(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    uint64_t ip = e->ContextRecord->Rip; auto* sp = reinterpret_cast<uint64_t*>(e->ContextRecord->Rsp);
    std::printf("FAIL  crash at game+%llX, reading %llX; callers:", static_cast<unsigned long long>(ip - P(B)), static_cast<unsigned long long>(e->ExceptionRecord->ExceptionInformation[1]));
    for (int i = 0; i < 120; i++) if (sp[i] > P(B) && sp[i] < P(B) + 0x6000000) std::printf(" %llX", static_cast<unsigned long long>(sp[i] - P(B)));
    std::printf("\n"); std::fflush(stdout); return EXCEPTION_CONTINUE_SEARCH;
}
static bool untouched() { bool ok = true; for (int i = 0; i < 12; i++) ok &= !std::memcmp(&s_copies[i], s_all[i], sizeof(Way)); return ok && nAim.pose == AIM && nSights.pose == SIGHTS; }
// The gun in the hand: a record in the game's table of weapons, which points to an object with a place and a direction.
alignas(16) static uint8_t weapons[0x40], records[8 * 0x800], gunObject[0x100]; static uint32_t generations[8];
static void holdGun(uint32_t id) {
    put<uint32_t>(machine + 4, id); put(weapons, P(records)); put<uint32_t>(weapons + 8, 0x800); put(weapons + 0x28, P(generations));
    generations[id & 7] = id & ~0x1FFFFu; put(records + (id & 7) * 0x800 + 0x340, P(gunObject));
}
static void place(uint8_t* at, float yaw, float pitch, float x, float y, float z) {  // degrees to the right and up, metres
    const float k = 3.14159265f / 180; float a = std::sin(yaw * k), u = std::sin(pitch * k), f = std::sqrt(1 - a * a - u * u);
    const float m[16] = {f, -a, 0, 0, a, f, u, 0, 0, -u, f, 0, x, y, z, 0}; std::memcpy(at, m, sizeof(m));
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool wrong = !std::strcmp(argv[3], "wrongbuild"), off = !std::strcmp(argv[3], "off");
    B = reinterpret_cast<uint8_t*>(LoadLibraryExA(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES));
    HMODULE hook = LoadLibraryA("ViceHook.dll");
    if (!B || !hook) return std::printf("FAIL  setup %lu\n", GetLastError()), 1;
    AddVectoredExceptionHandler(1, crashed);
    const uint32_t TEXT = 0x1000, SIZE = 0x5F3F966;
    DWORD old;
    VirtualProtect(B + TEXT, SIZE, PAGE_EXECUTE_READWRITE, &old);

    // Only what needs a live game is replaced; the decision itself, the tag lookup, the first-person check, the part
    // tables and the input list are the game's own code.
    replace(0x5268800, reinterpret_cast<void*>(yes));  replace(0x52DD5F0, reinterpret_cast<void*>(none));
    replace(0x4DA10F0, reinterpret_cast<void*>(none)); replace(0x4F3A0A0, reinterpret_cast<void*>(theWeapon));
    replace(0x40480, reinterpret_cast<void*>(registered));   replace(0x553BF20, reinterpret_cast<void*>(theExtras));
    replace(0x4F972E0, reinterpret_cast<void*>(none)); replace(0x550C740, reinterpret_cast<void*>(hasScope));
    replace(0xA33620, reinterpret_cast<void*>(yes));
    // Its first 9 bytes stay, since the plugin checks them. After them: undo them, then go to the stand-in.
    const uint8_t undo[9] = {0x48, 0x81, 0xC4, 0xF8, 0, 0, 0, 0x5F, 0x5E}; std::memcpy(B + 0xF51CB0 + 9, undo, 9);
    replace(0xF51CB0 + 18, reinterpret_cast<void*>(published));
    // The port redirects the game's call to that function to code of its own, for its field-of-view option. So does this.
    uint8_t* port = static_cast<uint8_t*>(VirtualAlloc(B - 0x1000000, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    for (int k = 2; !port && k < 100; k++) port = static_cast<uint8_t*>(VirtualAlloc(B - 0x1000000 * k, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!port) return std::printf("FAIL  no memory for the stand-in port\n"), 1;
    const uint8_t count[] = {0xFF, 0x05, 0xFA, 0x00, 0x00, 0x00, 0xFF, 0x25, 0, 0, 0, 0};  // inc dword [port+0x100], jmp to the function
    std::memcpy(port, count, sizeof(count)); put(port + 12, P(B + 0xF51CB0));
    put<int32_t>(B + 0xC6CB21, static_cast<int32_t>(port - (B + 0xC6CB25)));
    // The image is loaded without its imports, so the way to the C library's memset leads nowhere.
    const uint8_t indirect[2] = {0xFF, 0x25};
    if (std::memcmp(B + 0x5F40580, indirect, 2)) return std::printf("FAIL  memset is not where it was\n"), 1;
    static uint64_t clear = P(reinterpret_cast<void*>(static_cast<void* (*)(void*, int, size_t)>(std::memset)));
    int32_t slot; std::memcpy(&slot, B + 0x5F40582, 4); VirtualProtect(B + 0x5F40586 + slot, 8, PAGE_READWRITE, &old); std::memcpy(B + 0x5F40586 + slot, &clear, 8);
    std::memcpy(s_kept, B + 0x4E8A50, 12); replace(0x4EAF00, reinterpret_cast<void*>(timeOf)); replace(0x4EB0F0, reinterpret_cast<void*>(none));
    replace(0x50A9DB0, reinterpret_cast<void*>(wished)); replace(0x4E8A50, reinterpret_cast<void*>(started));
    bool noraise = !std::strcmp(argv[3], "noraise"), keep = !std::strcmp(argv[3], "keep");
    if (noraise) B[0x52D9BB5] ^= 1;  // someone else changed this code
    if (wrong) B[0x89FC05] ^= 1;
    if (!std::strcmp(argv[3], "nocamera")) B[0xF51CB1] = 0x90, B[0xF51CB9 + 7] = 0x90;  // someone else changed the camera function

    put<uint32_t>(ped + 0x9C, 0x60001);
    put<uint32_t>(npc + 0x9C, 0x60001); ped[0x30] = npc[0x30] = 3;
    put(aim + 8, P(ped)); put(info + 0x10A8, P(aim)); put(info + 0x10B8, P(extra));
    std::memset(index_, 0xFF, sizeof(index_));
    for (int i : {0x19, 0x2C, 0x33, 0x4B}) index_[0x60 + i] = 0;
    table[0x19 * 2] = P(holder); table[0x33 * 2] = P(info); table[0x4B * 2] = P(weaponPart); table[0x2C * 2] = P(bodyPart); put(bodyPart + 0x1EB0, P(body));
    put(weaponPart + 0x1718, P(machine)); put(B + 0xABBE940, P(weapons)); holdGun(0x20003);
    for (int i = 0; i < 12; i++) s_copies[i] = *s_all[i];
    place(B + 0xA02CF40, 0, 0, 10, 20, 30); place(gunObject + 0x40, 1, .5f, 10.03f, 20.4f, 29.95f);
    put(holder + 0x88, P(gunA)); put(gunA + 0x20, P(gunB)); put(gunB + 0x28, P(gunC)); put(gunC + 0x10, P(gunD));
    put(weapon + 0x28, P(kind));
    put(B + 0xAB56E38, P(ped)); put<uint32_t>(B + 0xABBEECC, 0x60); put(B + 0xABBEED8, P(index_)); put(B + 0xABBEEE8, P(table));
    put(B + 0xA02DFD0, P(ped)); put(B + 0xA9B3E18, P(inputs)); put(inputs + 0xE98, P(active));
    put<uint32_t>(actC + 0x24, 0xE6454F59); put<uint32_t>(actZ + 0x24, 0x5EEE3E6A);
    put<float>(B + 0xA02CF90, 54.f);
    int used = 0;
    for (uint32_t h : {0x5C66421Bu, 0x115632A4u}) { uint32_t i = h & 15; while (tags[i * 2]) i = (i + 1) & 15; tags[i * 2] = h; tags[i * 2 + 1] = ++used; }
    put<uint32_t>(B + 0x9FEFAF8, 16); put<uint32_t>(B + 0x9FEFAFC, 2); put(B + 0x9FEFB00, P(tags));

    static Case all[1024]; static uint32_t before[1024], after[1024]; int n = 0;
    for (int type : {8, 9}) for (int b = 0; b < 256; b++)
        all[n++] = {type, b & 1, b >> 1 & 1, b >> 2 & 1, b >> 3 & 1, b >> 4 & 1, b >> 5 & 1, b >> 6 & 1, b >> 7 & 1};
    for (int i = 0; i < n; i++) before[i] = pick(all[i]);
    // Where C takes an untagged gun in the unmodified game: that is the view the mod should start in.
    static uint32_t sights[1024];
    for (int i = 0; i < n; i++) { Case k = all[i]; k.c = 1; k.z = k.tagged = k.late = 0; sights[i] = pick(k); }
    put<float>(B + 0xA02CF90, 54.f);
    auto one = [&](Case k) { return pick(k); };
    check("unmodified game: iron-sight gun starts in plain aim (2)", one({9, 1, 0, 0, 1, 0, 0, 0, 0}) == 2);
    check("unmodified game: C takes it to the sights (3)", one({9, 1, 0, 0, 1, 0, 1, 0, 0}) == 3);
    check("unmodified game: a tagged gun already starts in the sights", one({9, 1, 0, 1, 1, 0, 0, 0, 0}) == 3);

    check("unmodified game: before the C action is registered, even a tagged gun is in plain aim (2)", one({9, 1, 0, 1, 1, 0, 0, 0, 1}) == 2);

    times(.2f, 0);
    if (!noraise) {
        check("unmodified game, whole aim: first the raise, then the sights", aims({2, 4}, 400, lookOnce));
        check("unmodified game: an aim starts with the raise, and only then goes to the sights", moves(IDLE, AIM) == &toAim && moves(AIM, SIGHTS) == &aimSights);
        check("unmodified game: it has a move straight to the sights, but only takes it when the view is known", moves(IDLE, SIGHTS) == &toSights);
    }
    put<uint32_t>(aim + 0xC58, 0);
    static uint8_t* text = static_cast<uint8_t*>(VirtualAlloc(nullptr, SIZE, MEM_COMMIT, PAGE_READWRITE));
    std::memcpy(text, B + TEXT, SIZE);
    auto start = sym<void (*)()>(hook, "testStart"); auto stop = sym<void (*)()>(hook, "testStop");
    auto var = [&](const char* s) { return sym<volatile LONG*>(hook, s); };
    auto frames = [&](int k) { LONG f = *var("g_frames") + k; for (int i = 0; i < 4000 && *var("g_frames") < f; i++) Sleep(1); };
    put<uint32_t>(aim + 0xC58, 0);
    HMODULE mod = LoadLibraryA(argv[2]);
    check("plugin loads", mod != nullptr);
    if (!mod) return 1;
    check("test: keyboard and window replaced in the plugin only", hookImports(mod) == 3);
    *var("g_aiming") = 1; start(); frames(80);
    check("no change to the game while you are aiming", !std::memcmp(text, B + TEXT, SIZE));
    *var("g_aiming") = 0;
    if (wrong || off) {
        frames(80);
        if (off) { pick({9, 1, 0, 0, 1, 0, 1, 0, 0}); Sleep(1100); put<uint32_t>(aim + 0xC58, 0); frames(6); check("Enabled=0: the gun check still measures the game's own aim", *var("g_checkOff") > 0); }
        check("it stays off and changes nothing", !std::memcmp(text, B + TEXT, SIZE) && *var("g_off") == 1 && !*var("g_on"));
        stop(); FreeLibrary(mod);
        return g_fail != 0;
    }
    frames(60);
    bool nocamera = !std::strcmp(argv[3], "nocamera");
    int diff = 0, outside = 0, camera = 0;
    for (uint32_t i = 0; i < SIZE; i++) if (text[i] != B[TEXT + i]) { diff++; uint32_t a = TEXT + i; outside += !((a >= 0x89FBFD && a <= 0x89FC01) || (a >= 0x89FA7A && a <= 0x89FA7D) || (a >= 0xF51CB0 && a <= 0xF51CB4) || (a >= 0x52D9FF4 && a <= 0x52D9FF7) || (a >= 0x52D9B8A && a <= 0x52D9B8D) || (a >= 0x4EA0E9 && a <= 0x4EA0EC)); camera += a >= 0xF51CB0 && a <= 0xF51CB4; }
    std::printf("      %d bytes of game code differ, %d of them outside the patch points\n", diff, outside);
    check("only the 26 bytes at the six patch points changed", diff && diff <= 26 && !outside && *var("g_on") == 1);

    auto matrix = [&](const char* name, bool active, bool plain = false) {
        int bad = 0, changed = 0;
        for (int car = 0; car < 2; car++) {
            *var("g_vehicle") = car;
            if (active) frames(4);
            for (int i = 0; i < n; i++) {
                const Case& k = all[i];
                if (k.vehicle != car) continue;
                after[i] = pick(k);
                uint32_t want = before[i];
                if (active && k.first && !car && (k.iron || k.scope)) want = plain ? 2 : sights[i];
                changed += after[i] != before[i];
                if (after[i] != want && bad++ < 8)
                    std::printf("      type %d iron %d scope %d tagged %d first %d car %d c %d z %d late %d: was %u, now %u, want %u\n", k.type, k.iron,
                                k.scope, k.tagged, k.first, car, k.c, k.z, k.late, before[i], after[i], want);
            }
        }
        std::printf("      %d situations, %d behave differently from the unmodified game\n", n, changed);
        check(name, !bad && (changed > 0) == active);
    };
    matrix("first person on foot: always the sights, from the first frame, whatever the game's own C says. The rest as before", true);
    *var("g_vehicle") = 0; frames(4);
    const Case gun = {9, 1, 0, 0, 1, 0, 0, 0, 0};
    auto view = [&] { return pick(gun); };
    auto tap = [&] { frames(3); s_key = 1; frames(6); s_key = 0; Sleep(150); };
    auto endAim = [&] { put<uint32_t>(aim + 0xC58, 0); frames(12); };

    endAim(); check("aim: sights at once", view() == 3);
    tap(); check("C while aiming in first person: the other aim", view() == 2);
    matrix("in the other aim, every gun in first person is in plain aim. The rest as before", true, true);
    *var("g_vehicle") = 0; view(); frames(4);
    tap(); check("C again: back to the sights", view() == 3);
    frames(3); s_key = 1; frames(60); check("holding C switches only once", view() == 2); s_key = 0; Sleep(150);
    endAim(); check("the next aim starts in the sights again", view() == 3);
    s_tap = 1; frames(6); check("a very quick tap of C counts", view() == 2); Sleep(150);
    *var("g_pad") = 1; frames(6); *var("g_pad") = 0; check("the pad's right stick click counts too", view() == 3); Sleep(150);
    s_front = false; tap(); check("C typed in another program is ignored", view() == 3); s_front = true;
    endAim(); tap(); check("C pressed when not aiming is ignored", view() == 3);
    endAim(); pick({9, 1, 0, 0, 0, 0, 0, 0, 0}); frames(3); tap(); check("C in third person is left to the game", view() == 3);

    // The raise.
    *var("g_vehicle") = 0; frames(4); endAim(); s_registered = true; B[0x98C15AC] = 1;
    if (noraise) {
        check("changed code is left alone", !std::memcmp(text + 0x52D9B70 - TEXT, B + 0x52D9B70, 0x60) && !std::memcmp(text + 0x52D9FD0 - TEXT, B + 0x52D9FD0, 0x100));
        stop(); FreeLibrary(mod);
        return g_fail != 0;
    }
    check("a gun that was found to have no sights keeps its raise", moves(IDLE, AIM) == &toAim);
    holdGun(0x20005); frames(4);
    if (keep) {
        check("SkipRaise=0: the weapon is raised as before", moves(IDLE, AIM) == &toAim && moves(HIP, AIM) == &hipAim && secondsOf(toSights) == 0 && aims({2, 4}, 400, lookOnce));
        stop(); FreeLibrary(mod);
        return g_fail != 0;
    }
    check("an aim goes straight to the sights, from the first move", moves(IDLE, AIM) == &toSights);
    check("so does an aim right after firing from the hip", moves(HIP, AIM) == &hipSights);
    check("when the game itself picks the sights, that stays", moves(IDLE, SIGHTS) == &toSights && moves(AIM, SIGHTS) == &aimSights);
    check("firing from the hip: as before", moves(IDLE, HIP) == &toHip);
    check("lowering the weapon: as before", moves(SIGHTS, IDLE) == &sightsIdle);
    moves(IDLE, AIM); check("the way back to the raise waits until the game knows the view", !moves(SIGHTS, AIM));
    view(); check("from the sights to the other aim: as before", moves(SIGHTS, AIM) == &sightsAim);
    times(.2f, 0); check("whole aim, a gun whose direct move has no time (the long guns): one move, as long as its raise", aims({3}, 200, lookOnce));
    times(.2f, .3f); check("whole aim, a gun whose direct move has its own time (the pistol): one move, with its own time", aims({3}, 300, lookOnce));
    times(0, 0); check("whole aim, a gun without any time: still no raise", aims({3}, 0, lookOnce));
    times(.2f, 0); moves(IDLE, AIM); check("the direct move gets the time of the raise it stands in for", secondsOf(toSights) == .2f);
    s_time[7].seconds = .4f; moves(HIP, AIM); check("also after firing from the hip", secondsOf(hipSights) == .4f);
    times(.2f, 0); check("other moves keep their time", secondsOf(aimSights) == .2f && (s_time[6].seconds = 0, secondsOf(sightsIdle) == 0));
    times(.2f, 0); moves(IDLE, AIM); check("other people keep their time", secondsOf(toSights, other) == 0);
    check("aiming again after other moves (reloading and the like): as before", moves(OTHER, AIM) == &otherAim);
    check("nothing to do: as before", !moves(IDLE, IDLE));
    check("a gun without such a move: as before", moves(IDLE, AIM, machine, without, 6) == &toAim && moves(HIP, AIM, machine, without, 6) == &hipAim);
    check("a move to the sights that raises first is not used", moves(IDLE, AIM, machine, odd, 3) == &toAim);
    B[0x98C15AC] = 0; check("third person: raised as before", moves(IDLE, AIM) == &toAim); B[0x98C15AC] = 1;
    check("other people: raised as before", moves(IDLE, AIM, other) == &toAim);
    *var("g_vehicle") = 1; frames(4); check("in a vehicle: raised as before", moves(IDLE, AIM) == &toAim); *var("g_vehicle") = 0; frames(4);
    view(); tap(); frames(3); check("after C, the other aim gets its own pose", moves(SIGHTS, AIM) == &sightsAim && moves(IDLE, AIM) == &toAim);
    endAim(); check("the next aim is straight again", moves(IDLE, AIM) == &toSights);
    check("the moves that everyone shares were never changed", untouched());
    frames(6); check("the moves are in the log", *var("g_moveLines") > 0);
    // The gun check, standing and then walking at 2 m/s.
    LONG c0 = *var("g_checkOn"); view(); Sleep(1100); endAim(); check("the gun check measures where the gun points", *var("g_checkOn") == c0 + 1 && !*var("g_checkWalk"));
    view(); { LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); float x;
        do { QueryPerformanceCounter(&b); x = static_cast<float>(b.QuadPart - a.QuadPart) / static_cast<float>(f.QuadPart); put<float>(ped + 0x70, 2 * x); } while (x < 1.2f); }
    endAim(); check("and does so apart while walking", *var("g_checkWalk") == 1);

    // The precision marker is gone: nothing may be drawn, in the sights or out of them.
    endAim(); put<float>(B + 0xA02CF90, 21.126f); view(); Sleep(450); frames(20); bool inSights = view() == 3;
    check("nothing is drawn on the screen", inSights && !*var("g_draws"));
    endAim();

    if (nocamera) {
        check("the camera function was left alone", !camera);
        stop(); FreeLibrary(mod);
        return g_fail != 0;
    }
    // The zoom, sent through the game's call and the port's hook, the way it goes in the game.
    int32_t rel; std::memcpy(&rel, B + 0xC6CB21, 4);
    auto publish = reinterpret_cast<void (*)(void*)>(B + 0xC6CB25 + rel);
    alignas(16) static uint8_t frame[0x100]; std::memset(frame, 0x5A, sizeof(frame));
    auto send = [&](float z) { put<float>(frame + 0x50, z); publish(frame); return s_zoomOut; };
    auto zoom = [&](float z, int ms) { LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        do QueryPerformanceCounter(&b); while ((b.QuadPart - a.QuadPart) * 1000 < ms * f.QuadPart); return send(z); };
    timeBeginPeriod(1);
    B[0x98C15AC] = 1; Sleep(20);
    auto T = [](float d) { return std::tan(d * 3.14159265f / 360); };
    // The unmodified game's zoom in the recording: hipped at 40, then a 1.2x step in one frame.
    const float in[] = {40, 40, 40, 33.72f, 33.28f, 32.6f, 32.07f, 31, 29.97f, 28.6f, 27.29f, 26, 24.85f, 23.4f, 22.09f, 21.13f};
    float last = 0, big = 0, bigRaw = 0, prev = 0; int settle = -1; bool back = false;
    std::printf("      zoom:");
    for (int i = 0; i < 60; i++) {
        float raw = in[i < 15 ? i : 15], z = zoom(raw, 12);
        if (i) { big = std::fmax(big, T(last) / T(z)); bigRaw = std::fmax(bigRaw, T(prev) / T(raw)); back |= z > last + .01f; }
        last = z; prev = raw; if (settle < 0 && z < 21.13f * 1.01f) settle = i;
        if (i < 34) std::printf(" %.1f", z);
    }
    std::printf("\n      biggest one-frame step: %.3fx, was %.3fx. Settled %d ms after the game's own zoom\n", big, bigRaw, (settle - 15) * 12);
    check("the 1.2x jump is gone, it never turns back, and it settles soon", big < 1.12f && bigRaw > 1.19f && !back && settle > 0 && (settle - 15) * 12 <= 200);
    check("it ends exactly where the game wants it", std::fabs(last - 21.13f) < .02f);
    check("a camera cut is not smoothed", zoom(60, 12) == 60 && zoom(60, 12) == 60);
    check("after a pause it starts afresh", (Sleep(300), send(50.f) == 50.f));
    send(NAN); check("a bad value does not stick", zoom(45, 12) == 45 && std::fabs(zoom(45, 12) - 45) < .01f);
    zoom(54, 12); B[0x98C15AC] = 0; check("third person passes untouched", zoom(45, 12) == 45 && zoom(54, 12) == 54); B[0x98C15AC] = 1;
    *var("g_vehicle") = 1; frames(4); zoom(54, 12); check("in a vehicle it passes untouched", zoom(45, 12) == 45); *var("g_vehicle") = 0; frames(4);
    uint32_t through; std::memcpy(&through, port + 0x100, 4);
    check("the port's own hook still runs, every time", through == static_cast<uint32_t>(s_published) && through > 50);
    bool same = s_frame == frame; for (int i = 0; i < 0x100; i++) if ((i < 0x50 || i > 0x53) && frame[i] != 0x5A) same = false;
    check("the game gets the same camera, with only the zoom changed", same);

    LONG l = *var("g_lines"); view(); frames(8); endAim();
    check("it logs the change of view", *var("g_lines") > l);
    check("its calls to the game were well formed", !*var("g_bad"));
    stop(); FreeLibrary(mod);
    matrix("after unloading, the game behaves as before", false);
    check("after unloading, the weapon is raised as before", moves(IDLE, AIM) == &toAim && secondsOf(toSights) == 0 && aims({2, 4}, 400, lookOnce));
    zoom(54, 12); check("after unloading, the zoom passes untouched", zoom(45, 12) == 45);
    put<uint32_t>(aim + 0xC58, 0);
    *var("g_vehicle") = 0; holdGun(0x20006); mod = LoadLibraryA(argv[2]); hookImports(mod); start(); frames(60);
    check("after a reload, the first aim is straight at once", moves(IDLE, AIM) == &toSights);
    matrix("after a reload, it works again", true);
    holdGun(0x20007); *var("g_vehicle") = 0; frames(4); B[0x98C15AC] = 1; check("after a reload, it is straight again", moves(IDLE, AIM) == &toSights && aims({3}, 200, lookOnce));
    stop(); FreeLibrary(mod);
    return g_fail != 0;
}
#endif
