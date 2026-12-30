/* Comanche Fix - Battlefield 2 style controls + weapon aim fixes for Comanche Gold
 *
 * Drop-in winmm.dll for the game folder. WC3.EXE reads its joystick through
 * winmm's joyGetDevCapsA/joyGetPosEx; this DLL answers those calls with a
 * virtual joystick built from the mouse and W/A/S/D:
 *
 *   mouse X/Y      -> stick X/Y (cyclic: roll / pitch), self-centring
 *   W / S          -> throttle axis Z (collective: climb / descend, released = 50%)
 *   A / D          -> rudder axis R (fantail: yaw left / right)
 *   Shift + mouse  -> mouse X drives the rudder instead of roll; Y still pitches
 *   left button    -> joystick button 1 (fire)
 *   middle button  -> snap stick to centre
 *   right button   -> taps Enter (cycle targets)
 *   mouse wheel    -> taps '[' / ']' (previous / next weapon)
 *   P              -> the game's Pause key (pause / resume)
 *   Page Up / Down -> next / previous waypoint
 *
 * While the game is polling the joystick (i.e. flying), the game's own W/A/S/D
 * key messages are filtered out so they don't also trigger waypoint/yaw/HUD keys.
 * It also patches the game's gun / rocket auto-aim in memory (aimfix.c).
 * Every other winmm function is passed straight to the real system DLL (forward.c).
 * Settings: comanchefix.ini next to this DLL (falls back to an old bf2controls.ini).
 * Log: comanchefix.log.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>

typedef void *(__stdcall *getproc_t)(void *module, const char *name);
int fwd_init(void *real_winmm, getproc_t getproc);
extern void *p_joyGetPosEx, *p_joyGetDevCapsA; /* export stubs in forward.c */
void aimfix_apply(const char *ini, void (*log)(const char *fmt, ...)); /* aimfix.c */
int waypoint_step(int dir);                                            /* aimfix.c */

/* winmm joystick structs (mmsystem.h is deliberately not included) */
typedef struct {
    WORD wMid, wPid;
    CHAR szPname[32];
    UINT wXmin, wXmax, wYmin, wYmax, wZmin, wZmax;
    UINT wNumButtons, wPeriodMin, wPeriodMax;
    UINT wRmin, wRmax, wUmin, wUmax, wVmin, wVmax;
    UINT wCaps, wMaxAxes, wNumAxes, wMaxButtons;
    CHAR szRegKey[32];
    CHAR szOEMVxD[260];
} JCAPSA;

typedef struct {
    DWORD dwSize, dwFlags;
    DWORD dwXpos, dwYpos, dwZpos, dwRpos, dwUpos, dwVpos;
    DWORD dwButtons, dwButtonNumber, dwPOV, dwReserved1, dwReserved2;
} JINFOEX;

#define JOYERR_NOERROR_   0
#define JOYERR_PARMS_     165
#define JOYERR_UNPLUGGED_ 167
#define JOYCAPS_HASZ_     0x0001
#define JOYCAPS_HASR_     0x0002
#define JOY_POVCENTERED_  0xFFFF

typedef UINT (WINAPI *joyGetPosEx_t)(UINT, JINFOEX *);
typedef UINT (WINAPI *joyGetDevCapsA_t)(UINT_PTR, JCAPSA *, UINT);
typedef BOOL (WINAPI *PeekMessageA_t)(LPMSG, HWND, UINT, UINT, UINT);
typedef BOOL (WINAPI *GetMessageA_t)(LPMSG, HWND, UINT, UINT);

static void game_thread_tick(void); /* defined with the keyboard filter below */

static joyGetPosEx_t    real_joyGetPosEx;
static joyGetDevCapsA_t real_joyGetDevCapsA;
static PeekMessageA_t   real_PeekMessageA;
static GetMessageA_t    real_GetMessageA;

/* ---------------- settings ---------------- */
static struct {
    int    enabled;
    double sens;          /* full-deflection fraction per mouse count */
    double halflife_ms;   /* stick spring half-life, 0 = no spring */
    int    invert_pitch;
    double climb, descend;/* collective 0..1 while W / S held */
    int    invert_throttle;
    double yaw;           /* rudder deflection 0..1 for A / D */
    double yaw_trim;      /* constant rudder offset -1..1 */
    int    rudder_vk;     /* hold this key to steer the rudder with mouse X, 0 = off */
    double rudder_sens;   /* rudder fraction per mouse count */
    int    rudder_centre; /* 1 = pedals ease back to centre when the key is released */
    double pov;           /* value reported for the hat switch */
    double ramp_ms;       /* time to sweep collective/rudder full range */
    int    clip_cursor;
    int    hide_cursor;
    int    right_target;
    int    wheel_weapons;     /* 1 = wheel down is next weapon, -1 = wheel up is next, 0 = off */
    int    block_keys;
    int    r_hud;
    int    page_waypoints; /* Page Up / Down = next / previous waypoint while flying */
    int    p_pause;       /* P = the game's Pause key while flying */
    int    log;
} cfg;

