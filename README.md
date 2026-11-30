# Comanche Gold: mouse + WASD controls (Battlefield 2 style)

Fly **NovaLogic's Comanche Gold** (1998) with **mouse and keyboard**, Battlefield 2 helicopter style, on **Windows 10 / 11**. No joystick, **no vJoy, FreePIE or AutoHotkey**, and nothing to install or run in the background. You drop one DLL into the game folder.

Comanche Gold only supports a joystick (or a keyboard for everything). This mod adds a virtual joystick that the game reads like a real one, driven by your mouse and W/A/S/D.

## Controls

| Input | Action |
|---|---|
| Mouse left / right | Roll (cyclic) |
| Mouse forward / back | Pitch (cyclic). Forward = nose **up** by default; set `InvertPitch=0` to flip it |
| Hold **W** / **S** | Climb / descend (collective). Let go and V-STAB holds your altitude |
| **A** / **D** | Yaw left / right (fantail / tail rotor) |
| Left click | Fire the selected weapon |
| Right click | Cycle targets |
| Mouse wheel | Next / previous weapon |
| Middle click | Re-centre the stick |
| **R** | Cycle HUD (HMD) detail, which is the game's original D key |

While you're flying, the game's own W/A/S/D keys are turned off so they don't also trigger waypoint, yaw or HUD functions. In the menus the mouse, wheel, clicks and keyboard all behave normally.

## Install

1. Download `comanche-gold-controls-wasd-vX.Y.Z.zip` from [Releases](../../releases).
2. Extract `winmm.dll` and `bf2controls.ini` into the Comanche Gold folder, next to `WC3.EXE`.
3. Start the game, press **ESC** and set:
   - **Control** menu: **Windows Primary Joystick**, **Enable Throttle ON**, **Enable Twisting Stick or Pedals ON**
   - **Options** menu: **V-STAB ON** (or use the Easy Flight Model)
4. Fly.

If W makes you go down instead of up, turn on **Reverse Throttle** in the Control menu, or set `InvertThrottleAxis=1`.

**Uninstall:** delete `winmm.dll`. Nothing else is changed: no registry edits, no drivers, no changes to game files.

## Settings (`bf2controls.ini`)

Each setting is explained in the file itself. The main ones:

| Setting | Default | What it does |
|---|---|---|
| `MouseSensitivity` | 15 | Stick movement per mouse count |
| `StickSpringHalfLifeMs` | 0 | 0 = the stick stays where you leave it. A value like 120 makes it spring back to centre |
| `InvertPitch` | 1 | 1 = mouse forward raises the nose |
| `ClimbCollective` / `DescendCollective` | 90 / 10 | Collective % while W / S is held |
| `YawStrength` | 50 | How hard A / D push the pedals (1–100) |
| `MouseWheelWeapons` | 1 | 1 = wheel down for next weapon, -1 = reversed, 0 = off |
| `RightClickCycleTargets` | 1 | Right click = cycle targets (the game's Enter key) |
| `HudDetailOnR` | 1 | R = cycle HUD detail while flying. Multiplayer chat on R is unavailable while flying when this is on |
| `LockCursorWhileFlying` / `HideCursorWhileFlying` | 1 / 1 | Pin and hide the cursor during missions |
| `Enabled` | 1 | 0 turns the mod off |
| `Log` | 1 | Writes `bf2controls.log` (useful for bug reports) |

## Fullscreen on modern Windows

For fullscreen with proper scaling, use **[cnc-ddraw](https://github.com/FunkyFr3sh/cnc-ddraw)**. It's a separate project, not included here. Put its `ddraw.dll` and `ddraw.ini` in the game folder and set:

```ini
fullscreen=true
maintas=true
resolutions=2
```

It works alongside this mod.

## How it works

`WC3.EXE` reads its joystick through `winmm.dll` (`joyGetDevCapsA` / `joyGetPosEx`). Windows looks in the game's own folder for `winmm.dll` before the system folder, so this proxy loads first.

- **Virtual joystick:** the proxy answers the game's joystick calls itself.
  - X/Y (cyclic) come from raw mouse movement.
  - Z (throttle/collective) comes from W/S, and R (rudder/fantail) from A/D.
  - Button 1 is the left mouse button.
- **Everything else is passed through:** the other 190 `winmm` functions (sound, MIDI, timers) are forwarded to the real `SysWOW64\winmm.dll`.
- **Key filtering:** the game's own W/A/S/D/R keypresses are filtered in its message loop and in its window procedure. The proxy only treats you as flying when the game asks for the stick axes, which it only does during a mission.

Problems that came up along the way, kept here in case they help anyone patching other NovaLogic games:
- **Broken stick values:** the game uses MMX and calls into the DLL with the x87 FPU registers still in use. Any floating-point maths there comes out as NaN, which looked like the stick jammed to one side. The proxy saves and restores the FPU state (`fnsave`/`frstor`) around its own code.
- **Joystick polling in menus:** the game polls the joystick in its menus too, but only for buttons and the hat switch (flags `0xC0`). In flight it asks for the axes (`0x4CF`). That difference is how the proxy tells menus from flight.
- **Hooks being replaced:** the `PeekMessageA`/`GetMessageA` import hooks get replaced after the DLL loads, most likely by Windows compatibility shims. The proxy re-installs them from its joystick code, which runs on the game thread every frame.

## Building from source

You need [Zig](https://ziglang.org/download/) 0.13.0, used only as a C compiler. Nothing gets installed.

```bat
src\build.bat path\to\zig.exe  path\to\output\folder
```

`src/winmm_exports.inc` lists the functions that are passed through to the real DLL. To regenerate it from your own system: `pip install pefile` and then `python tools/gen_exports.py`.

## Compatibility

- Tested with the Windows version of Comanche Gold (`WC3.EXE`) on Windows 11.
- The 32-bit DLL only takes over inside `WC3.EXE`. Other programs in the folder, like `EDITOR.EXE`, load it in pass-through mode.
- Comanche Gold is © NovaLogic. This project includes no game files and isn't affiliated with NovaLogic or THQ Nordic.

## License

MIT
