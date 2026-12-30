/* Comanche Fix - weapon auto-aim corrections for WC3.EXE
 *
 * The game's auto-aim for the chin gun and the rockets lives at 0x4AB274-0x4AB448.
 * Each frame it takes the locked target, aims at the middle of its 3D model
 * (z + type[+0x94]), works out the pitch from the helicopter with atan2 (0x453C63)
 * and slews the gun / rocket launch angle toward it. Problems fixed here:
 *
 *  1. Rockets aim from the landing gear. For the rockets (weapon 1) the aim
 *     origin is heli z + [0x4AA348], the skid offset (-786,429 and up to
 *     -1,277,946), but rockets launch from the pylons, attachment points 15/16
 *     of cmah_bod.3do at z = -664,027. Rockets fly straight with no gravity for
 *     their first 240 ticks, so they pass over the target by that difference.
 *     Patch: use the pylon height as the origin.
 *
 *  2. Gun recoil lands on the bullet being fired. The fire code (0x4ABA90) kicks
 *     the nose by gun_pitch/64 and THEN spawns the bullet (0x4A8BEE) from the
 *     kicked pitch. When aiming down, every round leaves a little high and the
 *     error grows over a burst. Patch: spawn first, then apply the same recoil.
 *
 *  3. Optional tuning: scale the gun's bullet-drop compensation (it reads
 *     gravity from [0x4A7DD8]; we point it at a scaled copy), and choose where
 *     on the target to aim (0% = base, 50% = middle as the game does, 100% = top).
 *
 *  4. Rockets: more per pack (the mission count is scaled by per_pack/4) and
 *     more damage for the player's rockets.
 *
 *  5. Rockets: splash damage, and a hit test on every tick instead of every 4th.
 *
 *  6. Rockets: a crosshair on the HUD at the predicted impact point.
 *
 *  7. Rockets: keep firing while the trigger is held, like the gun.
 *
 *  8. Rockets: spread. In the game every rocket flies exactly the same path.
 *
 * Every patch checks the original bytes first and does nothing if they differ.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*aimfix_log_t)(const char *fmt, ...);

/* read by the naked stubs below, so not static (asm names get a leading underscore) */
int aimfix_gravity;      /* scaled copy of the game's gravity, used by the gun aim */
int aimfix_height_q16;   /* aim point on the target, 0..65536 = base..top */

#define PYLON_Z      (-664027)  /* rocket pylon attachment height, world units */
#define HELI_HEIGHT  904902     /* cmah_bod.3do height, world units (for trim in %) */

/* add ecx, target_min_z + (target_max_z - target_min_z) * height
 * replaces "add ecx, [ebx+0x94]" (ebx = the target's type record) */
__attribute__((naked)) static void aim_height_stub(void)
{
    __asm__ volatile(
        "push %eax\n\t"
        "push %edx\n\t"
        "movl 0x9c(%ebx), %eax\n\t"
        "subl 0x98(%ebx), %eax\n\t"
        "imull _aimfix_height_q16\n\t"
        "shrdl $16, %edx, %eax\n\t"
        "addl 0x98(%ebx), %eax\n\t"
        "addl %eax, %ecx\n\t"
        "pop %edx\n\t"
        "pop %eax\n\t"
        "ret");
}

static aimfix_log_t logf_;

static double ini_num(const char *ini, const char *key, double def)
{
    char buf[64], defs[64];
    snprintf(defs, sizeof defs, "%g", def);
    GetPrivateProfileStringA("Weapons", key, defs, buf, sizeof buf, ini);
    return atof(buf);
}

static void put_rel32(BYTE *at, DWORD from_next, DWORD target)
{
    DWORD rel = target - from_next;
    memcpy(at, &rel, 4);
}

static int patch(const char *what, DWORD va, const BYTE *orig, const BYTE *repl, int n)
{
    BYTE *p = (BYTE *)va;
    DWORD old;
    if (IsBadReadPtr(p, n) || memcmp(p, orig, n) != 0) {
        logf_("aim fix '%s': original code not found at 0x%08lx, skipped (different WC3.EXE?)", what, va);
        return 0;
    }
    if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("aim fix '%s': VirtualProtect failed (%lu)", what, GetLastError());
        return 0;
    }
    memcpy(p, repl, n);
    VirtualProtect(p, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, n);
    logf_("aim fix '%s': applied at 0x%08lx", what, va);
    return 1;
}

/* 1. rocket aim origin: add ecx,[edi*4+0x4AA348] -> add ecx,imm32 ; nop */
static void fix_rocket_origin(double trim_pct)
{
    static const BYTE orig[7] = { 0x03, 0x0C, 0xBD, 0x48, 0xA3, 0x4A, 0x00 };
    BYTE repl[7] = { 0x81, 0xC1, 0, 0, 0, 0, 0x90 };
    int z = PYLON_Z + (int)(trim_pct * HELI_HEIGHT / 100.0);
    memcpy(repl + 2, &z, 4);
    patch("rockets aim from pylons", 0x4AB2CE, orig, repl, 7);
    logf_("  rocket aim origin = heli z %+d (game used the gear offset, about -786429)", z);
}

/* 2. gun: fire the bullet before the recoil kick (same 58 bytes, reordered) */
static void fix_gun_recoil(void)
{
    static const BYTE orig[58] = {
        0x8B, 0x04, 0xBD, 0x80, 0x8D, 0x47, 0x00,       /* mov eax,[edi*4+478D80]  gun pitch */
        0x8B, 0x1C, 0xBD, 0x80, 0x2D, 0x47, 0x00,       /* mov ebx,[edi*4+472D80]  gun yaw   */
        0xC1, 0xF8, 0x06,                               /* sar eax,6                         */
        0xC6, 0x87, 0x80, 0x6D, 0x4A, 0x00, 0x04,       /* mov byte [edi+4A6D80],4           */
        0xC1, 0xFB, 0x0B,                               /* sar ebx,11                        */
        0xC6, 0x87, 0x02, 0xA8, 0x4A, 0x00, 0x01,       /* mov byte [edi+4AA802],1           */
        0x01, 0x1C, 0xBD, 0x80, 0x8D, 0x48, 0x00,       /* add [edi*4+488D80],ebx  yaw kick  */
        0x29, 0x04, 0xBD, 0x80, 0x0D, 0x48, 0x00,       /* sub [edi*4+480D80],eax  nose kick */
        0xE8, 0x29, 0xD1, 0xFF, 0xFF,                   /* call 4A8BEE             spawn     */
        0xE9, 0x73, 0x02, 0x00, 0x00                    /* jmp 4ABD3D                        */
    };
    const DWORD base = 0x4ABA90;
    BYTE repl[58];
    repl[0] = 0xE8;                                     /* call 4A8BEE first */
    put_rel32(repl + 1, base + 5, 0x4A8BEE);
    memcpy(repl + 5, orig, 48);                         /* then the recoil, unchanged */
    repl[53] = 0xE9;                                    /* jmp 4ABD3D */
    put_rel32(repl + 54, base + 58, 0x4ABD3D);
    patch("gun recoil after the shot", base, orig, repl, 58);
}