static char g_dir[MAX_PATH];
static char g_ini[MAX_PATH];
static FILE *g_log;

static void logf_(const char *fmt, ...)
{
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static double ini_num(const char *ini, const char *key, double def)
{
    char buf[64], defs[64];
    snprintf(defs, sizeof defs, "%g", def);
    GetPrivateProfileStringA("Controls", key, defs, buf, sizeof buf, ini);
    return atof(buf);
}

/* key name ("Shift", "Ctrl", "Alt", "Caps", "Space", a letter/digit, or a
 * virtual-key number) -> virtual-key code; "Off" or "0" -> 0 */
static int ini_key(const char *ini, const char *key, const char *def)
{
    char b[32];
    GetPrivateProfileStringA("Controls", key, def, b, sizeof b, ini);
    if (!lstrcmpiA(b, "Shift")) return VK_SHIFT;
    if (!lstrcmpiA(b, "Ctrl") || !lstrcmpiA(b, "Control")) return VK_CONTROL;
    if (!lstrcmpiA(b, "Alt")) return VK_MENU;
    if (!lstrcmpiA(b, "Caps") || !lstrcmpiA(b, "CapsLock")) return VK_CAPITAL;
    if (!lstrcmpiA(b, "Space")) return VK_SPACE;
    if (!lstrcmpiA(b, "Off") || !b[0]) return 0;
    if (b[0] >= '0' && b[0] <= '9' && b[1]) return atoi(b);  /* VK number */
    if (b[0] == '0') return 0;
    if (!b[1]) return (b[0] >= 'a' && b[0] <= 'z') ? b[0] - 32 : (unsigned char)b[0];
    return VK_SHIFT;
}

static void load_config(void)
{
    const char *ini = g_ini;
    snprintf(g_ini, sizeof g_ini, "%scomanchefix.ini", g_dir);
    if (GetFileAttributesA(g_ini) == INVALID_FILE_ATTRIBUTES) {
        char old[MAX_PATH];
        snprintf(old, sizeof old, "%sbf2controls.ini", g_dir); /* name used up to v1.0 */
        if (GetFileAttributesA(old) != INVALID_FILE_ATTRIBUTES) lstrcpyA(g_ini, old);
    }
    cfg.enabled           = (int)ini_num(ini, "Enabled", 1);
    cfg.sens              = ini_num(ini, "MouseSensitivity", 15) / 10000.0;
    cfg.halflife_ms       = ini_num(ini, "StickSpringHalfLifeMs", 120);
    cfg.invert_pitch      = (int)ini_num(ini, "InvertPitch", 0);
    cfg.climb             = ini_num(ini, "ClimbCollective", 90) / 100.0;
    cfg.descend           = ini_num(ini, "DescendCollective", 10) / 100.0;
    cfg.invert_throttle   = (int)ini_num(ini, "InvertThrottleAxis", 0);
    cfg.yaw               = ini_num(ini, "YawStrength", 100) / 100.0;
    cfg.yaw_trim          = ini_num(ini, "YawTrim", 0) / 100.0;
    cfg.rudder_vk         = ini_key(ini, "MouseRudderKey", "Shift");
    cfg.rudder_sens       = ini_num(ini, "MouseRudderSensitivity", 30) / 10000.0;
    cfg.rudder_centre     = (int)ini_num(ini, "MouseRudderCentreOnRelease", 1);
    cfg.pov               = ini_num(ini, "HatValue", 65535);
    cfg.ramp_ms           = ini_num(ini, "KeyRampMs", 150);
    cfg.clip_cursor       = (int)ini_num(ini, "LockCursorWhileFlying", 1);
    cfg.hide_cursor       = (int)ini_num(ini, "HideCursorWhileFlying", 1);
    cfg.right_target      = (int)ini_num(ini, "RightClickCycleTargets", 1);
    cfg.wheel_weapons     = (int)ini_num(ini, "MouseWheelWeapons", 1);
    cfg.block_keys        = (int)ini_num(ini, "BlockGameWASD", 1);
    cfg.r_hud             = (int)ini_num(ini, "HudDetailOnR", 1);
    cfg.page_waypoints    = (int)ini_num(ini, "WaypointsOnPageKeys", 1);
    cfg.p_pause           = (int)ini_num(ini, "PauseOnP", 1);
    cfg.log               = (int)ini_num(ini, "Log", 1);
}

/* ---------------- shared input state ---------------- */
static volatile LONG  g_dx, g_dy, g_lmb, g_recenter;
static volatile LONG  g_click;      /* GetTickCount of the last left click in flight, 0 = used up */
static volatile DWORD g_last_poll;
static volatile LONG  g_clipped;

static BOOL game_foreground(void)
{
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (!fg) return FALSE;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

/* The game polls buttons/hat in the menus too, but only asks for the stick
 * axes (JOY_RETURNX|JOY_RETURNY) while a mission is running. */
static BOOL flying(void)
{
    return g_last_poll && (GetTickCount() - g_last_poll) < 300;
}

static BOOL key_down(int vk)
{
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

static void tap_key(WORD vk, WORD scan)
{
    INPUT in;
    ZeroMemory(&in, sizeof in);
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = scan;
    SendInput(1, &in, sizeof in);
    Sleep(40);
    in.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof in);
}

/* For the rockets (aimfix.c), on the game's thread: 1 = the fire button (left mouse
 * button, or the game's own Ctrl) is down, +2 = the mouse was clicked since the last
 * call, even if it is up again already. */
int fire_button_live(void)
{
    if (!game_foreground() || !flying()) return 0;
    LONG click = InterlockedExchange(&g_click, 0);
    int r = (g_lmb || *(volatile BYTE *)0x4C23D9) ? 1 : 0;
    if (click && GetTickCount() - (DWORD)click < 150) r |= 2;
    return r;
}

/* ---------------- raw mouse thread ---------------- */
static LRESULT CALLBACK sink_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_INPUT) {
        RAWINPUT ri;
        UINT sz = sizeof ri;
        if (GetRawInputData((HRAWINPUT)l, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            ri.header.dwType == RIM_TYPEMOUSE) {
            RAWMOUSE *rm = &ri.data.mouse;
            BOOL fg = game_foreground();
            if (fg && !(rm->usFlags & MOUSE_MOVE_ABSOLUTE)) {
                InterlockedExchangeAdd(&g_dx, rm->lLastX);
                InterlockedExchangeAdd(&g_dy, rm->lLastY);
            }
            USHORT bf = rm->usButtonFlags;
            if (bf & RI_MOUSE_LEFT_BUTTON_DOWN) InterlockedExchange(&g_lmb, fg ? 1 : 0);
            if ((bf & RI_MOUSE_LEFT_BUTTON_DOWN) && fg && flying())
                InterlockedExchange(&g_click, (LONG)(GetTickCount() | 1));
            if (bf & RI_MOUSE_LEFT_BUTTON_UP)   InterlockedExchange(&g_lmb, 0);
            if ((bf & RI_MOUSE_MIDDLE_BUTTON_DOWN) && fg) InterlockedExchange(&g_recenter, 1);
            if ((bf & RI_MOUSE_RIGHT_BUTTON_DOWN) && fg && flying() && cfg.right_target)
                tap_key(VK_RETURN, 0x1C); /* Enter = cycle targets */
            if ((bf & RI_MOUSE_WHEEL) && fg && flying() && cfg.wheel_weapons) {
                /* accumulate so smooth/high-res wheels still give one step per notch */
                static int wheel_acc;
                wheel_acc += (SHORT)rm->usButtonData * cfg.wheel_weapons;
                while (wheel_acc <= -WHEEL_DELTA) { wheel_acc += WHEEL_DELTA; tap_key(VK_OEM_6, 0x1B); } /* down: ']' next */
                while (wheel_acc >=  WHEEL_DELTA) { wheel_acc -= WHEEL_DELTA; tap_key(VK_OEM_4, 0x1A); } /* up:   '[' previous */
            }
        }
        return DefWindowProcA(h, m, w, l);
    }
    if (m == WM_TIMER) {
        /* keep the cursor pinned mid-window while flying so clicks can't land outside */
        HWND fg = GetForegroundWindow();
        if (cfg.clip_cursor && game_foreground() && flying()) {
            RECT r;
            POINT c;
            GetClientRect(fg, &r);
            c.x = (r.left + r.right) / 2;
            c.y = (r.top + r.bottom) / 2;
            ClientToScreen(fg, &c);
            RECT clip = { c.x, c.y, c.x + 1, c.y + 1 };
            ClipCursor(&clip);
            InterlockedExchange(&g_clipped, 1);
        } else if (InterlockedExchange(&g_clipped, 0)) {
            ClipCursor(NULL);
        }
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static DWORD WINAPI input_thread(LPVOID p)
{
    (void)p;
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = sink_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "ComancheFixSink";
    RegisterClassA(&wc);
    HWND h = CreateWindowExA(0, wc.lpszClassName, "", 0, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    if (!h) { logf_("input window failed: %lu", GetLastError()); return 0; }

    RAWINPUTDEVICE rid;
    rid.usUsagePage = 0x01; /* generic desktop */
    rid.usUsage = 0x02;     /* mouse */
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = h;
    if (!RegisterRawInputDevices(&rid, 1, sizeof rid))
        logf_("RegisterRawInputDevices failed: %lu", GetLastError());
    else
        logf_("raw mouse input registered");

    SetTimer(h, 1, 50, NULL);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}

/* ---------------- virtual joystick ---------------- */
static double approach(double cur, double target, double step)
{
    if (cur < target) return cur + step > target ? target : cur + step;
    if (cur > target) return cur - step < target ? target : cur - step;
    return cur;
}

static double clamp1(double v) { return v < -1 ? -1 : v > 1 ? 1 : v; }

static DWORD axis(double v) /* -1..1 -> 0..65535 */
{
    double a = (clamp1(v) + 1.0) * 32767.5;
    return (DWORD)(a + 0.5);
}

static UINT WINAPI my_joyGetDevCapsA(UINT_PTR id, JCAPSA *caps, UINT cb)
{
    static int logged;
    if (!cfg.enabled) return real_joyGetDevCapsA ? real_joyGetDevCapsA(id, caps, cb) : JOYERR_PARMS_;
    if (!logged++) logf_("game called joyGetDevCapsA(id=%u, cb=%u)", (unsigned)id, cb);
    if (id != 0 || !caps) return JOYERR_PARMS_;

    JCAPSA c;
    ZeroMemory(&c, sizeof c);
    c.wMid = 0x045E;
    c.wPid = 0xBF02;
    lstrcpyA(c.szPname, "BF2 Mouse Stick");
    c.wXmax = c.wYmax = c.wZmax = c.wRmax = c.wUmax = c.wVmax = 65535;
    c.wNumButtons = 4;
    c.wMaxButtons = 4;
    c.wPeriodMin = 10;
    c.wPeriodMax = 1000;
    c.wCaps = JOYCAPS_HASZ_ | JOYCAPS_HASR_;
    c.wNumAxes = 4;
    c.wMaxAxes = 6;
    CopyMemory(caps, &c, cb < sizeof c ? cb : sizeof c);
    return JOYERR_NOERROR_;
}

static UINT __attribute__((noinline)) joy_poll(UINT id, JINFOEX *ji);

/* The game uses MMX and calls us with the x87 FPU registers still marked
 * in use, which turns any floating-point maths into NaN. Save the FPU/MMX
 * state, start from a clean FPU, and restore the game's state afterwards. */
static UINT WINAPI my_joyGetPosEx(UINT id, JINFOEX *ji)
{
    unsigned char fpu_state[108] __attribute__((aligned(16)));
    UINT r;
    __asm__ volatile("fnsave %0" : "=m"(fpu_state) : : "memory"); /* also does fninit */
    r = joy_poll(id, ji);
    __asm__ volatile("frstor %0" : : "m"(fpu_state) : "memory");
    return r;
}

static UINT __attribute__((noinline)) joy_poll(UINT id, JINFOEX *ji)
{
    static int logged;
    static DWORD last_t;
    static double sx, sy, coll = 0.5, yaw, mrud;

    if (!cfg.enabled) return real_joyGetPosEx ? real_joyGetPosEx(id, ji) : JOYERR_UNPLUGGED_;
    static DWORD seen_flags[32];
    static int n_seen, n_value_logs;
    static DWORD last_value_log;
    if (!logged++) logf_("game called joyGetPosEx(id=%u)", id);
    if (id != 0 || !ji) return JOYERR_UNPLUGGED_;
    {
        int i, known = 0;
        for (i = 0; i < n_seen; ++i) known |= seen_flags[i] == ji->dwFlags;
        if (!known && n_seen < 32) {
            seen_flags[n_seen++] = ji->dwFlags;
            logf_("joyGetPosEx flags seen: 0x%lx", ji->dwFlags);
        }
    }

    DWORD now = GetTickCount();
    double dt = last_t ? (double)(now - last_t) : 0;
    if (dt > 250) dt = 250;
    last_t = now;
    if (ji->dwFlags & 0x3) g_last_poll = now; /* axes requested = in flight */
    game_thread_tick();

    BOOL fg = game_foreground();
    LONG dx = InterlockedExchange(&g_dx, 0);
    LONG dy = InterlockedExchange(&g_dy, 0);

    /* Page Up / Down: one waypoint per press */
    if (cfg.page_waypoints) {
        static BOOL up_was, dn_was;
        BOOL up = fg && flying() && key_down(VK_PRIOR);
        BOOL dn = fg && flying() && key_down(VK_NEXT);
        int dir = (up && !up_was) - (dn && !dn_was);
        up_was = up;
        dn_was = dn;
        if (dir) {
            static int n;
            int i = waypoint_step(dir);
            if (n < 40) { ++n; logf_("waypoint %s -> index %d", dir > 0 ? "next" : "previous", i); }
        }
    }

    /* rudder modifier held: mouse X moves the pedals instead of rolling,
     * mouse Y still pitches (a precise aiming mode) */
    BOOL rud = fg && cfg.rudder_vk && key_down(cfg.rudder_vk);
    if (rud) {
        double lim = cfg.yaw > 0 ? cfg.yaw : 1;
        mrud += dx * cfg.rudder_sens;
        if (mrud > lim) mrud = lim;
        if (mrud < -lim) mrud = -lim;
        dx = 0;           /* mouse Y still pitches the stick */
    }

    /* cyclic: mouse moves the stick, spring pulls it home */
    sx = clamp1(sx + dx * cfg.sens);
    sy = clamp1(sy + dy * cfg.sens * (cfg.invert_pitch ? -1 : 1));
    if (cfg.halflife_ms > 0 && dt > 0) {
        double k = pow(0.5, dt / cfg.halflife_ms);
        sx *= k;
        sy *= k;
    }
    if (InterlockedExchange(&g_recenter, 0)) sx = sy = 0;
    if (sx != sx || sy != sy) sx = sy = 0;           /* NaN guard */
    if (coll != coll) coll = 0.5;
    if (yaw != yaw) yaw = 0;
    if (mrud != mrud) mrud = 0;

    /* collective + fantail from keys */
    BOOL w = fg && key_down('W'), s = fg && key_down('S');
    BOOL a = fg && key_down('A'), d = fg && key_down('D');
    double coll_t = (w && !s) ? cfg.climb : (s && !w) ? cfg.descend : 0.5;
    double yaw_t  = (a && !d) ? -cfg.yaw : (d && !a) ? cfg.yaw : 0;
    double step = cfg.ramp_ms > 0 ? dt / cfg.ramp_ms : 2.0;
    coll = approach(coll, coll_t, step);
    yaw  = approach(yaw, yaw_t, step * 2);
    if (!rud && cfg.rudder_centre) mrud = approach(mrud, 0, step * 2);

    double z = cfg.invert_throttle ? 1.0 - coll : coll;

    DWORD size = ji->dwSize;
    DWORD flags = ji->dwFlags;
    ZeroMemory(ji, sizeof *ji);
    ji->dwSize = size;
    ji->dwFlags = flags;
    ji->dwXpos = axis(sx);
    ji->dwYpos = axis(sy);
    ji->dwZpos = (DWORD)(z * 65535.0 + 0.5);
    ji->dwRpos = axis(yaw + mrud + cfg.yaw_trim);
    ji->dwUpos = ji->dwVpos = 32767;
    /* menus poll buttons too; only fire from the mouse while flying, so a menu
       click isn't also seen as joystick button 1 */
    ji->dwButtons = (fg && g_lmb && flying()) ? 1 : 0;
    ji->dwButtonNumber = ji->dwButtons ? 1 : 0;
    ji->dwPOV = (DWORD)cfg.pov;

    if (now - last_value_log >= 1000 && n_value_logs < 120) {
        last_value_log = now;
        ++n_value_logs;
        logf_("t=%lu flags=0x%lx X=%lu Y=%lu Z=%lu R=%lu btn=%lu pov=%lu  keys W%d A%d S%d D%d rud%d",
              now, flags, ji->dwXpos, ji->dwYpos, ji->dwZpos, ji->dwRpos, ji->dwButtons, ji->dwPOV,
              w, a, s, d, rud);
    }
    return JOYERR_NOERROR_;
}

/* ---------------- keyboard: silence W/A/S/D, R -> HUD detail ---------------- */
/* Keys are filtered twice: in the message loop (PeekMessage/GetMessage hooks)
 * and in the game window's own window procedure, so nothing slips through by
 * another delivery route. An R that we rewrote into D carries a marker in a
 * reserved lParam bit so the second filter lets it through. */
#define FROM_R_MARK ((LPARAM)1 << 25)

static BOOL is_key_msg(UINT msg)  { return msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP; }
static BOOL is_char_msg(UINT msg) { return msg == WM_CHAR || msg == WM_SYSCHAR; }

static void log_key(const char *where, UINT msg, WPARAM wp, const char *what)
{
    static int n;
    if (n < 60 && (is_key_msg(msg) || is_char_msg(msg))) {
        ++n;
        logf_("key %s msg=0x%x wp=0x%x -> %s", where, msg, (unsigned)wp, what);
    }
}

static BOOL blocked_key(UINT msg, WPARAM wp, LPARAM lp)
{
    if (!cfg.block_keys || !flying() || (lp & FROM_R_MARK)) return FALSE;
    if (is_key_msg(msg))
        return wp == 'W' || wp == 'A' || wp == 'S' || wp == 'D';
    if (is_char_msg(msg)) {
        WPARAM c = wp | 0x20;
        return c == 'w' || c == 'a' || c == 's' || c == 'd';
    }
    return FALSE;
}

static BOOL remap_r(UINT msg, WPARAM *wp, LPARAM *lp)
{
    if (!cfg.r_hud || !flying() || (*lp & FROM_R_MARK)) return FALSE;
    LPARAM l = (*lp & ~(LPARAM)0x00FF0000) | ((LPARAM)0x20 << 16) | FROM_R_MARK; /* scan code of D */
    if (is_key_msg(msg) && *wp == 'R') { *wp = 'D'; *lp = l; return TRUE; }
    if (is_char_msg(msg) && (*wp == 'r' || *wp == 'R')) { *wp = *wp == 'R' ? 'D' : 'd'; *lp = l; return TRUE; }
    return FALSE;
}

/* P -> Pause. The game stops polling the joystick while it is paused, so
 * flying() goes false; remember that P paused it so the next P still resumes.
 * The flag is toggled only in the window procedure, which sees each message
 * once (the message loop can peek the same message more than once). */
static volatile LONG g_p_paused, g_p_down;

static BOOL p_active(void) { return cfg.p_pause && (flying() || g_p_paused || g_p_down); }

static BOOL remap_p(UINT msg, WPARAM *wp, LPARAM *lp)
{
    if ((*lp & FROM_R_MARK) || !p_active()) return FALSE;
    if (is_key_msg(msg) && *wp == 'P') {
        *wp = VK_PAUSE;
        *lp = (*lp & ~((LPARAM)0x00FF0000 | ((LPARAM)1 << 24))) | ((LPARAM)0x45 << 16) | FROM_R_MARK;
        return TRUE;
    }
    return FALSE;
}

static BOOL blocked_p_char(UINT msg, WPARAM wp)
{
    return is_char_msg(msg) && (wp | 0x20) == 'p' && p_active();
}

/* bookkeeping for a key message as the game's window procedure gets it */
static void track_pause(UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg != WM_KEYDOWN && msg != WM_KEYUP) return;
    BOOL ours = wp == VK_PAUSE && (lp & FROM_R_MARK);
    if (ours && msg == WM_KEYDOWN && !(lp & (1 << 30))) {   /* first press, not auto-repeat */
        InterlockedExchange(&g_p_paused, !g_p_paused);
        InterlockedExchange(&g_p_down, 1);
        logf_("P -> Pause (%s)", g_p_paused ? "paused" : "resumed");
    } else if (ours && msg == WM_KEYUP) {
        InterlockedExchange(&g_p_down, 0);
    } else if (!ours && msg == WM_KEYDOWN && (wp == VK_PAUSE || wp == VK_ESCAPE)) {
        InterlockedExchange(&g_p_paused, 0);  /* paused/resumed some other way */
    }
}

/* Keep the aiming-mode key from the game. While Shift is held the game flips its
 * "Limit Cyclic Range" option (0x4AD62F), which scales the stick to 3/8, so the
 * nose jumped whenever aiming mode started or ended. joy_poll reads the key with
 * GetAsyncKeyState and still sees it. Only key-down is hidden: a key-up must always
 * get through, or a Shift pressed before the mission would stay stuck. */
static BOOL blocked_aim_key(UINT msg, WPARAM wp)
{
    return cfg.rudder_vk && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) &&
           wp == (WPARAM)cfg.rudder_vk && (flying() || g_p_paused);
}

/* Page Up / Down normally move the pilot's view; joy_poll uses them for waypoints */
static BOOL blocked_page_key(UINT msg, WPARAM wp)
{
    return cfg.page_waypoints && msg == WM_KEYDOWN && (wp == VK_PRIOR || wp == VK_NEXT) && flying();
}

static BOOL blocked(MSG *m)
{
    if (blocked_page_key(m->message, m->wParam)) return TRUE;
    if (blocked_aim_key(m->message, m->wParam)) { log_key("loop", m->message, m->wParam, "hidden (aiming mode)"); return TRUE; }
    if (blocked_p_char(m->message, m->wParam)) return TRUE;
    if (remap_p(m->message, &m->wParam, &m->lParam)) { log_key("loop", m->message, 'P', "remapped to Pause"); return FALSE; }
    if (blocked_key(m->message, m->wParam, m->lParam)) { log_key("loop", m->message, m->wParam, "blocked"); return TRUE; }
    if (remap_r(m->message, &m->wParam, &m->lParam)) log_key("loop", m->message, 'R', "remapped to D");
    return FALSE;
}

/* window-procedure filter on the game's window */
static const char PROP_PREV[] = "ComancheFix.prev";

static LRESULT CALLBACK game_wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    WNDPROC prev = (WNDPROC)GetPropA(h, PROP_PREV);
    if (is_key_msg(m) || is_char_msg(m)) {
        if (blocked_page_key(m, w)) return 0;
        if (blocked_aim_key(m, w)) { log_key("wndproc", m, w, "hidden (aiming mode)"); return 0; }
        if (blocked_key(m, w, l)) { log_key("wndproc", m, w, "blocked"); return 0; }
        if (remap_r(m, &w, &l)) log_key("wndproc", m, 'R', "remapped to D");
        if (blocked_p_char(m, w)) return 0;
        if (remap_p(m, &w, &l)) log_key("wndproc", m, 'P', "remapped to Pause");
        track_pause(m, w, l);
    }
    if (m == WM_NCDESTROY) RemovePropA(h, PROP_PREV);
    return prev ? CallWindowProcA(prev, h, m, w, l) : DefWindowProcA(h, m, w, l);
}

static void subclass_game_window(HWND hwnd)
{
    if (!hwnd) return;
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root || GetPropA(root, PROP_PREV)) return;
    if (GetWindowThreadProcessId(root, NULL) != GetCurrentThreadId()) return;
    WNDPROC prev = (WNDPROC)GetWindowLongPtrA(root, GWLP_WNDPROC);
    if (!prev || prev == game_wndproc) return;
    SetPropA(root, PROP_PREV, (HANDLE)prev);
    SetWindowLongPtrA(root, GWLP_WNDPROC, (LONG_PTR)game_wndproc);
    logf_("key filter attached to game window %p", (void *)root);
}

