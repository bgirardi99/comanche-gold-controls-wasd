# Comanche Gold, modernised: mouse + WASD controls and better weapons

Fly **NovaLogic's Comanche Gold** (1998) with **mouse and keyboard**, Battlefield 2 helicopter style, on **Windows 10 / 11**. No joystick, **no vJoy, FreePIE or AutoHotkey**, and nothing to install or run in the background. You drop one DLL into the game folder.

Comanche Gold only supports a joystick (or a keyboard for everything). This mod adds a virtual joystick that the game reads like a real one, driven by your mouse and W/A/S/D.

## What this mod is for

Comanche Gold is still a great helicopter game, but its controls and some of its weapons show their age. The aim is to make it play like a modern game without turning it into a different one:

- **Modern controls.** Fly with mouse and keyboard, with no joystick and no extra software. In single player, the gun and rockets fire the moment you click.
- **Rockets worth using, and fun.** In the original they fire one per click, have no splash damage, can pass straight through a target and all fly exactly the same path. Here you hold the button for a stream of rockets that scatter over an area and damage what they land near, with a crosshair showing where they'll hit.
- **Grounded in reality.** Unguided rockets are area weapons, so they get stronger through volume and splash, not pinpoint accuracy. The spread setting is in the same unit as published Hydra 70 figures, and guided Hellfires still hit four times as hard as a rocket. Where realism and fun pull apart, the default is a compromise and the setting's description says so.
- **Fixes before tweaks.** Several changes simply correct bugs in the original, such as rockets and gun rounds flying over a locked target.
- **Your choice.** Almost everything can be adjusted or turned off in one text file, enemy weapons are left alone, and the game's own files are never changed.

