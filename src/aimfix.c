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
}