/* 3a. gun drop compensation: imul dword [4A7DD8] -> imul dword [aimfix_gravity] */
static void fix_gun_drop(double pct)
{
    static const BYTE orig[6] = { 0xF7, 0x2D, 0xD8, 0x7D, 0x4A, 0x00 };
    BYTE repl[6] = { 0xF7, 0x2D, 0, 0, 0, 0 };
    DWORD addr = (DWORD)(UINT_PTR)&aimfix_gravity;
    aimfix_gravity = (int)(*(volatile int *)0x4A7DD8 * pct / 100.0);
    memcpy(repl + 2, &addr, 4);
    if (patch("gun drop compensation", 0x4AB2EF, orig, repl, 6))
        logf_("  gravity used for gun aim = %d (game %d, %g%%)", aimfix_gravity, *(volatile int *)0x4A7DD8, pct);
}

/* 3b. aim point height: add ecx,[ebx+94h] -> call aim_height_stub ; nop */
static void fix_aim_height(double pct)
{
    static const BYTE orig[6] = { 0x03, 0x8B, 0x94, 0x00, 0x00, 0x00 };
    BYTE repl[6] = { 0xE8, 0, 0, 0, 0, 0x90 };
    aimfix_height_q16 = (int)(pct / 100.0 * 65536.0);
    put_rel32(repl + 1, 0x4AB31C + 5, (DWORD)(UINT_PTR)aim_height_stub);
    patch("aim point height", 0x4AB31C, orig, repl, 6);
}

/* ---------------- rockets: count per pack and damage ---------------- */
/* The rocket count comes from each mission file ("32 ;Rockets" = 8 packs of 4).
 * It is read in two places: the mission loader (0x436ABB, stores [0x42E1D4])
 * and the loadout menu (0x4BC3C3, stores [0x4BC319]/[0x4BC318], which the game
 * later copies into [0x42E1D4]). Both reads are scaled by per_pack/4.
 * The loadout screen then fills the hardpoints one rack at a time until it reaches
 * that count or runs out of hardpoints, and its + / - buttons add or remove one
 * rack. The rack size (4) is hardcoded in all three, so it is patched as well.
 * Pad resupply (0x4AC604) refills up to [0x42E1D4], so it follows automatically. */
int aimfix_rockets_per_pack;   /* read by the stubs */
int aimfix_rocket_damage_pct;

__attribute__((naked)) static void rocket_count_mission_stub(void)
{   /* replaces: mov [0x42E1D4],eax */
    __asm__ volatile(
        "imull _aimfix_rockets_per_pack, %eax\n\t"
        "addl $3, %eax\n\t"
        "shrl $2, %eax\n\t"
        "cmpl $255, %eax\n\t"
        "jbe 1f\n\t"
        "movl $255, %eax\n"
        "1:\n\t"
        "movl %eax, 0x42E1D4\n\t"
        "ret");
}

__attribute__((naked)) static void rocket_count_menu_stub(void)
{   /* replaces: mov [0x4BC319],al ; the next instruction stores al to [0x4BC318] */
    __asm__ volatile(
        "movzbl %al, %eax\n\t"
        "imull _aimfix_rockets_per_pack, %eax\n\t"
        "addl $3, %eax\n\t"
        "shrl $2, %eax\n\t"
        "cmpl $255, %eax\n\t"
        "jbe 1f\n\t"
        "movl $255, %eax\n"
        "1:\n\t"
        "movb %al, 0x4BC319\n\t"
        "ret");
}

/* In the rocket spawn (0x4A8DF9), the rocket's damage is copied from its type's
 * "hit points" (ROCKET.AI: 15; a hit subtracts it from the target, 0x4AA13F).
 * Replaces: mov ecx,[ebx+0xA0]. esi = shooter; slots 0-9 are the player
 * helicopters (the game's own convention), so enemy rockets stay as they were. */
__attribute__((naked)) static void rocket_damage_stub(void)
{
    __asm__ volatile(
        "movl 0xA0(%ebx), %ecx\n\t"
        "cmpl $10, %esi\n\t"
        "jae 1f\n\t"
        "push %eax\n\t"
        "push %edx\n\t"
        "movl %ecx, %eax\n\t"
        "imull _aimfix_rocket_damage_pct\n\t"
        "movl $100, %ecx\n\t"
        "idivl %ecx\n\t"
        "movl %eax, %ecx\n\t"
        "pop %edx\n\t"
        "pop %eax\n"
        "1:\n\t"
        "ret");
}

static void fix_rocket_count(int per_pack)
{
    static const BYTE orig_mis[5]  = { 0xA3, 0xD4, 0xE1, 0x42, 0x00 };
    static const BYTE orig_menu[5] = { 0xA2, 0x19, 0xC3, 0x4B, 0x00 };
    BYTE repl[5] = { 0xE8 };
    aimfix_rockets_per_pack = per_pack;
    put_rel32(repl + 1, 0x436ABB + 5, (DWORD)(UINT_PTR)rocket_count_mission_stub);
    patch("rockets per pack (mission)", 0x436ABB, orig_mis, repl, 5);
    put_rel32(repl + 1, 0x4BC3C3 + 5, (DWORD)(UINT_PTR)rocket_count_menu_stub);
    patch("rockets per pack (loadout menu)", 0x4BC3C3, orig_menu, repl, 5);
    static const struct { const char *what; DWORD va; int sign; } rack[3] = {
        { "rockets per rack (loadout fill)", 0x4BDFF8,  1 },   /* mov eax,4  */
        { "rockets per rack (+ button)",     0x4BDDE3,  1 },   /* mov eax,4  */
        { "rockets per rack (- button)",     0x4BDDEF, -1 },   /* mov eax,-4 */
    };
    for (int i = 0; i < 3; ++i) {
        BYTE o[5] = { 0xB8 }, r[5] = { 0xB8 };
        int was = 4 * rack[i].sign, now = per_pack * rack[i].sign;
        memcpy(o + 1, &was, 4);
        memcpy(r + 1, &now, 4);
        patch(rack[i].what, rack[i].va, o, r, 5);
    }
    logf_("  rockets per pack = %d (game 4): a 32-rocket mission now has %d", per_pack, (32 * per_pack + 3) / 4);
}

static void fix_rocket_damage(int pct)
{
    static const BYTE orig[6] = { 0x8B, 0x8B, 0xA0, 0x00, 0x00, 0x00 };
    BYTE repl[6] = { 0xE8, 0, 0, 0, 0, 0x90 };
    aimfix_rocket_damage_pct = pct;
    put_rel32(repl + 1, 0x4A8EB2 + 5, (DWORD)(UINT_PTR)rocket_damage_stub);
    if (patch("player rocket damage", 0x4A8EB2, orig, repl, 6))
        logf_("  player rocket damage = %d%% (15 -> %d per hit)", pct, 15 * pct / 100);
}

