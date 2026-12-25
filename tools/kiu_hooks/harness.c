// check.sh's test bench for stubs.s (freestanding, run under qemu-arm): enters each stub the way
// the game does and compares what reaches the game's functions with the same maths in C.
typedef unsigned int u32;

struct Regs {
    u32 r[13];
    u32 sp;
    u32 lr;
    u32 stack[4];
    float s[16];
};

extern void call_shot(const struct Regs* in);
extern void call_eye(const struct Regs* in);
extern u32 call_keep(const struct Regs* in);
extern void call_shadow(const struct Regs* in);
extern void call_fov(const struct Regs* in);
extern void call_fade(const struct Regs* in);
extern void call_stub(const struct Regs* in, void (*stub)(void));
extern void dash_stub(void), dodge_stub(void), dodge_way_stub(void), flash_stub(void);
extern char shot_return[];

// What the stubs' literals name (stubs.s without stubs-eur.inc).
u32 MAILBOX[0x78 / 4];
char ACTOR_VTABLE[4], WAIT_VTABLE[4], FADE_VTABLE[4], WAIT_KEY[4];
u32 FADES; // the screen fades' pointer

struct Regs spawn_seen, sink_seen, keep_seen, shadow_seen, shadow_back, fov_seen, fov_back;
float shot_base[4]; // the caller's aim quaternion before scatter, put at its [sp + 0x70]
struct Regs fade_back;
struct Regs stub_back;
u32 stub_sp;
u32 stub_skips; // flash_stub: whether the site's next instruction, `ble`, is taken
u32 fade_calls, fade_sp;
u32 spawn_calls, sink_calls, shot_sp, eye_sp, shadow_calls, shadow_sp, fov_calls, fov_sp;

enum { MB_PLAYER = 0x08, MB_EYE_NODE = 0x0C, MB_EYE_FLAGS = 0x10, MB_EYE_OFFSET = 0x14,
       MB_SHOT_FLAGS = 0x20, MB_SHOT_ROTATION = 0x24, MB_SHOT_FRAME = 0x34, MB_SHOT_OFFSET = 0x44,
       MB_KEEP_SECONDS = 0x50, MB_WIDE_NODE = 0x54, MB_WIDE_FOV = 0x58, MB_WIDE_ASPECT = 0x5C,
       MB_WIDE_GAME_ASPECT = 0x60,
       MB_DODGE_FLAGS = 0x64, MB_DODGE_PAD = 0x68, MB_DODGE_X = 0x6C, MB_DODGE_Y = 0x70,
       MB_NO_FLASH = 0x74 };

static long sys(long n, long a, long b, long c) {
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}
static void say(const char* s) {
    u32 n = 0;
    while (s[n]) n++;
    sys(4, 1, (long)s, n);
}
static int failures;
static void check(int ok, const char* what) {
    if (!ok) {
        failures++;
        say("FAIL: ");
        say(what);
        say("\n");
    }
}
static float absf(float v) { return v < 0 ? -v : v; }
static int near(float a, float b) { return absf(a - b) <= 1e-4f * (1.0f + absf(b)); }
static void put_f(u32 off, const float* v, int n) {
    for (int i = 0; i < n; i++) ((float*)MAILBOX)[off / 4 + i] = v[i];
}

