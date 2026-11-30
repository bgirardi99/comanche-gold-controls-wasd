/* Pass-through exports: every winmm.dll function the proxy does not handle itself
 * jumps straight to the real one in SysWOW64\winmm.dll.
 * Kept in its own file with no Windows headers so the names cannot clash. */

#define FWD(n) void *p_##n;
#include "winmm_exports.inc"
#undef FWD

#define FWD(n) \
    __declspec(dllexport) __attribute__((naked)) void n(void) { __asm__ volatile("jmp *_p_" #n); }
#include "winmm_exports.inc"
#undef FWD

/* The two joystick functions are implemented in winmm_proxy.c (as stdcall, whose
 * exported names would get an @N suffix); export them undecorated via the same stubs. */
void *p_joyGetPosEx;
void *p_joyGetDevCapsA;
__declspec(dllexport) __attribute__((naked)) void joyGetPosEx(void) { __asm__ volatile("jmp *_p_joyGetPosEx"); }
__declspec(dllexport) __attribute__((naked)) void joyGetDevCapsA(void) { __asm__ volatile("jmp *_p_joyGetDevCapsA"); }

typedef void *(__stdcall *getproc_t)(void *module, const char *name);

struct fwd_entry { const char *name; void **slot; };
static const struct fwd_entry fwd_table[] = {
#define FWD(n) { #n, &p_##n },
#include "winmm_exports.inc"
#undef FWD
    { 0, 0 }
};

/* returns number of names that could not be resolved */
int fwd_init(void *real_winmm, getproc_t getproc)
{
    int missing = 0;
    for (const struct fwd_entry *e = fwd_table; e->name; ++e) {
        *e->slot = getproc(real_winmm, e->name);
        if (!*e->slot) ++missing;
    }
    return missing;
}