/* Runs on the game's own thread (from its message loop): the cursor show/hide
 * counter is per thread, so hiding has to happen here. Undone exactly on exit
 * from flight so the game's own ShowCursor bookkeeping stays balanced. */
static void update_cursor(void)
{
    static int hidden_by_us; /* how many ShowCursor(FALSE) we owe back */
    BOOL want = cfg.hide_cursor && flying();
    if (want && !hidden_by_us) {
        int guard = 0;
        do { ++hidden_by_us; } while (ShowCursor(FALSE) >= 0 && ++guard < 50);
    } else if (!want && hidden_by_us) {
        while (hidden_by_us > 0) { ShowCursor(TRUE); --hidden_by_us; }
    }
}

static BOOL WINAPI hook_PeekMessageA(LPMSG m, HWND h, UINT lo, UINT hi, UINT rm)
{
    update_cursor();
    for (;;) {
        BOOL ok = real_PeekMessageA(m, h, lo, hi, rm);
        if (ok) subclass_game_window(m->hwnd);
        if (!ok || !blocked(m)) return ok;
        if (!(rm & PM_REMOVE)) {
            MSG drop;
            real_PeekMessageA(&drop, h, m->message, m->message, PM_REMOVE);
        }
    }
}

static BOOL WINAPI hook_GetMessageA(LPMSG m, HWND h, UINT lo, UINT hi)
{
    update_cursor();
    for (;;) {
        BOOL r = real_GetMessageA(m, h, lo, hi);
        if (r > 0) subclass_game_window(m->hwnd);
        if (r <= 0 || !blocked(m)) return r;
    }
}