/* ---------------- rockets: splash damage and hit checks ---------------- */
/* The rocket move routine (0x4A9AB5) damages only the object a rocket touches; on
 * the ground it just shows an explosion. It also tests for a hit only every 4th
 * tick, at one point, while a rocket covers up to ~5.2M units in 4 ticks, more
 * than the length of a tank, so it could skip through a target.
 * Both changes apply only to rockets fired from slots 0-9 (players). */
#define G_INT(a, i)   (((volatile int *)(a))[i])
#define OBJ_SLOTS     2048
#define OBJ_X         0x43F2E0
#define OBJ_Y         0x4412E0
#define OBJ_Z         0x4432E0
#define OBJ_TYPE      0x43D2E0
#define OBJ_FLAGS     0x4452E0     /* byte: 1 = in use, 2 = collidable */
#define OBJ_HEALTH    0x46CD80     /* for a projectile: its damage */
#define OBJ_VX        0x496D80
#define OBJ_VY        0x498D80
#define OBJ_VZ        0x49AD80
#define OBJ_OWNER     0x49ED80
#define UNITS_PER_M   262144       /* 1 m, judged from the vehicle models */

static int splash_radius;          /* world units */

static int ground_z(int x, int y)  /* same lookup as 0x4A9C64 */
{
    DWORD col = (((DWORD)x + 0x40000) >> 17) & 0xFFC;
    DWORD row = (((DWORD)y + 0x40000) >> 7) & 0x3FF000;
    return (int)((*(volatile DWORD *)(*(volatile DWORD *)0x4291C4 + row + col) & 0xFFFFFF00u) >> 3);
}

static DWORD isqrt64(unsigned long long v)
{
    DWORD r = 0;
    for (DWORD b = 0x80000000u; b; b >>= 1) {
        unsigned long long t = r | b;
        if (t * t <= v) r |= b;
    }
    return r;
}

/* 0x4AA0AB: damage object esi by the "health" of projectile edi, credit its owner,
 * and leave the projectile alone */
static void game_damage(int rocket, int target)
{
    __asm__ volatile(
        "pushal\n\t"
        "movl %0, %%edi\n\t"
        "movl %1, %%esi\n\t"
        "movl $0x4AA0AB, %%eax\n\t"
        "call *%%eax\n\t"
        "popal"
        : : "c"(rocket), "d"(target) : "memory", "cc");
}

/* direct = object already hit by the rocket itself, or -1 for a ground hit.
 * Integer maths only: the game keeps MMX state in the FPU registers. */
__attribute__((used, force_align_arg_pointer))
void __cdecl aimfix_splash(int rocket, int direct)
{
    if ((DWORD)G_INT(OBJ_OWNER, rocket) >= 10) return;
    int x = G_INT(OBJ_X, rocket), y = G_INT(OBJ_Y, rocket), z = G_INT(OBJ_Z, rocket);
    if (direct < 0) {
        /* the stored position is from the tick before the impact: walk to the ground */
        int vx = G_INT(OBJ_VX, rocket) / 8, vy = G_INT(OBJ_VY, rocket) / 8, vz = G_INT(OBJ_VZ, rocket) / 8;
        for (int i = 0; i < 8 && z > ground_z(x, y); ++i) { x += vx; y += vy; z += vz; }
        z = ground_z(x, y);
    }
    int full = G_INT(OBJ_HEALTH, rocket);
    for (int t = 10; t < OBJ_SLOTS; ++t) {              /* never the player helicopters */
        if ((((volatile BYTE *)OBJ_FLAGS)[t] & 3) != 3 || t == rocket || t == direct) continue;
        const int *type = (const int *)G_INT(OBJ_TYPE, t);
        if (!type || G_INT(OBJ_HEALTH, t) <= 0) continue;

        /* distance from the blast to the target's hit cylinder */
        long long reach = (long long)splash_radius + type[0x90 / 4];
        long long dx = (long long)G_INT(OBJ_X, t) - x, dy = (long long)G_INT(OBJ_Y, t) - y;
        if (dx > reach || dx < -reach || dy > reach || dy < -reach) continue;
        long long lo = (long long)G_INT(OBJ_Z, t) + type[0x98 / 4], hi = (long long)G_INT(OBJ_Z, t) + type[0x9C / 4];
        long long dz = z < lo ? lo - z : z > hi ? z - hi : 0;
        if (dz >= splash_radius) continue;
        long long flat = (long long)isqrt64((unsigned long long)(dx * dx + dy * dy)) - type[0x90 / 4];
        if (flat < 0) flat = 0;
        if (flat >= splash_radius) continue;
        int dist = (int)isqrt64((unsigned long long)(flat * flat + dz * dz));
        if (dist >= splash_radius) continue;

        /* full damage when touching, falling to zero at the edge (/256 avoids 64-bit division) */
        int dmg = full * ((splash_radius - dist) >> 8) / (splash_radius >> 8);
        if (dmg < 1) continue;
        G_INT(OBJ_HEALTH, rocket) = dmg;
        game_damage(rocket, t);
    }
    G_INT(OBJ_HEALTH, rocket) = full;
}

__attribute__((naked)) static void splash_ground_stub(void)
{   /* replaces "call 4AA0BA" (remove the rocket). edi = rocket */
    __asm__ volatile(
        "pushal\n\t"
        "pushl $-1\n\t"
        "pushl %edi\n\t"
        "call _aimfix_splash\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "pushl $0x4AA0BA\n\t"
        "ret");
}

__attribute__((naked)) static void splash_direct_stub(void)
{   /* replaces "jmp 4AA0FD" (damage esi, remove the rocket). edi = rocket */
    __asm__ volatile(
        "pushal\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "call _aimfix_splash\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "pushl $0x4AA0FD\n\t"
        "ret");
}

/* Taken on the 3 of 4 ticks where the game skips the hit test. eax = age in ticks.
 * The first 3 ticks stay skipped: the rocket is not in the sorted object list yet. */
__attribute__((naked)) static void rocket_hit_check_stub(void)
{
    __asm__ volatile(
        "cmpl $4, %eax\n\t"
        "jb 1f\n\t"
        "cmpl $10, 0x49ED80(,%edi,4)\n\t"
        "jae 1f\n\t"
        "movl $0x44FCCD, %eax\n\t"
        "call *%eax\n\t"                    /* CF = hit, esi = what */
        "jae 1f\n\t"
        "cmpl %esi, 0x49ED80(,%edi,4)\n\t"  /* not the shooter */
        "je 1f\n\t"
        "pushl $0x4A9AEC\n\t"               /* the game's own direct hit code */
        "ret\n"
        "1:\n\t"
        "pushl $0x4A9C3A\n\t"               /* move on as before */
        "ret");
}

