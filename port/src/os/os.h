// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// OS abstraction layer expected by the game code (mirrors the original OS_* API surface).
// Semantics were determined by reading the original Android implementation.
#pragma once
#include <string>
#include <vector>
#include <cstdint>

enum OSFileDataArea { OS_AREA_RESOURCES = 0, OS_AREA_DOCUMENTS = 1 };
enum OSFileAccessType { OS_FILE_READ = 0, OS_FILE_WRITE = 1, OS_FILE_READWRITE = 2, OS_FILE_READ_ASYNC = 3 };
enum OSFileResult { OS_OK = 0, OS_FAIL = 1, OS_EOF = 2, OS_SEEK_ERROR = 3 };
enum OSEventType { OS_EVENT_PAUSE = 8, OS_EVENT_RESUME = 9 };

// --- application ---
// (OS_ApplicationStartup/Tick/Event belong to the game side, not the platform layer; they come with the game code port.)

// --- files ---
void OS_SetResourceRoot(const char* dir);   // where the user's extracted game data lives
void OS_SetDocumentsRoot(const char* dir);  // saves
int  OS_FileOpen(OSFileDataArea, void** out, const char* path, OSFileAccessType);
int  OS_FileRead(void* f, void* dst, int bytes);
int  OS_FileWrite(void* f, void* src, int bytes);
int  OS_FileSetPosition(void* f, int pos);
int  OS_FileGetPosition(void* f);
int  OS_FileSize(void* f);
int  OS_FileClose(void* f);
int  OS_FileDelete(OSFileDataArea, const char* path);
int  OS_FileFlush(void* f);

// --- time ---
int    OS_TimeMS();
double OS_TimeAccurate();   // seconds since startup
void   OS_ThreadSleep(int microseconds);

// --- threads / sync ---
typedef unsigned (*OSThreadFunc)(void*);
void* OS_ThreadLaunch(OSThreadFunc fn, void* arg, unsigned stack, const char* name, void* unused, int priority);
void  OS_ThreadWait(void* t);
void  OS_ThreadClose(void* t);
void* OS_MutexCreate(const char* name);
void  OS_MutexDelete(void* m);
void  OS_MutexObtain(void* m);
void  OS_MutexRelease(void* m);
void* OS_SemaphoreCreate();
void  OS_SemaphoreDelete(void* s);
void  OS_SemaphorePost(void* s);
void  OS_SemaphoreWait(void* s);
bool  OS_SemaphoreTryWait(void* s);

// --- screen ---
unsigned OS_ScreenGetWidth();
unsigned OS_ScreenGetHeight();
void     OS_ScreenSwapBuffers();
bool     OS_ShowingSplashScreen();

// --- host (not part of the original API) ---
bool Host_Init(const char* title, int w, int h);
bool Host_PumpEvents();   // returns false when the user closes the window
void Host_Shutdown();
void Host_SetTitle(const char* title);
bool Host_IsFullscreen();
void Host_SetFullscreen(bool fullscreen);
void Host_ToggleFullscreen();
bool Host_IsVSync();
void Host_SetVSync(bool vsync);
void Host_SetControllerLayout(int layout);   // 0 = Modern (Xbox/PS), 1 = PSP Classic (Xbox/PS), 2 = Original
int  Host_PadKey(int button);                // the scancode a controller button (SDL_GameControllerButton) stands for, or 0
int  Host_GetControllerLayout();
void Host_SetStickDeadzone(float deadzone);  // 0.05..0.50
float Host_GetStickDeadzone();
void Host_SetTouchEnabled(bool on);
bool Host_IsTouchEnabled();
bool Host_TouchActive();                     // true while a finger touch is currently held down
void Host_TestTouch(int x, int y, bool down); // testing: inject touch state in drawable pixels
void Host_GetMouse(int* x, int* y);   // in drawable pixels
bool Host_MouseDown(int button);      // 0 = left
int  Host_PopWheel();                 // +1 / -1 per wheel notch, 0 when none
int  Host_PopKey();       // SDL scancode of the next pressed key, or 0
int  Host_PopClicks();                // mouse buttons pressed since the last call (bit 0 left, 1 middle, 2 right)
std::string Host_PopText();           // UTF-8 typed since the last call; '\b' = backspace (repeats while held)
void Host_SetRelativeMouse(bool on);  // request mouse look while focused; resumes on focus gain, deltas reset on changes
void Host_PopMouseDelta(float* dx, float* dy);   // relative movement since the last call, drawable pixels
void Host_TestMouse(int x, int y, int clicks, int wheel);   // testing (--shot): fake the mouse for the next frame
void Host_TestMouseHeld(int buttons);   // testing: buttons held (bit 0 left) until changed; -1 the real mouse again
// Game controllers (SDL GameController, the one used last of all connected; plugged in or out at any time). Button presses
// also arrive through Host_PopKey as the keyboard keys they stand for (Y = F, LB / RB = Q / E, Back = Tab, Start =
// Esc (the pause menu), B = Backspace, X = Space, D-pad = arrows, R3 = Z), so menus and the radio work unchanged; the sticks, triggers and held
// buttons are read here. Sticks have a radial dead zone and are rescaled to 0..1 beyond it.
struct HostPad {
    bool connected = false;
    float lx = 0, ly = 0, rx = 0, ry = 0;   // -1..1, y up
    float lt = 0, rt = 0;                   // 0..1
    bool a = false, b = false, x = false, y = false, lb = false, rb = false, rsClick = false;
    bool any = false;                       // OS_GamepadAnyButton: any button at all is down
    bool up = false;                        // the D-pad's up, held
    bool down = false, left = false, right = false, lsClick = false, start = false, back = false;
};
const HostPad& Host_Pad();
void Host_TestPad(const HostPad* pad);   // testing: replace the controller's state (nullptr: the real one again)
// The device in use, the one touched last (cOSWGamepad's active flag, set by the original's UpdateGamepad and cleared by
// UpdateTouch and UpdateKeyboard). Prompts, on-screen controls and the cursor follow it; every device always works.
enum class InputDevice { KeyboardMouse, Gamepad, Touch };
enum class PadBrand { Xbox, PlayStation, Nintendo };
InputDevice Host_ActiveDevice();
PadBrand Host_PadBrand();                // whose names and symbols the controller in use has on its buttons
void Host_TestDevice(InputDevice device, PadBrand brand = PadBrand::Xbox);   // testing: as if it was just used
// Every finger on the screen, in drawable pixels, in the order they came down. One that lifted stays for one pump more.
struct HostTouch { long long id; int x, y; bool pressed, released; };   // pressed: it came down since the last pump
const std::vector<HostTouch>& Host_Touches();
void Host_TestTouches(const std::vector<HostTouch>* touches);   // testing: these fingers (nullptr: the real ones again)
