# Controls: one design for keyboard and mouse, controller and touch

Every device works at all times, with nothing to switch on. The game follows the one that was used last
(`Host_ActiveDevice`), as the original does with `cOSWGamepad`'s active flag, and shows only what belongs to it.

| In use | Shown | Hidden |
| --- | --- | --- |
| Keyboard and mouse | Cursor in menus and minigames, key names in help | Touch controls, controller names |
| Controller | Button names of that controller's brand, focus highlight or the original's stick pointer | Cursor, touch controls |
| Touch | The original's on-screen pad (`cIPhonePad`) | Cursor, key and button names |

## Rules

1. **One place decides.** Ask `Host_ActiveDevice()`, `Host_PadBrand()` and `Host_Touches()`. Never test
   `Host_Pad().connected` to decide what to show, and never remember the device yourself: it can change on any frame.
2. **The original first.** A controller path or a touch path that `libGame.so` has (`ProcessController`, `ProcessGamepad`,
   `HandleControllerInput`, `EmulateMouse`, `ComputeGamepadDelta`, `cIPhonePad`, every read of the active flag) is ported
   1:1 by the protocol in AGENTS.md.
3. **Keyboard and mouse are a PC extra.** The original has only a debugging keyboard. Mark such code `PC extra`. Mouse:
   the cursor is the finger. Keyboard: drive the same state the ported controller path drives, so that both feel the same.
4. **Anything can be finished on each device alone**, from the title to a passed mission, every minigame and menu
   included. No step needs a second device.
5. **Text names the control in use.** Where the original has other text for a controller, use it. Where a text speaks of
   touching the screen and there is none for the device, take the name from `InputPrompt` (`port/game/inputprompt.h`) and
   say what the player really does. Rebound keys show as bound. Text already on screen changes with the device.
6. **Settings stay in the game** (PDA, Settings), not in the porter: a player changes them while playing, and a controller
   can reach them there. The porter only sets the game up.
7. **Same rules for all three.** A device may change how a thing is aimed, never the timing, damage or odds.
8. **Test all three** for what you change, with `Host_TestPad`, `Host_TestMouse`, `Host_TestTouches` and `Host_TestDevice`.

## Controllers

SDL's mappings cover Xbox, PlayStation, Nintendo and most others. All that are connected are open; the one used last
plays. Buttons are by place, not by letter: `InputPrompt` gives the right letter or symbol for the brand.