static void fix_rocket_splash(double metres)
{
    static const BYTE orig_ground[5] = { 0xE8, 0x0E, 0x04, 0x00, 0x00 };
    static const BYTE orig_direct[5] = { 0xE9, 0xCD, 0x05, 0x00, 0x00 };
    BYTE repl[5];
    splash_radius = (int)(metres * UNITS_PER_M);
    repl[0] = 0xE8;
    put_rel32(repl + 1, 0x4A9CA7 + 5, (DWORD)(UINT_PTR)splash_ground_stub);
    patch("rocket splash (ground hit)", 0x4A9CA7, orig_ground, repl, 5);
    repl[0] = 0xE9;
    put_rel32(repl + 1, 0x4A9B2B + 5, (DWORD)(UINT_PTR)splash_direct_stub);
    patch("rocket splash (direct hit)", 0x4A9B2B, orig_direct, repl, 5);
    logf_("  player rocket splash radius = %g m", metres);
}

static void fix_rocket_hit_check(void)
{
    static const BYTE orig[6] = { 0x0F, 0x85, 0x6B, 0x01, 0x00, 0x00 };   /* jne 4A9C3A */
    BYTE repl[6] = { 0x0F, 0x85 };
    put_rel32(repl + 2, 0x4A9AC9 + 6, (DWORD)(UINT_PTR)rocket_hit_check_stub);
    patch("rocket hit check every tick", 0x4A9AC9, orig, repl, 6);
}

/* ---------------- rockets: impact crosshair on the HUD ---------------- */
/* The game's rocket symbol (0x4B09FE) only shows where the pods point. A rocket
 * also keeps the helicopter's velocity, starts from the pylons and has its thrust
 * direction cut down to 512 steps per turn. This flies a rocket ahead of time by
 * the same integer rules as the game (spawn 0x4A8DF9, move 0x4A9AB5) and marks
 * where it would hit the ground or an object. Integer maths only, as above. */
#define OBJ_PITCH     0x480D80
#define OBJ_YAW       0x47ED80
#define POD_PITCH     0x476D80
#define OBJ_REACH     0x445AE0     /* half size of the coarse hit box */
#define ROCKETS_LEFT  0x4A3D80     /* bytes, per slot */
#define SIN_TAB       0x4531B0
#define COS_TAB       0x4533B0
#define CAMERA        0x41BE34     /* x, y, z */
#define TYPE_ADDR(i)  (0x42E204 + ((i) << 8))
#define ROCKET_REACH  0xAAAA8      /* the rocket's own OBJ_REACH, set by its spawn */
#define ROCKET_LIFE   900          /* ticks */
#define COCKPIT_DIST  (8 * UNITS_PER_M)   /* cockpit camera: ~3 m from the origin, outside views: 17 m+ */

static int mulq31(int a, int b) { return (int)(((long long)a * b) >> 32) * 2; }

static int iabs(int v) { return v < 0 ? -v : v; }

/* 0x428B71: attachment point 'index' of object 'obj' -> offset from its origin */
static void attachment(int obj, int index, int out[3])
{
    int model = *(volatile int *)(G_INT(OBJ_TYPE, obj) + 0x30);
    int regs[3] = { obj, index, model };
    __asm__ volatile(
        "pushal\n\t"
        "pushl %1\n\t"
        "movl (%0), %%edi\n\t"
        "movl 8(%0), %%esi\n\t"
        "movl 4(%0), %%eax\n\t"
        "movl $0x428B71, %%ebx\n\t"
        "call *%%ebx\n\t"
        "popl %%edx\n\t"
        "movl %%eax, (%%edx)\n\t"
        "movl %%ebx, 4(%%edx)\n\t"
        "movl %%ecx, 8(%%edx)\n\t"
        "popal"
        : : "a"(regs), "d"(out) : "memory", "cc");
}

/* the game's hit test (0x44FDA0) for a rocket at p against object t */
static int rocket_touches(const int p[3], int t)
{
    const int *type = (const int *)G_INT(OBJ_TYPE, t);
    const int *rocket = (const int *)TYPE_ADDR(5);
    int box = G_INT(OBJ_REACH, t) + ROCKET_REACH;
    int dx = iabs(G_INT(OBJ_X, t) - p[0]), dy = iabs(G_INT(OBJ_Y, t) - p[1]);
    int dz = p[2] - G_INT(OBJ_Z, t);
    if (dx >= box || dy >= box || iabs(dz) >= box) return 0;
    int hi = dx > dy ? dx : dy, lo = dx > dy ? dy : dx;
    if (hi + (lo >> 4) * 5 > type[0x90 / 4] + rocket[0x90 / 4]) return 0;
    return dz >= 0 ? dz + rocket[0x98 / 4] <= type[0x9C / 4]
                   : dz + rocket[0x9C / 4] >= type[0x98 / 4];
}

/* Where would a rocket fired now by 'slot' from 'start' hit? 0 = nowhere in range */
int aimfix_rocket_impact(int slot, const int start[3], int hit[3])
{
    static int path[ROCKET_LIFE + 2][3];     /* path[n] = position after n ticks */
    int p[3] = { start[0], start[1], start[2] }, lo[3], hi[3];
    int v[3] = { G_INT(OBJ_VX, slot), G_INT(OBJ_VY, slot), G_INT(OBJ_VZ, slot) };
    DWORD pitch = (DWORD)(G_INT(OBJ_PITCH, slot) + G_INT(POD_PITCH, slot)) >> 23;
    DWORD yaw = (DWORD)G_INT(OBJ_YAW, slot) >> 23;
    int flat = -mulq31(0xC000, G_INT(COS_TAB, pitch));
    int push[3] = { mulq31(flat, G_INT(SIN_TAB, yaw)), mulq31(flat, G_INT(COS_TAB, yaw)),
                    mulq31(0xC000, G_INT(SIN_TAB, pitch)) };
    int drop = *(volatile int *)0x4A7DD8 * 8;
    int ticks, ground = 0;

    memcpy(path[0], p, sizeof p);
    memcpy(lo, p, sizeof p);
    memcpy(hi, p, sizeof p);
    for (ticks = 1; ticks <= ROCKET_LIFE; ++ticks) {
        if ((ticks & 3) == 0) {
            for (int i = 0; i < 3; ++i) {
                if (ticks <= 120) v[i] += push[i];
                if (i == 2 && ticks >= 240) v[i] += drop;
                v[i] -= v[i] >> 7;
            }
        }
        int n[3] = { p[0] + v[0], p[1] + v[1], p[2] + v[2] };
        if (ground_z(n[0], n[1]) >= n[2]) { ground = 1; break; }
        if (n[2] > 0x7FFFFFF) n[2] = 0x7FFFFFF;
        memcpy(p, n, sizeof p);
        memcpy(path[ticks], p, sizeof p);
        for (int i = 0; i < 3; ++i) {
            if (p[i] < lo[i]) lo[i] = p[i];
            if (p[i] > hi[i]) hi[i] = p[i];
        }
    }

    /* first object on the way; the game tests before each move, from tick 4 on */
    int last = ground ? ticks - 1 : ROCKET_LIFE - 1, object = 0;
    for (int t = 0; t < OBJ_SLOTS; ++t) {
        if ((((volatile BYTE *)OBJ_FLAGS)[t] & 3) != 3 || t == slot) continue;
        int type = G_INT(OBJ_TYPE, t), box = G_INT(OBJ_REACH, t) + ROCKET_REACH;
        if (!type || type == TYPE_ADDR(1) || (type >= TYPE_ADDR(5) && type <= TYPE_ADDR(7)))
            continue;                        /* rounds and missiles in flight */
        if (G_INT(OBJ_X, t) < lo[0] - box || G_INT(OBJ_X, t) > hi[0] + box ||
            G_INT(OBJ_Y, t) < lo[1] - box || G_INT(OBJ_Y, t) > hi[1] + box ||
            G_INT(OBJ_Z, t) < lo[2] - box || G_INT(OBJ_Z, t) > hi[2] + box) continue;
        for (int n = 3; n <= last; ++n) {
            if (!rocket_touches(path[n], t)) continue;
            last = n - 1;                    /* only something nearer can replace it */
            object = 1;
            memcpy(hit, path[n], sizeof p);
            break;
        }
    }
    if (object) return 2;
    if (!ground) return 0;
    for (int i = 0; i < 8 && p[2] > ground_z(p[0], p[1]); ++i)
        for (int k = 0; k < 3; ++k) p[k] += v[k] / 8;
    hit[0] = p[0];
    hit[1] = p[1];
    hit[2] = ground_z(p[0], p[1]);
    return 1;
}