static int patch_iat(HMODULE mod, const char *dll, const char *fn, void *hook, void **orig)
{
    BYTE *base = (BYTE *)mod;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return 0;
    void *target = (void *)GetProcAddress(GetModuleHandleA(dll), fn);

    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); d->Name; ++d) {
        if (lstrcmpiA((char *)(base + d->Name), dll) != 0) continue;
        IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
        IMAGE_THUNK_DATA *names = d->OriginalFirstThunk ? (IMAGE_THUNK_DATA *)(base + d->OriginalFirstThunk) : NULL;
        for (int i = 0; iat[i].u1.Function; ++i) {
            BOOL match;
            if (names && !IMAGE_SNAP_BY_ORDINAL(names[i].u1.Ordinal)) {
                IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names[i].u1.AddressOfData);
                match = lstrcmpA((char *)ibn->Name, fn) == 0;
            } else {
                match = (void *)iat[i].u1.Function == target;
            }
            if (!match) continue;
            if ((void *)iat[i].u1.Function == hook) return 2; /* still ours */
            DWORD old;
            VirtualProtect(&iat[i].u1.Function, sizeof(void *), PAGE_READWRITE, &old);
            *orig = (void *)iat[i].u1.Function;
            iat[i].u1.Function = (ULONG_PTR)hook;
            VirtualProtect(&iat[i].u1.Function, sizeof(void *), old, &old);
            return 1;
        }
    }
    return 0;
}