static void qmul(const float* a, const float* b, float* o) {
    o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
static void qrot(const float* q, const float* v, float* o) {
    // q v q*, through the product (not the stub's shortcut)
    float vq[4] = {v[0], v[1], v[2], 0}, c[4] = {-q[0], -q[1], -q[2], q[3]}, t[4], r[4];
    qmul(q, vq, t);
    qmul(t, c, r);
    o[0] = r[0], o[1] = r[1], o[2] = r[2];
}

static u32 actor[0x200 / 4];
static u32 other_actor[0x200 / 4];

static void fill(struct Regs* in) {
    for (int i = 0; i < 13; i++) in->r[i] = 0x1000u * (u32)(i + 1) + 0x11u;
    for (int i = 0; i < 16; i++) in->s[i] = 100.0f + (float)i;
}
static int same_regs(const struct Regs* in, const struct Regs* seen, int from, int to) {
    int ok = 1;
    for (int i = from; i <= to; i++) ok = ok && in->r[i] == seen->r[i];
    return ok;
}
static int same_floats(const struct Regs* in, const struct Regs* seen) {
    int ok = 1;
    for (int i = 0; i < 16; i++) ok = ok && in->s[i] == seen->s[i];
    return ok;
}

static void shot_case(u32 flags, int owner_is_player, const char* name) {
    // A unit rotation (about a skewed axis), a frame (another), the game's quaternion (a third).
    const float rot[4] = {0.1825742f, 0.3651484f, 0.5477226f, 0.7302967f};
    const float frame[4] = {-0.2672612f, 0.5345225f, 0.0f, 0.8017837f};
    const float offset[3] = {1.5f, -2.25f, 3.0f};
    const float base[4] = {0.4082483f, -0.4082483f, 0.0f, 0.8164966f};
    for (int i = 0; i < 4; i++) shot_base[i] = base[i];
    float quat[4] = {0.5f, -0.5f, 0.5f, 0.5f};
    float pos[3] = {7.0f, 8.0f, 9.0f};
    const float quat0[4] = {quat[0], quat[1], quat[2], quat[3]};
    const float pos0[3] = {pos[0], pos[1], pos[2]};
    float* local = (float*)&actor[0x74 / 4];
    local[0] = 10.0f, local[1] = -4.0f, local[2] = 2.5f;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    MAILBOX[MB_PLAYER / 4] = (u32)actor;
    MAILBOX[MB_SHOT_FLAGS / 4] = flags;
    put_f(MB_SHOT_ROTATION, rot, 4);
    put_f(MB_SHOT_FRAME, frame, 4);
    put_f(MB_SHOT_OFFSET, offset, 3);

    struct Regs in;
    fill(&in);
    in.r[2] = owner_is_player ? (u32)actor : (u32)other_actor;
    in.stack[0] = 0xAAAA0001u;
    in.stack[1] = (u32)quat;
    in.stack[2] = (u32)pos;
    in.stack[3] = 0x21F50000u;
    const u32 calls = spawn_calls;
    call_shot(&in);
    say(name);
    say("\n");
    check(spawn_calls == calls + 1, "the spawn is reached once");
    check(same_regs(&in, &spawn_seen, 0, 11), "r0-r11 as the game set them");
    check(same_floats(&in, &spawn_seen), "s0-s15 as the game set them");
    check(spawn_seen.sp == shot_sp, "sp as at the call");
    check(spawn_seen.lr == (u32)shot_return, "lr is the call's return address");
    check(spawn_seen.stack[0] == in.stack[0] && spawn_seen.stack[1] == (u32)quat &&
              spawn_seen.stack[2] == (u32)pos,
          "the stack arguments' pointers");
    const int active = owner_is_player && flags != 0;
    float want_q[4] = {quat0[0], quat0[1], quat0[2], quat0[3]};
    float want_p[3] = {pos0[0], pos0[1], pos0[2]};
    u32 want_target = in.stack[3];
    if (active && (flags & 1)) {
        if (flags & 8) { // the rotation is the aim itself: rot * conj(base) * q
            const float cb[4] = {-base[0], -base[1], -base[2], base[3]};
            float t[4];
            qmul(cb, quat0, t);
            qmul(rot, t, want_q);
        } else {
            qmul(rot, quat0, want_q);
        }
    }
    check(shot_base[0] == base[0] && shot_base[3] == base[3], "the caller's aim untouched");
    if (active && (flags & 2)) {
        qrot(frame, local, want_p);
        for (int i = 0; i < 3; i++) want_p[i] += offset[i];
    }
    if (active && (flags & 4)) want_target = 0xFFFFFE00u;
    check(near(quat[0], want_q[0]) && near(quat[1], want_q[1]) && near(quat[2], want_q[2]) &&
              near(quat[3], want_q[3]),
          "the quaternion");
    check(near(pos[0], want_p[0]) && near(pos[1], want_p[1]) && near(pos[2], want_p[2]),
          "the position");
    if (!(active && (flags & 1))) check(quat[0] == quat0[0] && quat[3] == quat0[3], "the quaternion untouched (exact)");
    if (!(active && (flags & 2))) check(pos[0] == pos0[0] && pos[2] == pos0[2], "the position untouched (exact)");
    check(spawn_seen.stack[3] == want_target, "the lock target");
}

static void eye_case(u32 flags, int node_matches, int actor_ok, int has_player, const char* name) {
    const float offset[3] = {0.5f, 12.3f, -1.0f};
    float transform[8] = {1.0f, 0.1f, 0.2f, 0.3f, 0.9f, 40.0f, 50.0f, 60.0f};
    float* world = (float*)&actor[0x54 / 4];
    world[0] = -47.3f, world[1] = 148.6f, world[2] = -1441.4f;
    actor[0] = actor_ok ? (u32)ACTOR_VTABLE : 0x12345678u;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    MAILBOX[MB_PLAYER / 4] = has_player ? (u32)actor : 0;
    MAILBOX[MB_EYE_NODE / 4] = 0x00777000u;
    MAILBOX[MB_EYE_FLAGS / 4] = flags;
    put_f(MB_EYE_OFFSET, offset, 3);
    struct Regs in;
    fill(&in);
    in.r[0] = node_matches ? 0x00777000u : 0x00888000u;
    in.r[2] = (u32)transform;
    const u32 calls = sink_calls;
    call_eye(&in);
    say(name);
    say("\n");
    check(sink_calls == calls + 1, "the hand-over goes on once");
    check(sink_seen.r[0] == in.r[0] && sink_seen.r[2] == in.r[2] && sink_seen.r[3] == in.r[3],
          "r0, r2, r3 as the caller set them");
    check(same_regs(&in, &sink_seen, 6, 11), "r6-r11 as the caller set them");
    check(sink_seen.sp == eye_sp - 16, "sp after the function's own push");
    check(sink_seen.stack[0] == in.r[4] && sink_seen.stack[1] == in.r[5] &&
              sink_seen.stack[2] == in.r[6],
          "the pushed r4, r5, r6 are the caller's");
    const int active = (flags & 1) && node_matches && actor_ok && has_player;
    for (int i = 0; i < 5; i++) {
        static const float t0[5] = {1.0f, 0.1f, 0.2f, 0.3f, 0.9f};
        check(transform[i] == t0[i], "the scale and quaternion untouched");
    }
    if (active) {
        check(near(transform[5], world[0] + offset[0]) && near(transform[6], world[1] + offset[1]) &&
                  near(transform[7], world[2] + offset[2]),
              "the eye = the player's world position + the offset");
    } else {
        check(transform[5] == 40.0f && transform[6] == 50.0f && transform[7] == 60.0f,
              "the position untouched");
    }
    actor[0] = (u32)ACTOR_VTABLE;
}

static void keep_case(float age, float limit, u32 want, const char* name) {
    static u32 state[0x40 / 4];
    ((float*)state)[0x34 / 4] = age;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    put_f(MB_KEEP_SECONDS, &limit, 1);
    struct Regs in;
    fill(&in);
    in.r[4] = (u32)state;
    const u32 where = call_keep(&in);
    say(name);
    say("\n");
    check(where == want, "the right code is reached (1 restart, 2 vanish)");
    check(same_regs(&in, &keep_seen, 0, 11), "r0-r11 as the function had them");
}

static void shadow_case(int has_player, int owner_is_player, const char* name) {
    static u32 state[0x40 / 4];
    state[0x30 / 4] = owner_is_player ? (u32)actor : (u32)other_actor;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    MAILBOX[MB_PLAYER / 4] = has_player ? (u32)actor : 0;
    struct Regs in;
    fill(&in);
    in.r[0] = (u32)state;
    const u32 calls = shadow_calls;
    call_shadow(&in);
    say(name);
    say("\n");
    const int skip = has_player && owner_is_player;
    check(shadow_back.sp == shadow_sp, "sp back as at the call");
    check(shadow_back.r[0] == in.r[0] && shadow_back.r[1] == in.r[1] && shadow_back.r[3] == in.r[3],
          "r0, r1, r3 back as the caller set them");
    check(same_regs(&in, &shadow_back, 4, 11), "r4-r11 back as the caller set them");
    if (skip) {
        check(shadow_calls == calls, "the player's: the function is not run");
    } else {
        check(shadow_calls == calls + 1, "anyone else's: the function goes on once");
        check(shadow_seen.r[0] == in.r[0] && shadow_seen.r[1] == in.r[1] &&
                  shadow_seen.r[3] == in.r[3],
              "r0, r1, r3 reach it as the caller set them");
        check(same_regs(&in, &shadow_seen, 4, 11), "r4-r11 reach it as the caller set them");
        check(shadow_seen.sp == shadow_sp - 12, "sp after the function's own push");
        check(shadow_seen.stack[0] == in.r[4] && shadow_seen.stack[1] == in.r[5],
              "the pushed r4, r5 are the caller's");
    }
}

// AzaharFrame kiuwide. which: 0 no node in the mailbox, 1 the node, 2 another node. `have`: the
// node already holds 0 neither, 1 the angle, 2 the shape, 3 both of the mailbox's.
static u32 node[0x80 / 4];
static u32 other_node[0x80 / 4];
static void fov_case(int which, int have, const char* name) {
    const float game_fov = 0.7854f, game_aspect = 1.6667f, our_fov = 1.9500f, our_aspect = 1.3200f;
    const u32 flags = 0xFFFFFFFFu;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    MAILBOX[MB_WIDE_NODE / 4] = which == 1 ? (u32)node : which == 2 ? (u32)other_node : 0;
    put_f(MB_WIDE_FOV, &our_fov, 1);
    put_f(MB_WIDE_ASPECT, &our_aspect, 1);
    put_f(MB_WIDE_GAME_ASPECT, &game_aspect, 1);
    ((float*)node)[0x3C / 4] = (have & 1) ? our_fov : game_fov;
    ((float*)node)[0x40 / 4] = (have & 2) ? our_aspect : game_aspect;
    node[0x6C / 4] = flags;
    struct Regs in;
    fill(&in);
    in.r[0] = (u32)node;
    in.s[0] = 0.6000f; // the angle the game asks for
    const u32 calls = fov_calls;
    call_fov(&in);
    say(name);
    say("\n");
    check(fov_back.sp == fov_sp, "sp back as at the call");
    check(fov_back.r[0] == in.r[0] && same_regs(&in, &fov_back, 2, 11),
          "r0, r2-r11 back as the caller set them");
    const float* nf = (const float*)node;
    if (which != 1) {
        check(fov_calls == calls + 1, "not the mailbox's node: the setter goes on once");
        check(fov_seen.r[0] == in.r[0] && same_regs(&in, &fov_seen, 1, 11),
              "r0-r11 reach it as the caller set them");
        check(fov_seen.sp == fov_sp, "sp at the setter as at the call");
        check(fov_seen.s[0] == in.s[0], "the game's angle reaches it");
        check(fov_seen.s[1] == nf[0x3C / 4], "s1 holds the node's angle (the replaced vldr)");
        check(nf[0x3C / 4] == ((have & 1) ? our_fov : game_fov) &&
                  nf[0x40 / 4] == ((have & 2) ? our_aspect : game_aspect) &&
                  node[0x6C / 4] == flags,
              "the node untouched by the stub");
    } else {
        check(fov_calls == calls, "the mailbox's node: the setter is not run");
        check(nf[0x3C / 4] == our_fov && nf[0x40 / 4] == our_aspect, "the angle and shape ours");
        check(node[0x6C / 4] == (have == 3 ? flags : (flags & ~0x5Cu)),
              have == 3 ? "both ours already: the flags untouched" : "the dirty bits cleared");
        check(same_floats(&in, &fov_back), "s0-s15 back as the caller set them");
    }
}

// A script's works as the game has them (a map of a root and two more nodes, the wait's work under
// the smaller side), its wait, the next command and the screen's fader. `kind` 0 white, 1 black.
enum { FD_NEXT_WAIT = 1, FD_NO_NEXT = 2, FD_NO_WORK = 4, FD_NO_FADES = 8, FD_OUT = 16,
       FD_NOT_WAITING = 32, FD_IDLE = 64 };
static void fade_case(float left, int kind, float frames, int flags, int starts,
                      const char* name) {
    static u32 works[0x30 / 4], wait[0x20 / 4], next[0x20 / 4], link[1], nodes[3][0x18 / 4],
        works_of[3][0x40 / 4], fades[0x100 / 4], fader[0x200 / 4];
    static const int slot = 2, screen = 1;
    const u32 key = (u32)WAIT_KEY;
    for (int i = 0; i < 0x200 / 4; i++) fader[i] = 0x11110000u + i;
    for (int i = 0; i < 0x100 / 4; i++) fades[i] = 0;
    fades[(0xB8 + 4 * screen) / 4] = (u32)fader;
    FADES = (flags & FD_NO_FADES) ? 0 : (u32)fades;
    // the root is larger than the key, its smaller side smaller, that one's larger side the wait's
    const u32 keys[3] = {key + 0x100, key - 0x100, key + ((flags & FD_NO_WORK) ? 4 : 0)};
    static u32 end[0x18 / 4]; // the map's end: not a real node
    for (int i = 0; i < 3; i++) {
        nodes[i][0] = (u32)works_of[i] + 4;
        nodes[i][0x08 / 4] = nodes[i][0x0C / 4] = (u32)end;
        nodes[i][0x10 / 4] = 1;
        nodes[i][0x14 / 4] = keys[i];
        ((float*)works_of[i])[0x24 / 4] = 0.5f; // a wrong node would pass: left tells them apart
    }
    ((float*)works_of[2])[0x24 / 4] = left;
    nodes[0][0x08 / 4] = (u32)nodes[1];
    nodes[1][0x0C / 4] = (u32)nodes[2];
    works[0x08 / 4] = (u32)nodes[0];
    works[0x28 / 4] = (flags & FD_IDLE) ? 0 : (u32)wait;
    wait[0] = (flags & FD_NOT_WAITING) ? (u32)FADE_VTABLE : (u32)WAIT_VTABLE;
    wait[0x08 / 4] = (flags & FD_NO_NEXT) ? 0 : (u32)link;
    link[0] = (u32)next;
    next[0] = (flags & FD_NEXT_WAIT) ? (u32)WAIT_VTABLE : (u32)FADE_VTABLE;
    ((unsigned char*)next)[0x10] = (unsigned char)kind;
    ((unsigned char*)next)[0x11] = slot;
    ((unsigned char*)next)[0x12] = screen;
    ((float*)next)[0x14 / 4] = frames;
    ((unsigned char*)next)[0x18] = !(flags & FD_OUT);
    struct Regs in;
    fill(&in);
    in.r[0] = (u32)works;
    const u32 calls = fade_calls;
    call_fade(&in);
    say(name);
    say("\n");
    check(fade_calls == calls + 1, "the clearing goes on once");
    check(fade_back.sp == fade_sp, "sp back as at the call");
    check(fade_back.r[0] == in.r[0] && same_regs(&in, &fade_back, 4, 11),
          "r0, r4-r11 back as the caller set them");
    // the game's slot (0x464278): the fader + 0x48 * slot + 4, its colour, change and target
    const int at = (0x48 * slot + 4) / 4;
    for (int i = 0; i < 0x200 / 4; i++) {
        const u32 was = 0x11110000u + i;
        if (starts && i == at + 0x1C / 4) {
            check(fader[i] == (kind == 0 ? 0xFFFFFF00u : 0u), "the scripts' colour");
        } else if (starts && i == at + 0x4C / 4) {
            check(near(((float*)fader)[i], -1.0f / frames), "the change a frame");
        } else if (starts && i == at + 0x3C / 4) {
            check(fader[i] == 0, "ends clear");
        } else {
            check(fader[i] == was, starts ? "nothing else written" : "nothing written");
        }
    }
}

// A dash on land: `flags` the mailbox's, `ours` whether the pad is the player's, the lean, the held
// bits before; `want` the bits after.
static void dash_case(u32 flags, int ours, float x, float y, u32 held, u32 want,
                      const char* name) {
    static u32 pad[0x180 / 4];
    for (int i = 0; i < 0x180 / 4; i++) pad[i] = 0x22220000u + i;
    ((float*)pad)[0x64 / 4] = x;
    ((float*)pad)[0x68 / 4] = y;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    MAILBOX[MB_DODGE_FLAGS / 4] = flags;
    MAILBOX[MB_DODGE_PAD / 4] = ours ? (u32)pad : (u32)MAILBOX;
    struct Regs in;
    fill(&in);
    in.r[0] = 0x20000; // what the flick's decision adds goes in whatever happens
    in.r[4] = (u32)pad;
    in.r[5] = held;
    call_stub(&in, dash_stub);
    say(name);
    say("\n");
    check(stub_back.r[5] == (want | 0x20000), "the held bits");
    check(stub_back.sp == stub_sp && stub_back.r[4] == in.r[4] &&
              same_regs(&in, &stub_back, 6, 11),
          "r4, r6-r11 and sp as they were");
    const int back = (want & 0x800) && absf(x) < 0.125f && absf(y) < 0.125f;
    for (int i = 0; i < 0x180 / 4; i++) {
        if (i == 0x64 / 4) {
            check(((float*)pad)[i] == (back ? 0.0f : x), "the lean across");
        } else if (i == 0x68 / 4) {
            check(((float*)pad)[i] == (back ? 1.0f : y), "the lean back");
        } else {
            check(pad[i] == 0x22220000u + i, "nothing else of the pad written");
        }
    }
}

static void dodge_case(u32 flags, int ours, u32 request, float block, float wanted, float way,
                       u32 want, const char* name) {
    static u32 flight[0x40 / 4], control[0x90 / 4];
    for (int i = 0; i < 0x40 / 4; i++) flight[i] = 0x33333300u;
    ((unsigned char*)flight)[0x28] = (unsigned char)request;
    control[0x30 / 4] = ours ? (u32)actor : (u32)other_actor;
    ((float*)control)[0x48 / 4] = wanted;
    ((float*)control)[0x80 / 4] = block;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    MAILBOX[MB_PLAYER / 4] = (u32)actor;
    MAILBOX[MB_DODGE_FLAGS / 4] = flags;
    put_f(MB_DODGE_X, &way, 1);
    struct Regs in;
    fill(&in);
    in.r[4] = (u32)control;
    in.r[5] = (u32)flight;
    call_stub(&in, dodge_stub);
    say(name);
    say("\n");
    check(stub_back.r[0] == want, "the request read");
    check(((unsigned char*)flight)[0x28] == want, "and the one kept");
    check(((unsigned char*)flight)[0x29] == 0x33, "the byte beside it untouched");
    check(stub_back.sp == stub_sp && same_regs(&in, &stub_back, 4, 11), "r4-r11 and sp as they were");
}

static void way_case(float x, float y, float z, int ours, const char* name) {
    static float control[0x90 / 4];
    const float way_x = 0.6f, way_y = -0.8f;
    control[0x50 / 4] = z;
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    put_f(MB_DODGE_X, &way_x, 1);
    put_f(MB_DODGE_Y, &way_y, 1);
    struct Regs in;
    fill(&in);
    in.r[4] = (u32)control;
    in.s[2] = x;
    in.s[1] = y;
    call_stub(&in, dodge_way_stub);
    say(name);
    say("\n");
    check(stub_back.s[2] == (ours ? way_x : x) && stub_back.s[1] == (ours ? way_y : y) &&
              stub_back.s[3] == (ours ? 0.0f : z),
          "the way");
    check(stub_back.sp == stub_sp && same_regs(&in, &stub_back, 2, 11), "r2-r11 and sp as they were");
    for (int i = 5; i < 16; i++) check(stub_back.s[i] == in.s[i], "s5-s15 as they were");
}

static void flash_case(u32 none, int has_player, int ours, u32 id, int gone, const char* name) {
    for (int i = 0; i < 0x78 / 4; i++) MAILBOX[i] = 0;
    MAILBOX[MB_PLAYER / 4] = has_player ? (u32)actor : 0;
    MAILBOX[MB_NO_FLASH / 4] = none;
    struct Regs in;
    fill(&in);
    in.r[6] = ours ? (u32)actor : (u32)other_actor;
    in.r[7] = id;
    call_stub(&in, flash_stub);
    say(name);
    say("\n");
    check(stub_back.r[7] == (gone ? 0 : id), "the flash's id");
    check(stub_skips == ((int)stub_back.r[7] <= 0), "the flags for the game's `ble`");
    check(stub_back.sp == stub_sp && same_regs(&in, &stub_back, 1, 6) &&
              same_regs(&in, &stub_back, 8, 11),
          "r1-r6, r8-r11 and sp as they were");
    for (int i = 0; i < 16; i++) check(stub_back.s[i] == in.s[i], "s0-s15 as they were");
}

void _start(void) {
    actor[0] = (u32)ACTOR_VTABLE;
    other_actor[0] = (u32)ACTOR_VTABLE;
    shot_case(0, 1, "shot: nothing armed");
    shot_case(7, 0, "shot: another owner's shot");
    shot_case(1, 1, "shot: rotate");
    shot_case(2, 1, "shot: move");
    shot_case(4, 1, "shot: no lock target");
    shot_case(3, 1, "shot: rotate and move");
    shot_case(7, 1, "shot: rotate, move, no lock target");
    shot_case(9, 1, "shot: the aim replaced");
    shot_case(8, 1, "shot: the aim flag without rotate");
    shot_case(15, 1, "shot: the aim replaced, move, no lock target");
    shot_case(15, 0, "shot: another owner's shot, everything armed");
    eye_case(0, 1, 1, 1, "eye: off");
    eye_case(1, 0, 1, 1, "eye: another camera node");
    eye_case(1, 1, 0, 1, "eye: the actor is gone");
    eye_case(1, 1, 1, 0, "eye: no player");
    eye_case(1, 1, 1, 1, "eye: on");
    keep_case(3.5f, 20.0f, 1, "keep: younger than the limit: restart");
    keep_case(20.0f, 20.0f, 2, "keep: at the limit: vanish");
    keep_case(31.0f, 20.0f, 2, "keep: older: vanish");
    keep_case(3.5f, 0.0f, 2, "keep: a zero limit: vanish (the game's own)");
    keep_case(0.0f / 0.0f * 0.0f + (float)__builtin_nanf(""), 20.0f, 2, "keep: a NaN age: vanish");
    shadow_case(1, 1, "shadow: the player's: none");
    shadow_case(1, 0, "shadow: another actor's: drawn");
    shadow_case(0, 1, "shadow: no player: drawn");
    shadow_case(0, 0, "shadow: no player, another actor: drawn");
    fov_case(0, 0, "fov: no node: the game's angle");
    fov_case(2, 0, "fov: another node: the game's angle");
    fov_case(2, 3, "fov: another node, the mailbox's values in this one: untouched");
    fov_case(1, 0, "fov: the node: angle and shape ours, rebuilt");
    fov_case(1, 1, "fov: the node with our angle: the shape ours, rebuilt");
    fov_case(1, 2, "fov: the node with our shape: the angle ours, rebuilt");
    fov_case(1, 3, "fov: the node with both: nothing changes");
    fade_case(2.0f, 1, 15.0f, 0, 1, "fade: one update short, black");
    fade_case(3.25f, 0, 30.0f, 0, 1, "fade: under two updates short, white");
    fade_case(4.0f, 1, 15.0f, 0, 1, "fade: two updates short");
    fade_case(4.5f, 1, 15.0f, 0, 0, "fade: more left: a real break");
    fade_case((float)__builtin_nanf(""), 1, 15.0f, 0, 0, "fade: the wait is done (a NaN)");
    fade_case(2.0f, 2, 15.0f, 0, 0, "fade: another colour");
    fade_case(2.0f, 1, 0.0f, 0, 0, "fade: no length");
    fade_case(2.0f, 1, 15.0f, FD_OUT, 0, "fade: a fade out next");
    fade_case(2.0f, 1, 15.0f, FD_NEXT_WAIT, 0, "fade: another command next");
    fade_case(2.0f, 1, 15.0f, FD_NO_NEXT, 0, "fade: nothing next");
    fade_case(2.0f, 1, 15.0f, FD_NO_WORK, 0, "fade: no work of a wait");
    fade_case(2.0f, 1, 15.0f, FD_NO_FADES, 0, "fade: no screen fades");
    fade_case(2.0f, 1, 15.0f, FD_NOT_WAITING, 0, "fade: not on a wait");
    fade_case(2.0f, 1, 15.0f, FD_IDLE, 0, "fade: no command");
    dash_case(0, 1, 0.5f, 0.0f, 0x2, 0x2, "dash: not asked for");
    dash_case(2, 1, 0.5f, 0.0f, 0x2, 0x2, "dash: asked for in the air");
    dash_case(1, 0, 0.5f, 0.0f, 0x2, 0x2, "dash: another pad");
    dash_case(1, 1, 0.9f, 0.1f, 0x2, 0x802, "dash: right");
    dash_case(1, 1, 0.3f, -0.6f, 0xA, 0x80A, "dash: right and forward");
    dash_case(1, 1, 0.0f, 0.0f, 0x0, 0x810, "dash: no lean: back");
    dash_case(1, 1, -0.05f, -0.12f, 0x41, 0x851, "dash: a stick at rest: back, the other bits kept");
    dash_case(1, 1, 0.2f, 0.1f, 0, 0x802, "dash: a small lean right");
    dash_case(1, 1, -0.2f, 0.1f, 0, 0x804, "dash: a small lean left");
    dash_case(1, 1, 0.1f, -0.2f, 0, 0x808, "dash: a small lean forward");
    dash_case(1, 1, 0.1f, 0.2f, 0, 0x810, "dash: a small lean back");
    dodge_case(0, 1, 0, 0.0f, 1.0f, -1.0f, 0, "dodge: not asked for");
    dodge_case(1, 1, 0, 0.0f, 1.0f, -1.0f, 0, "dodge: asked for on land");
    dodge_case(2, 0, 0, 0.0f, 1.0f, -1.0f, 0, "dodge: another flier");
    dodge_case(0, 1, 1, 0.0f, 1.0f, -1.0f, 1, "dodge: the game's own");
    dodge_case(2, 1, 1, 0.0f, 1.0f, -1.0f, 1, "dodge: the game's own first");
    dodge_case(2, 1, 0, 0.5f, 1.0f, -1.0f, 0, "dodge: the game's block still on");
    dodge_case(2, 1, 0, -0.5f, 1.0f, -1.0f, 2, "dodge: right");
    dodge_case(2, 1, 0, 0.0f, -1.0f, 1.0f, 1, "dodge: left");
    dodge_case(2, 1, 0, 0.0f, 0.0f, -1.0f, 1, "dodge: no lean, last left");
    dodge_case(2, 1, 0, 0.0f, -0.0f, 1.0f, 2, "dodge: no lean, last right");
    way_case(1.5f, -0.5f, 0.0f, 0, "dodge's way: the stick's");
    way_case(0.0f, 0.02f, 0.0f, 0, "dodge's way: a small one of the stick's");
    way_case(0.0f, 0.0f, 0.0f, 1, "dodge's way: no lean: the app's");
    way_case((float)__builtin_nanf(""), 0.0f, 0.0f, 1, "dodge's way: not a number: the app's");
    flash_case(1, 1, 1, 30012, 1, "flash: the player's: none");
    flash_case(1, 1, 0, 30012, 0, "flash: another shooter's: the game's");
    flash_case(0, 1, 1, 30012, 0, "flash: not asked: the game's");
    flash_case(1, 0, 1, 30012, 0, "flash: no player: the game's");
    flash_case(1, 1, 1, 0, 0, "flash: a weapon without one");
    flash_case(1, 1, 0, 0xFFFFFFFF, 0, "flash: another's without one");
    say(failures ? "stubs: FAILED\n" : "stubs: all checks passed\n");
    sys(1, failures ? 1 : 0, 0, 0);
    for (;;) {
    }
}