/* world point -> screen pixel, by the HUD's own projection (0x42CA84) */
static int to_screen(const int w[3], int *sx, int *sy)
{
    const volatile int *cam = (const volatile int *)CAMERA;
    int s = *(volatile int *)0x4298EA, c = *(volatile int *)0x4298EE;
    int depth = mulq31((cam[0] - w[0]) >> 1, s) * 2 + mulq31((cam[1] - w[1]) >> 1, c) * 2;
    if (depth < 4 * UNITS_PER_M) return 0;   /* behind, or so close that its idiv could overflow */
    BYTE behind;
    for (int i = 0; i < 3; ++i) ((volatile int *)0x42CA60)[i] = w[i];
    __asm__ volatile(
        "pushal\n\t"
        "movl $0x42CA84, %%eax\n\t"
        "call *%%eax\n\t"
        "popal\n\t"
        "setc %0"
        : "=q"(behind) : : "memory", "cc");
    *sx = *(volatile int *)0x42CA78 >> 8;
    *sy = *(volatile int *)0x42CA7C >> 8;
    return !behind;
}

/* the HUD's own clipped lines: 0x451F3A across (y1), 0x451E37 down (x1), colour in cl */
static void hud_line(int x1, int y1, int x2, int y2)
{
    volatile int *r = (volatile int *)0x45185C;
    DWORD fn = y1 == y2 ? 0x451F3A : 0x451E37;
    r[0] = x1; r[1] = y1; r[2] = x2; r[3] = y2;
    __asm__ volatile(
        "pushal\n\t"
        "movb 0x4AEE55, %%cl\n\t"
        "call *%%eax\n\t"
        "popal"
        : : "a"(fn) : "memory", "cc");
}

__attribute__((used, force_align_arg_pointer))
void __cdecl aimfix_crosshair(void)
{
    DWORD slot = *(volatile DWORD *)0x4A7D8C;           /* whose HUD is being drawn */
    if (slot >= 10 || !((volatile BYTE *)ROCKETS_LEFT)[slot]) return;
    const volatile int *cam = (const volatile int *)CAMERA;
    int pos[3] = { G_INT(OBJ_X, slot), G_INT(OBJ_Y, slot), G_INT(OBJ_Z, slot) };
    for (int i = 0; i < 3; ++i)
        if (iabs(cam[i] - pos[i]) > COCKPIT_DIST) return;   /* outside view */

    /* 0x428B71 leaves its matrix (0x42443C-0x424450) and scale (0x424464) behind */
    int saved[6], scale = *(volatile int *)0x424464, left[3], right[3], hit[3], x, y;
    for (int i = 0; i < 6; ++i) saved[i] = G_INT(0x42443C, i);
    attachment(slot, 15, left);
    attachment(slot, 16, right);
    for (int i = 0; i < 6; ++i) G_INT(0x42443C, i) = saved[i];
    *(volatile int *)0x424464 = scale;

    for (int i = 0; i < 3; ++i) pos[i] += (left[i] + right[i]) / 2;
    if (!aimfix_rocket_impact(slot, pos, hit) || !to_screen(hit, &x, &y)) return;

    int w = *(volatile int *)0x45188C, arm = w / 64, gap = w / 200;
    if (arm < 6) arm = 6;
    if (gap < 2) gap = 2;
    hud_line(x - arm, y, x - gap, y);
    hud_line(x + gap, y, x + arm, y);
    hud_line(x, y - arm, x, y - gap);
    hud_line(x, y + gap, x, y + arm);
    hud_line(x, y, x, y);
}

__attribute__((naked)) static void crosshair_stub(void)
{   /* replaces the last "call 451E37" of the rocket symbol; a ret follows */
    __asm__ volatile(
        "movl $0x451E37, %eax\n\t"
        "call *%eax\n\t"
        "pushal\n\t"
        "call _aimfix_crosshair\n\t"
        "popal\n\t"
        "ret");
}

static void fix_rocket_crosshair(void)
{
    static const BYTE orig[5] = { 0xE8, 0x60, 0x13, 0xFA, 0xFF };
    BYTE repl[5] = { 0xE8 };
    put_rel32(repl + 1, 0x4B0AD2 + 5, (DWORD)(UINT_PTR)crosshair_stub);
    patch("rocket impact crosshair", 0x4B0AD2, orig, repl, 5);
}

/* ---------------- rockets: automatic fire ---------------- */
/* The game keeps two trigger signals per helicopter: a count of presses (low 4 bits
 * of [slot*8+0x46ED84]) and a "fire button is down" bit (0x80 of [slot*8+0x46ED86]).
 * The gun uses both, every other weapon only the count. At 0x4ABAD4 the game gives up
 * when the count is 0; for rockets we look at the held bit there too.
 * The fire code runs every 4th tick, and a tick is 16 ms at normal speed. The trigger
 * state is refreshed every 12 ticks, so the second rocket waits at least 16: a quick
 * click still fires one. Everything here comes from the game's own per-player state,
 * so it is the same on every PC in a network game where all have the mod. */
#define TICK          0x449B14
#define TICKS_PER_S   62.5
#define FIRST_GAP     16
#define PLAYER_COUNT  0x40EB48
#define PLAYER_SLOTS  0x4A7D94     /* object slot of each human player */
#define BAY_DOORS     0x490D80
#define DOORS_OPEN    0x40000000

int aimfix_rocket_gap;             /* ticks between rockets while the trigger is held */

int fire_button_live(void);        /* winmm_proxy.c: is the fire button down right now? */