/* Called from joyGetPosEx, i.e. on the game's own thread every frame.
 * Something (likely Windows' compatibility shims) re-hooks the game's message
 * functions after our DllMain, so re-check our hooks here, attach the window
 * filter to the game's active window, and keep the cursor state up to date. */
static void game_thread_tick(void)
{
    static DWORD last_check;
    DWORD now = GetTickCount();
    if (!cfg.enabled) return;
    if (now - last_check >= 500) {
        HMODULE game = GetModuleHandleA(NULL);
        last_check = now;
        if (patch_iat(game, "USER32.dll", "PeekMessageA", (void *)hook_PeekMessageA, (void **)&real_PeekMessageA) == 1)
            logf_("PeekMessageA hook had been replaced; re-installed");
        if (patch_iat(game, "USER32.dll", "GetMessageA", (void *)hook_GetMessageA, (void **)&real_GetMessageA) == 1)
            logf_("GetMessageA hook had been replaced; re-installed");
    }
    subclass_game_window(GetActiveWindow());
    update_cursor();
}

/* ---------------- startup ---------------- */
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);

        GetModuleFileNameA(inst, g_dir, MAX_PATH);
        char *slash = strrchr(g_dir, '\\');
        if (slash) slash[1] = 0;

        char sys[MAX_PATH];
        GetSystemDirectoryA(sys, MAX_PATH);
        lstrcatA(sys, "\\winmm.dll");
        HMODULE real = LoadLibraryA(sys);
        if (!real) return FALSE;
        int missing = fwd_init(real, (getproc_t)(void *)GetProcAddress);
        real_joyGetPosEx    = (joyGetPosEx_t)(void *)GetProcAddress(real, "joyGetPosEx");
        real_joyGetDevCapsA = (joyGetDevCapsA_t)(void *)GetProcAddress(real, "joyGetDevCapsA");

        p_joyGetPosEx    = (void *)my_joyGetPosEx;
        p_joyGetDevCapsA = (void *)my_joyGetDevCapsA;

        load_config();

        /* only take over inside the game itself, not EDITOR.EXE etc. */
        char exe[MAX_PATH];
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        char *name = strrchr(exe, '\\');
        name = name ? name + 1 : exe;
        BOOL is_game = lstrcmpiA(name, "WC3.EXE") == 0;
        if (!is_game) cfg.enabled = 0;

        if (cfg.log && is_game) {
            char path[MAX_PATH];
            snprintf(path, sizeof path, "%scomanchefix.log", g_dir);
            g_log = fopen(path, "w");
        }
        logf_("Comanche Fix loaded into %s (%d winmm exports unresolved), settings: %s", name, missing, g_ini);

        /* the game's code is already mapped and hasn't run yet */
        if (is_game) aimfix_apply(g_ini, logf_);

        if (cfg.enabled) {
            HMODULE user32 = GetModuleHandleA("user32.dll");
            real_PeekMessageA = (PeekMessageA_t)(void *)GetProcAddress(user32, "PeekMessageA");
            real_GetMessageA  = (GetMessageA_t)(void *)GetProcAddress(user32, "GetMessageA");
            HMODULE game = GetModuleHandleA(NULL);
            logf_("hook PeekMessageA: %s", patch_iat(game, "USER32.dll", "PeekMessageA", (void *)hook_PeekMessageA, (void **)&real_PeekMessageA) ? "ok" : "FAILED");
            logf_("hook GetMessageA: %s",  patch_iat(game, "USER32.dll", "GetMessageA",  (void *)hook_GetMessageA,  (void **)&real_GetMessageA)  ? "ok" : "FAILED");
            CloseHandle(CreateThread(NULL, 0, input_thread, NULL, 0, NULL));
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_clipped) ClipCursor(NULL);
        if (g_log) fclose(g_log);
    }
    return TRUE;
}