See [Weapon fixes and rocket changes](#weapon-fixes-and-rocket-changes) for the details.

## Controls

| Input | Action |
|---|---|
| Mouse left / right | Roll (cyclic) |
| Mouse forward / back | Pitch (cyclic). Forward = nose **up** by default; set `InvertPitch=0` to flip it |
| Hold **W** / **S** | Climb / descend (collective). Let go and V-STAB holds your altitude |
| **A** / **D** | Yaw left / right (fantail / tail rotor) |
| Hold **Shift** + mouse | Aiming mode: left / right yaws (pedals) instead of rolling, forward / back still pitches |
| Left click | Fire the selected weapon |
| Right click | Cycle targets |
| Mouse wheel | Next / previous weapon |
| Middle click | Re-centre the stick |
| **R** | Cycle HUD (HMD) detail, which is the game's original D key |
| **Page Up** / **Page Down** | Next / previous waypoint |
| **P** | Pause / resume (the game's Pause key) |

While you're flying, the game's own W/A/S/D keys are turned off so they don't also trigger waypoint, yaw or HUD functions. In the menus the mouse, wheel, clicks and keyboard all behave normally.

## Install

> The instant trigger, automatic rocket fire, splash, spread and impact crosshair are newer than release v1.1.0. Until the next release, [build from source](#building-from-source) to get them.

1. Download `comanche-gold-controls-wasd-vX.Y.Z.zip` from [Releases](../../releases).
2. Extract `winmm.dll` and `comanchefix.ini` into the Comanche Gold folder, next to `WC3.EXE`.
3. Start the game, press **ESC** and set:
   - **Control** menu: **Windows Primary Joystick**, **Enable Throttle ON**, **Enable Twisting Stick or Pedals ON**
   - **Options** menu: **V-STAB ON** (or use the Easy Flight Model)
4. Fly.

If W makes you go down instead of up, turn on **Reverse Throttle** in the Control menu, or set `InvertThrottleAxis=1`.

**Uninstall:** delete `winmm.dll`. Nothing else is changed: no registry edits, no drivers, no changes to game files.

## Settings (`comanchefix.ini`)

Each setting is explained in the file itself. If you're upgrading from v1.0, an existing `bf2controls.ini` is still read when `comanchefix.ini` is missing. The main `[Controls]` settings:

| Setting | Default | What it does |
|---|---|---|
| `MouseSensitivity` | 15 | Stick movement per mouse count |
| `StickSpringHalfLifeMs` | 0 | 0 = the stick stays where you leave it. A value like 120 makes it spring back to centre |
| `InvertPitch` | 1 | 1 = mouse forward raises the nose |
| `ClimbCollective` / `DescendCollective` | 90 / 10 | Collective % while W / S is held |
| `YawStrength` | 50 | How hard A / D push the pedals (1–100); also caps the Shift + mouse rudder |
| `MouseRudderKey` | Shift | Hold it to yaw with mouse left / right. Shift, Ctrl, Alt, Caps, Space, a letter, or Off. The game doesn't see this key while flying, so Shift no longer flips Limit Cyclic Range (which made the nose jump) |
| `MouseRudderSensitivity` | 30 | Pedal movement per mouse count |
| `MouseRudderCentreOnRelease` | 1 | 1 = pedals ease back to centre when you let go of the key |
| `MouseWheelWeapons` | 1 | 1 = wheel down for next weapon, -1 = reversed, 0 = off |
| `RightClickCycleTargets` | 1 | Right click = cycle targets (the game's Enter key) |
| `HudDetailOnR` | 1 | R = cycle HUD detail while flying. Multiplayer chat on R is unavailable while flying when this is on |
| `WaypointsOnPageKeys` | 1 | Page Up / Page Down = next / previous waypoint while flying. Their normal job, moving the pilot's view, is unavailable while flying when this is on |
| `PauseOnP` | 1 | P = pause / resume while flying. P's normal job, TRGT Priority, is unavailable while flying when this is on |
| `LockCursorWhileFlying` / `HideCursorWhileFlying` | 1 / 1 | Pin and hide the cursor during missions |
| `Enabled` | 1 | 0 turns the mod off |
| `Log` | 1 | Writes `comanchefix.log` (useful for bug reports) |

## Weapon fixes and rocket changes

When you have a target locked, the game aims the chin gun and the rocket launch angle at it for you. Both tend to fly high. The mod fixes two causes of that, and changes how the rockets work. It's all done in memory when the game starts; `WC3.EXE` on disk is never changed. Settings are in the `[Weapons]` section:

| Setting | Default | What it does |
|---|---|---|
| `RocketAimFromPylons` | 1 | The game works out the rocket angle from the bottom of the landing gear, but fires from the weapon pylons. Rockets fly straight, so they passed over the target by that height difference. 1 = aim from the pylons |
| `RocketAimTrim` | 0 | Fine-tune in % of the helicopter's height. Positive = rockets hit lower |
| `GunRecoilAfterShot` | 1 | The game kicks the nose up for recoil and *then* fires the round, so bullets left high, more so over a burst. 1 = fire first, then the same recoil |
| `GunDropCompensation` | 100 | How much the gun aims up for bullet drop, in % (100 = game) |
| `AimHeightPercent` | 50 | Where on the target both weapons aim: 0 = base, 50 = middle (game), 100 = top |
| `GunInstantFire` | 1 | The game passes the fire button on to the gun with a delay of up to about 0.3 s. 1 = fire at once, at the same rate of fire (single player only) |
| `RocketsPerPack` | 4 | Rockets per pack. 4 = original. 7 matches the real M260 7-tube pod and turns a 32-rocket mission into 56 |
| `RocketsPerSecond` | 15 | Automatic fire while you hold the fire button, like the gun (which fires 7.8 per second). 15 (maximum) and 8 are perfectly even. At 15 a click fires 1 or 2. In single player it also removes the game's ~0.2 s delay between click and rocket. 0 = off, one rocket per click as in the original game |
| `RocketSpread` | 19 | Spread of your rockets, as CEP in mils: half land within about this many metres of the aim point per km of range. They leave the pod straight and drift off on the way. 29 is the figure for the real unguided Hydra 70, and 19 is a compromise so they stay useful at long range ([NSWC Indian Head, 2003](https://ndia.dtic.mil/wp-content/uploads/2003/gun/hawl.pdf)). The impact crosshair marks the centre. Enemy rockets are unchanged. 0 = off, as in the original game |
| `RocketDamagePercent` | 167 | Damage of your rockets (game = 100, i.e. 15 per hit, so 167 = 25; Hellfire is 100). Enemy rockets are unchanged |
| `RocketSplashRadius` | 24 | Splash damage of your rockets, in metres from the target's hull: full damage up close, zero at the edge. Hurts friendly units and buildings too, never a player's helicopter. 0 = off; the original game has no splash |
| `RocketHitCheckEveryTick` | 1 | The game tests rockets for a hit only every 4th tick, so fast ones can skip through a target. 1 = test your rockets every tick |
| `RocketImpactCrosshair` | 1 | Crosshair on the HUD where a rocket fired now would hit, counting the helicopter's own movement, terrain and objects in the way. You still have to lead moving targets. 0 = off |
| `Enabled` | 1 | 0 turns all the weapon changes off |

The log lists each fix as applied, or skipped if your `WC3.EXE` has different code at that spot.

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

- **Weapon changes:** the proxy patches the game's auto-aim, fire, rocket flight, loadout and HUD code in memory, each spot only after checking the original bytes. The addresses and the reasoning are in `src/aimfix.c`.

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

- **Multiplayer is untested.** Everyone would need the mod with the same weapon settings, or the games can get out of sync.
- Mission replays match until you close the game. Replays loaded later may show gun and rocket fire differently.
- Tested with the Windows version of Comanche Gold (`WC3.EXE`) on Windows 11.
- The 32-bit DLL only takes over inside `WC3.EXE`. Other programs in the folder, like `EDITOR.EXE`, load it in pass-through mode.
- Comanche Gold is © NovaLogic. This project includes no game files and isn't affiliated with NovaLogic or THQ Nordic.

## License

MIT