/* No new press, but the trigger is held according to the game's own state */
static int rocket_auto_packets(DWORD slot, int presses, DWORD *next)
{
    DWORD now = *(volatile DWORD *)TICK;
    int first = aimfix_rocket_gap > FIRST_GAP ? aimfix_rocket_gap : FIRST_GAP;
    if (presses) {                           /* the game fires this one itself */
        *next = now + first;
        return 0;
    }
    if (!(((volatile BYTE *)0x46ED86)[slot * 8] & 0x80)) return 0;
    if (!((volatile BYTE *)ROCKETS_LEFT)[slot]) return 0;
    if ((DWORD)G_INT(BAY_DOORS, slot) < DOORS_OPEN) return 0;
    int players = *(volatile int *)PLAYER_COUNT, human = 0;
    for (int i = 0; i < players && i < 10; ++i)
        if ((DWORD)G_INT(PLAYER_SLOTS, i) == slot) human = 1;
    if (!human) return 0;
    /* a longer wait than possible = left over from before the tick counter restarted */
    int wait = (int)(*next - now);
    if (wait > 0 && wait <= first) return 0;
    /* count from when this one was due, not from now: the fire code only runs every 4th
     * tick, so a gap of 6 comes out as 8, 4, 8, 4... and the average rate is right */
    *next = (wait <= 0 && -wait < aimfix_rocket_gap ? *next : now) + aimfix_rocket_gap;
    return 1;
}

/* ---- the fire button, read directly (rockets and gun) ---- */
/* The trigger state above is ~0.2 s old even in single player, because it goes through
 * the network packet queue. So in single player the button is read directly, and the
 * same press is thrown away when it arrives through the queue a moment later.
 * The mission recorder stores the packets, so what was decided on each tick is kept
 * here for the replay (until the game is closed; saved replays lack it).
 * Decisions: 0 = carry on as the game would, 1 = fire, 2 = don't fire. */
#define REPLAY_MODE   0x4B7F80     /* byte: 1 = recording, 2 = replaying */
#define LATE_PACKETS  48           /* ticks within which the queue has caught up */
#define GUN_GAP       8            /* ticks between rounds, as in the game */

static BYTE  decided[25000];       /* the recorder is full after ~99,000 ticks */
static DWORD last_live = 0x80000000u, last_now;
static int   bay_was_open, gun_click;

static int solo_player(DWORD slot)
{
    return *(volatile int *)PLAYER_COUNT == 1 && slot == *(volatile DWORD *)0x4A7D90;
}

static int replaying(void) { return *(volatile BYTE *)REPLAY_MODE & 2; }

/* what was decided on this tick when the mission was recorded, or -1 */
static int recorded(DWORD now)
{
    DWORD idx = now >> 2;
    return idx < sizeof decided && decided[idx] ? decided[idx] - 1 : -1;
}

static int record(DWORD now, int act)
{
    DWORD idx = now >> 2;
    if (idx < sizeof decided) decided[idx] = (BYTE)(act + 1);
    return act;
}

static void drop_presses(DWORD slot) { ((volatile BYTE *)0x46ED84)[slot * 8] &= 0xF0; }

/* 1 = button held, 2 = just clicked */
static int live_trigger(DWORD now, int weapon)
{
    if (now < last_now) {                    /* new mission */
        memset(decided, 0, sizeof decided);
        last_live = now - 0x80000000u;
        bay_was_open = gun_click = 0;
    }
    last_now = now;
    if (*(volatile BYTE *)0x449B40 || *(volatile BYTE *)0x4BE602) return 0;   /* game ignores input */
    if ((*(volatile BYTE *)0x4ACD22 & 7) != weapon) return 0;   /* another weapon is on its way */
    int live = fire_button_live();
    if (live) last_live = now;
    return live;
}

__attribute__((used, force_align_arg_pointer))
int __cdecl aimfix_rocket_auto(DWORD slot, int weapon, int presses)
{
    static DWORD next[10];
    if (weapon != 1 || slot >= 10) return 0;
    if (!solo_player(slot)) return rocket_auto_packets(slot, presses, &next[slot]);

    DWORD now = *(volatile DWORD *)TICK;
    int act;
    if (replaying()) {
        act = recorded(now);
        if (act < 0) act = rocket_auto_packets(slot, presses, &next[slot]);
        if (act) drop_presses(slot);
        return act;
    }
    int live = live_trigger(now, weapon);
    int open = (DWORD)G_INT(BAY_DOORS, slot) >= DOORS_OPEN;
    int queued = presses && !bay_was_open;   /* pressed while the doors were still opening */
    bay_was_open = open;

    if (!open || queued || now - last_live > LATE_PACKETS) {
        act = rocket_auto_packets(slot, presses, &next[slot]);
        if (queued && live) next[slot] = now + aimfix_rocket_gap;
    } else {
        int wait = (int)(next[slot] - now);
        act = presses ? 2 : 0;
        if (live && ((volatile BYTE *)ROCKETS_LEFT)[slot] &&
            ((live & 2) || wait <= 0 || wait > FIRST_GAP + aimfix_rocket_gap)) {
            next[slot] = (wait <= 0 && -wait < aimfix_rocket_gap ? next[slot] : now) + aimfix_rocket_gap;
            act = 1;
        }
        if (act) drop_presses(slot);
    }
    return record(now, act);
}

/* The gun also fires only on ticks divisible by 8, which can add another 128 ms. Here
 * it fires at once and then keeps the same 8 ticks between rounds. */
__attribute__((used, force_align_arg_pointer))
int __cdecl aimfix_gun_trigger(DWORD slot)
{
    static DWORD next;
    if (slot >= 10 || !solo_player(slot)) return 0;
    DWORD now = *(volatile DWORD *)TICK;
    int act;
    if (replaying()) {
        act = recorded(now);
        if (act < 0) act = 0;
    } else {
        int live = live_trigger(now, 0), wait = (int)(next - now);
        if (live & 2) gun_click = 1;         /* keep it if the last round was just fired */
        if (now - last_live > LATE_PACKETS) {
            act = 0;                         /* e.g. fired with a joystick */
            gun_click = 0;
        } else if ((live || gun_click) && (wait <= 0 || wait > GUN_GAP)) {
            act = 1;
            gun_click = 0;
            next = now + GUN_GAP;
        } else {
            act = 2;
        }
        record(now, act);
    }
    if (act) drop_presses(slot);
    return act;
}

__attribute__((naked)) static void gun_trigger_stub(void)
{   /* replaces "test [449B14],7 / jne 4ABD3D". edi = slot */
    __asm__ volatile(
        "pushal\n\t"
        "pushl %edi\n\t"
        "call _aimfix_gun_trigger\n\t"
        "addl $4, %esp\n\t"
        "cmpl $1, %eax\n\t"
        "popal\n\t"
        "je 2f\n\t"
        "ja 1f\n\t"
        "testl $7, 0x449B14\n\t"
        "jne 1f\n\t"
        "pushl $0x4ABA0C\n\t"               /* look at the game's trigger state, as before */
        "ret\n"
        "1:\n\t"
        "pushl $0x4ABD3D\n\t"               /* not now */
        "ret\n"
        "2:\n\t"
        "pushl $0x4ABA24\n\t"               /* fire */
        "ret");
}

