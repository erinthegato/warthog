WARTHOG for PC
==============

An A-10 flight sim. The same game as the PS Vita version, drawn at your screen's full size
(1920x1080 and up), with flight stick support made for the Saitek / Logitech X52.

Start it with Warthog.exe. It opens full screen; F11 or Alt+Enter switches to a window.
Your save game and settings are kept in %APPDATA%\erinthegato\Warthog\ (pc.ini holds the PC settings).
F12 saves a screenshot there too.

KEYBOARD (flying)
  Arrows or numpad     fly                    Z / X             rudder
  W / S, Shift / Ctrl  power                  F / V             flaps down / up
  G                    gear                   Space             brakes, or the gun when armed
  B (hold)             speed brakes           P                 parking brake
  C                    canopy                 J                 autopilot
  M                    master arm             Enter             release the picked weapon
  Tab                  next weapon            T                 lock the next target
  N                    night vision           R                 radio
  F1                   camera                 F2                map
  F3                   time faster            K                 wingman
  Y                    walk around            Home / numpad 5   look ahead
  Ctrl+E (twice)       eject                  Esc               pause
  Mouse: click the cockpit switches and the buttons on screen. Hold the right button to look around.

MENUS, WALKING, DRIVING
  Arrows move, Enter / Space choose, Backspace goes back, WASD walks, Shift runs.

X52 FLIGHT STICK
  Stick: fly. Twist: rudder. Throttle lever: power (move it a little to take over from the keys or autopilot).
  Trigger: gun (wheel brakes on the ground)    Fire: release weapon    A: next weapon    B: lock target
  C: master arm    Pinkie (hold): speed brakes    Hat 1: look around    D: radio    E: camera
  T1: gear    T2: parking brake    T3 / T4: flaps up / down    T5: autopilot    T6: night vision
  If a button does the wrong thing: Settings > Flight stick and gamepad > Stick buttons, pick the job, press Enter,
  then press the stick button you want. The same page picks the axes, turns one round, and sets dead zones.
  Any other flight stick works too, with plainer buttons.

GAMEPAD (Xbox, PlayStation, Switch Pro and most others)
  Left stick: fly    Right stick: look around    Triggers: rudder (smooth)    Bumpers: L and R
  A: brakes / gun    B: gear / release weapon    X: canopy / lock target    Y: autopilot / next weapon
  D-pad up / down: power    D-pad left / right: flaps    Back: camera    Start: pause
  Left stick click: camera    Right stick click: look ahead    Both bumpers: arm the weapons
  In menus, walking and driving it works like the Vita's buttons. Plug it in any time.

SETTINGS (Settings in the pause menu, or F10 anywhere)
  PC display: full screen or window, window size, v-sync, 3D sharpness, smooth edges, textures, plane
  detail, and HUD and menu size (smaller shows more of the view).
  Plane detail High draws the PC's finer A-10 (round engines and wheels, engine fans, the gun's seven
  barrels) for planes close by; set it to the Vita's low-poly A-10 if an older laptop stutters.
  Flight stick and gamepad: live axis bars, axis picks, dead zones and softness, and the button list.

FLYING ON THE PC
  The PC works the flight out four times as finely as the Vita. Rudder banks the jet a little as it slips,
  rolling swings the nose the wrong way at first when slow (a touch of rudder fixes it), and a stall with
  rudder held drops a wing into a spin: stick forward and rudder centred to fly out.

NEEDS
  Windows 10 or 11, 64-bit, and graphics with OpenGL 3.3 (anything from the last ten years).
  Laptops: built-in graphics (Intel Iris Xe / UHD, AMD Radeon Graphics) are found by themselves, and the game
  draws at most a 1920x1080 picture with lighter edge smoothing there. A laptop that also has a graphics card
  uses the card. If it still stutters, lower 3D sharpness to 75 % or Smooth edges to Off in Settings > PC display.

CREDITS
  A-10 model: "A-10 Thunderbolt II - Free" by bohmerang (https://skfb.ly/oLXBn),
  CC BY-NC-SA 4.0 (https://creativecommons.org/licenses/by-nc-sa/4.0/), remade low-poly for the game.
  The model stays under that license. Warthog is free and not for sale.
  Font: DejaVu Sans Bold (see DejaVu-LICENSE.txt). SDL2: zlib license (https://libsdl.org).
  Text drawing: stb_truetype by Sean Barrett (public domain).