static void fix_gun_delay(void)
{
    static const BYTE orig[16] = { 0xF7, 0x05, 0x14, 0x9B, 0x44, 0x00, 0x07, 0x00, 0x00, 0x00,
                                   0x0F, 0x85, 0x31, 0x03, 0x00, 0x00 };
    BYTE repl[16];
    memset(repl, 0x90, sizeof repl);
    repl[0] = 0xE9;
    put_rel32(repl + 1, 0x4AB9FC + 5, (DWORD)(UINT_PTR)gun_trigger_stub);
    patch("gun fires without delay", 0x4AB9FC, orig, repl, 16);
}

__attribute__((naked)) static void rocket_auto_stub(void)
{   /* replaces "je 4ABD3D". edi = slot, al = weapon, dl & 15 = presses */
    __asm__ volatile(
        "pushal\n\t"
        "andl $15, %edx\n\t"
        "movzbl %al, %eax\n\t"
        "pushl %edx\n\t"
        "pushl %eax\n\t"
        "pushl %edi\n\t"
        "call _aimfix_rocket_auto\n\t"
        "addl $12, %esp\n\t"
        "cmpl $1, %eax\n\t"
        "popal\n\t"
        "je 2f\n\t"
        "ja 1f\n\t"
        "testb $15, %dl\n\t"
        "je 1f\n\t"
        "pushl $0x4ABADA\n\t"               /* use up one press and fire, as before */
        "ret\n"
        "1:\n\t"
        "pushl $0x4ABD3D\n\t"               /* nothing to fire, as before */
        "ret\n"
        "2:\n\t"
        "pushl $0x4ABAED\n\t"               /* fire without using up a press */
        "ret");
}

static void fix_rocket_auto(double per_second)
{
    static const BYTE orig[6] = { 0x0F, 0x84, 0x63, 0x02, 0x00, 0x00 };   /* je 4ABD3D */
    BYTE repl[6] = { 0xE9, 0, 0, 0, 0, 0x90 };
    aimfix_rocket_gap = (int)(TICKS_PER_S / per_second + 0.5);
    if (aimfix_rocket_gap < 4) aimfix_rocket_gap = 4;
    put_rel32(repl + 1, 0x4ABAD4 + 5, (DWORD)(UINT_PTR)rocket_auto_stub);
    if (patch("rocket automatic fire", 0x4ABAD4, orig, repl, 6))
        logf_("  rockets per second while the trigger is held = %.1f", TICKS_PER_S / aimfix_rocket_gap);
}

/* ---------------- rockets: spread ---------------- */
/* Every rocket gets its own small sideways push, added each time the game adds thrust
 * (every 4th tick, ticks 1-120). A fixed share of the thrust would turn the whole path
 * by one angle, and the rocket would visibly leave the pod crooked. So the push is zero
 * at first and grows: the rocket leaves straight, then drifts off. It is scaled to give
 * the wanted spread at 500 m (a bit less nearer, a bit more further out). Changing the
 * launch angles instead would not work: the game cuts them down to steps of 0.7 degrees.
 * The random numbers come from the game's own state (tick, shooter, launch position),
 * so replays and other PCs in a network game get the same ones, and the game's own
 * random generator is left alone. Integer maths only at run time, as above. */
#define THRUST        0xC000

int aimfix_rocket_push[OBJ_SLOTS][3];        /* read by the stub */
int aimfix_push_ramp[32];                    /* its strength at each thrust step, 4096 = full */
static int spread_sigma;                     /* sideways push, one standard deviation */
#define THRUST_STEPS    30
#define STRAIGHT_STEPS  5                    /* no push yet (0.3 s, about 15 m) */
#define FULL_STEPS      17                   /* full push from here on (1.1 s) */

static DWORD mix(DWORD *s)                   /* splitmix32 */
{
    DWORD z = *s += 0x9E3779B9u;
    z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
    z = (z ^ (z >> 13)) * 0xC2B2AE35u;
    return z ^ (z >> 16);
}

static int bell(DWORD *s)                    /* normal distribution, 65536 = one sigma */
{
    int sum = -6 * 65535;
    for (int i = 0; i < 6; ++i) { DWORD r = mix(s); sum += (int)(r & 0xFFFF) + (int)(r >> 16); }
    return sum;
}

__attribute__((used, force_align_arg_pointer))
void __cdecl aimfix_rocket_spread(DWORD rocket, DWORD shooter)
{
    if (rocket >= OBJ_SLOTS) return;
    int *push = aimfix_rocket_push[rocket];
    push[0] = push[1] = push[2] = 0;
    if (shooter >= 10) return;
    DWORD seed = *(volatile DWORD *)TICK * 0x01000193u ^ shooter << 28;
    seed ^= mix(&seed) + (DWORD)G_INT(OBJ_X, rocket);
    seed ^= mix(&seed) + (DWORD)G_INT(OBJ_Y, rocket);
    int side = (int)((long long)bell(&seed) * spread_sigma >> 16);
    int up = (int)((long long)bell(&seed) * spread_sigma >> 16);
    DWORD pitch = (DWORD)G_INT(OBJ_PITCH, rocket) >> 23, yaw = (DWORD)G_INT(OBJ_YAW, rocket) >> 23;
    int sp = G_INT(SIN_TAB, pitch), cp = G_INT(COS_TAB, pitch);
    int sy = G_INT(SIN_TAB, yaw), cy = G_INT(COS_TAB, yaw);
    /* thrust runs along (-cp*sy, -cp*cy, sp); these two are square to it */
    int lean = mulq31(up, sp);
    push[0] = mulq31(side, cy) + mulq31(lean, sy);
    push[1] = -mulq31(side, sy) + mulq31(lean, cy);
    push[2] = mulq31(up, cp);
}

__attribute__((naked)) static void spread_spawn_stub(void)
{   /* replaces "mov [edi*4+49CD80],ebx" in the spawn. edi = rocket, esi = shooter */
    __asm__ volatile(
        "movl %ebx, 0x49CD80(,%edi,4)\n\t"
        "pushal\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "call _aimfix_rocket_spread\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "ret");
}

__attribute__((naked)) static void spread_thrust_stub(void)
{   /* replaces "add [edi*4+498D80],edx", the last part of the thrust; the game sets
     * eax and ebx again right after it. edi = rocket */
    __asm__ volatile(
        "addl %edx, 0x498D80(,%edi,4)\n\t"
        "cmpl $10, 0x49ED80(,%edi,4)\n\t"
        "jae 1f\n\t"
        "pushl %ecx\n\t"
        "movl 0x49CD80(,%edi,4), %ecx\n\t"  /* age in ticks */
        "shrl $2, %ecx\n\t"
        "andl $31, %ecx\n\t"
        "movl _aimfix_push_ramp(,%ecx,4), %ecx\n\t"
        "leal (%edi,%edi,2), %ebx\n\t"
        "movl _aimfix_rocket_push(,%ebx,4), %eax\n\t"
        "imull %ecx, %eax\n\t"
        "sarl $12, %eax\n\t"
        "addl %eax, 0x496D80(,%edi,4)\n\t"
        "movl _aimfix_rocket_push+4(,%ebx,4), %eax\n\t"
        "imull %ecx, %eax\n\t"
        "sarl $12, %eax\n\t"
        "addl %eax, 0x498D80(,%edi,4)\n\t"
        "movl _aimfix_rocket_push+8(,%ebx,4), %eax\n\t"
        "imull %ecx, %eax\n\t"
        "sarl $12, %eax\n\t"
        "addl %eax, 0x49AD80(,%edi,4)\n\t"
        "popl %ecx\n"
        "1:\n\t"
        "ret");
}

/* Fills the ramp and returns how much stronger the push must be to make up for the
 * straight start, from a rocket flown to 500 m from a hover */
static double spread_ramp(void)
{
    double fwd = 0, side = 0, vf = 0, vs = 0;
    for (int i = 0; i < 32; ++i)
        aimfix_push_ramp[i] = i <= STRAIGHT_STEPS ? 0 : i >= FULL_STEPS ? 4096
                            : 4096 * (i - STRAIGHT_STEPS) / (FULL_STEPS - STRAIGHT_STEPS);
    for (int tick = 1; tick <= ROCKET_LIFE && fwd < 500.0 * UNITS_PER_M; ++tick) {
        if ((tick & 3) == 0) {
            if (tick / 4 <= THRUST_STEPS) {
                vf += THRUST;
                vs += THRUST * aimfix_push_ramp[tick / 4] / 4096.0;
            }
            vf -= vf / 128;
            vs -= vs / 128;
        }
        fwd += vf;
        side += vs;
    }
    return fwd / side;
}

static void fix_rocket_spread(double cep_mils)
{
    static const BYTE orig_spawn[7]  = { 0x89, 0x1C, 0xBD, 0x80, 0xCD, 0x49, 0x00 };
    static const BYTE orig_thrust[7] = { 0x01, 0x14, 0xBD, 0x80, 0x8D, 0x49, 0x00 };
    BYTE repl[7] = { 0xE8, 0, 0, 0, 0, 0x90, 0x90 };
    /* 6400 mils to a full circle; half the shots of a round pattern fall within 1.1774 sigma */
    spread_sigma = (int)(THRUST * (cep_mils * 6.283185307 / 6400 / 1.17741) * spread_ramp() + 0.5);
    put_rel32(repl + 1, 0x4A8EE4 + 5, (DWORD)(UINT_PTR)spread_spawn_stub);
    if (!patch("rocket spread (launch)", 0x4A8EE4, orig_spawn, repl, 7)) return;
    put_rel32(repl + 1, 0x4A9BCE + 5, (DWORD)(UINT_PTR)spread_thrust_stub);
    if (patch("rocket spread (flight)", 0x4A9BCE, orig_thrust, repl, 7))
        logf_("  player rocket spread = %g mils CEP (half land within %.0f m at 500 m)", cep_mils, cep_mils * 0.98175 / 2);
}

/* ---------------- waypoints ---------------- */
/* The game can only step forward (W, code at 0x4AB900): index [slot*4+0x4AA320],
 * wrapping at the count in byte [0x460790]. This steps the local player's index
 * either way. Call it on the game's thread, in flight. Returns the new index,
 * or -1 if nothing was changed. */
int waypoint_step(int dir)
{
    static const BYTE orig[25] = {
        0x8B, 0x04, 0xBD, 0x20, 0xA3, 0x4A, 0x00,       /* mov eax,[edi*4+4AA320] */
        0x40,                                           /* inc eax                */
        0x3A, 0x05, 0x90, 0x07, 0x46, 0x00,             /* cmp al,[460790]        */
        0x72, 0x02,                                     /* jb +2                  */
        0x33, 0xC0,                                     /* xor eax,eax            */
        0x89, 0x04, 0xBD, 0x20, 0xA3, 0x4A, 0x00        /* mov [edi*4+4AA320],eax */
    };
    static int ok = -1;
    if (ok < 0) ok = !IsBadReadPtr((void *)0x4AB900, sizeof orig) &&
                     memcmp((void *)0x4AB900, orig, sizeof orig) == 0;
    if (!ok) return -1;
    DWORD slot = *(volatile DWORD *)0x4A7D90;           /* local player's object slot */
    int count = *(volatile BYTE *)0x460790;
    if (slot >= 10 || count < 1) return -1;
    volatile int *idx = (volatile int *)(0x4AA320 + slot * 4);
    int i = *idx + dir;
    if (i >= count) i = 0;
    if (i < 0) i = count - 1;
    *idx = i;
    return i;
}

void aimfix_apply(const char *ini, aimfix_log_t log)
{
    logf_ = log;
    if (!(int)ini_num(ini, "Enabled", 1)) { logf_("weapon aim fixes off (Weapons/Enabled=0)"); return; }

    if ((int)ini_num(ini, "RocketAimFromPylons", 1))
        fix_rocket_origin(ini_num(ini, "RocketAimTrim", 0));
    if ((int)ini_num(ini, "GunRecoilAfterShot", 1))
        fix_gun_recoil();

    double drop = ini_num(ini, "GunDropCompensation", 100);
    if (drop < 0) drop = 0;
    if (drop > 300) drop = 300;
    if (drop != 100) fix_gun_drop(drop);

    double h = ini_num(ini, "AimHeightPercent", 50);
    if (h < -50) h = -50;
    if (h > 150) h = 150;
    if (h != 50) fix_aim_height(h);

    int per_pack = (int)ini_num(ini, "RocketsPerPack", 4);
    if (per_pack < 1) per_pack = 1;
    if (per_pack > 18) per_pack = 18;   /* 14 hardpoints x 18 = 252, the counter is one byte */
    if (per_pack != 4) fix_rocket_count(per_pack);

    int dmg = (int)ini_num(ini, "RocketDamagePercent", 100);
    if (dmg < 10) dmg = 10;
    if (dmg > 1000) dmg = 1000;
    if (dmg != 100) fix_rocket_damage(dmg);

    double splash = ini_num(ini, "RocketSplashRadius", 24);
    if (splash > 50) splash = 50;
    if (splash >= 0.5) fix_rocket_splash(splash);
    if ((int)ini_num(ini, "RocketHitCheckEveryTick", 1)) fix_rocket_hit_check();
    if ((int)ini_num(ini, "RocketImpactCrosshair", 1)) fix_rocket_crosshair();

    double rate = ini_num(ini, "RocketsPerSecond", 15);
    if (rate > 15) rate = 15;
    if (rate >= 0.5) fix_rocket_auto(rate);
    if ((int)ini_num(ini, "GunInstantFire", 1)) fix_gun_delay();

    double spread = ini_num(ini, "RocketSpread", 29);
    if (spread > 100) spread = 100;
    if (spread > 0) fix_rocket_spread(spread);
}
