// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "os.h"
#include <SDL.h>
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

static SDL_Window* g_win;
static SDL_GLContext g_gl;
static bool g_relativeRequested = false, g_inputFocused = false, g_fullscreen = false, g_headless = false;
static bool g_vsync = true, g_touchEnabled = true, g_touchDown = false;
static int g_touchX = 0, g_touchY = 0;
static int g_testTouchX = -1, g_testTouchY = -1, g_testTouchDown = -1;
static int g_controllerLayout = 0;
static float g_stickDeadzone = 0.24f;
static int g_w = 1280, g_h = 720;
static std::string g_resRoot = "data", g_docRoot = "saves";
static auto g_t0 = std::chrono::steady_clock::now();

// ---------------------------------------------------------------- files
// The APK stores asset names in mixed case and the game is inconsistent about it,
// so resolve paths case-insensitively.
static std::string resolve(const std::string& root, const char* rel) {
    fs::path p = root;
    std::string r = rel;
    for (auto& c : r) if (c == '\\') c = '/';
    size_t start = 0;
    while (start < r.size()) {
        size_t end = r.find('/', start);
        std::string part = r.substr(start, end == std::string::npos ? end : end - start);
        start = end == std::string::npos ? r.size() : end + 1;
        if (part.empty() || part == ".") continue;
        fs::path direct = p / part;
        std::error_code ec;
        if (fs::exists(direct, ec)) { p = direct; continue; }
        bool found = false;
        if (fs::is_directory(p, ec)) {
            for (auto& e : fs::directory_iterator(p, ec)) {
                std::string n = e.path().filename().string();
                if (SDL_strcasecmp(n.c_str(), part.c_str()) == 0) { p = e.path(); found = true; break; }
            }
        }
        if (!found) p = direct;
    }
    return p.string();
}

struct OSFile { FILE* fp = nullptr; };

void OS_SetResourceRoot(const char* d) { g_resRoot = d; }
void OS_SetDocumentsRoot(const char* d) { g_docRoot = d; }   // created on the first write

int OS_FileOpen(OSFileDataArea area, void** out, const char* path, OSFileAccessType acc) {
    bool docs = area == OS_AREA_DOCUMENTS || acc == OS_FILE_WRITE || acc == OS_FILE_READWRITE;
    std::string full = resolve(docs ? g_docRoot : g_resRoot, path);
    if (acc == OS_FILE_WRITE || acc == OS_FILE_READWRITE) {
        std::error_code ec;
        fs::create_directories(fs::path(full).parent_path(), ec);
    }
    FILE* fp = nullptr;
    switch (acc) {
        case OS_FILE_WRITE: fp = fopen(full.c_str(), "wb"); break;
        case OS_FILE_READWRITE:
            fp = fopen(full.c_str(), "rb+");
            if (!fp) fp = fopen(full.c_str(), "wb+");
            break;
        default: fp = fopen(full.c_str(), "rb"); break;
    }
    if (!fp) { *out = nullptr; return OS_FAIL; }
    *out = new OSFile{fp};
    return OS_OK;
}
int OS_FileRead(void* f, void* dst, int n) {
    if (n == 0) return OS_OK;
    size_t got = fread(dst, 1, (size_t)n, ((OSFile*)f)->fp);
    return got == (size_t)n ? OS_OK : OS_EOF;
}
int OS_FileWrite(void* f, void* src, int n) {
    return fwrite(src, 1, (size_t)n, ((OSFile*)f)->fp) == (size_t)n ? OS_OK : OS_FAIL;
}
int OS_FileSetPosition(void* f, int pos) { return fseek(((OSFile*)f)->fp, pos, SEEK_SET) == 0 ? OS_OK : OS_SEEK_ERROR; }
int OS_FileGetPosition(void* f) { return (int)ftell(((OSFile*)f)->fp); }
int OS_FileSize(void* f) {
    FILE* fp = ((OSFile*)f)->fp;
    long cur = ftell(fp);
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, cur, SEEK_SET);
    return (int)sz;
}
int OS_FileClose(void* f) { if (f) { fclose(((OSFile*)f)->fp); delete (OSFile*)f; } return OS_OK; }
int OS_FileFlush(void* f) { return fflush(((OSFile*)f)->fp) == 0 ? OS_OK : OS_FAIL; }
int OS_FileDelete(OSFileDataArea, const char* path) { return remove(resolve(g_docRoot, path).c_str()) == 0 ? OS_OK : OS_FAIL; }

// ---------------------------------------------------------------- time
double OS_TimeAccurate() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count();
}
int OS_TimeMS() { return (int)(OS_TimeAccurate() * 1000.0); }
void OS_ThreadSleep(int us) { if (us > 0) SDL_Delay((Uint32)((us + 999) / 1000)); }   // round up: never a 0 ms busy loop

// ---------------------------------------------------------------- threads
struct OSThread { SDL_Thread* t; OSThreadFunc fn; void* arg; };
static int thunk(void* p) { auto* t = (OSThread*)p; return (int)t->fn(t->arg); }

void* OS_ThreadLaunch(OSThreadFunc fn, void* arg, unsigned, const char* name, void*, int) {
    auto* t = new OSThread{nullptr, fn, arg};
    t->t = SDL_CreateThread(thunk, name ? name : "OSThread", t);
    return t;
}
void OS_ThreadWait(void* t) {
    auto* th = (OSThread*)t;
    if (!th || !th->t) return;
    int r;
    SDL_WaitThread(th->t, &r);
    th->t = nullptr;
}
void OS_ThreadClose(void* t) { delete (OSThread*)t; }
void* OS_MutexCreate(const char*) { return SDL_CreateMutex(); }
void OS_MutexDelete(void* m) { SDL_DestroyMutex((SDL_mutex*)m); }
void OS_MutexObtain(void* m) { SDL_LockMutex((SDL_mutex*)m); }
void OS_MutexRelease(void* m) { SDL_UnlockMutex((SDL_mutex*)m); }
void* OS_SemaphoreCreate() { return SDL_CreateSemaphore(0); }
void OS_SemaphoreDelete(void* s) { SDL_DestroySemaphore((SDL_sem*)s); }
void OS_SemaphorePost(void* s) { SDL_SemPost((SDL_sem*)s); }
void OS_SemaphoreWait(void* s) { SDL_SemWait((SDL_sem*)s); }
bool OS_SemaphoreTryWait(void* s) { return SDL_SemTryWait((SDL_sem*)s) == 0; }

// ---------------------------------------------------------------- screen
unsigned OS_ScreenGetWidth() { return (unsigned)g_w; }
unsigned OS_ScreenGetHeight() { return (unsigned)g_h; }
void OS_ScreenSwapBuffers() { SDL_GL_SwapWindow(g_win); }
bool OS_ShowingSplashScreen() { return false; }

// ---------------------------------------------------------------- host
bool Host_Init(const char* title, int w, int h) {
    // CTW_HEADLESS=1 (automated runs): no window on screen and no sound, the frames still drawn and read back
    const char* headlessEnv = SDL_getenv("CTW_HEADLESS");
    const bool headless = headlessEnv && *headlessEnv && strcmp(headlessEnv, "0") != 0;
    g_headless = headless;
    g_fullscreen = false;
    if (headless) SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");   // a button by its place, on a Nintendo pad too
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    g_win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                             SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
                             (headless ? SDL_WINDOW_HIDDEN : 0));
    if (!g_win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return false; }
    g_inputFocused = (SDL_GetWindowFlags(g_win) & SDL_WINDOW_INPUT_FOCUS) != 0;
    g_gl = SDL_GL_CreateContext(g_win);
    if (!g_gl || !gladLoadGL((GLADloadfunc)SDL_GL_GetProcAddress)) { fprintf(stderr, "GL init failed\n"); return false; }
    // SDL can return a legacy context when Windows has no modern OpenGL driver.
    if (!GLAD_GL_VERSION_3_3) {
        fprintf(stderr, "OpenGL 3.3 compatibility is required; got %s | %s\n",
                glGetString(GL_VERSION), glGetString(GL_RENDERER));
        return false;
    }
    SDL_GL_SetSwapInterval(g_vsync ? 1 : 0);
    SDL_GL_GetDrawableSize(g_win, &g_w, &g_h);
    printf("GL: %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    return true;
}
#include <deque>
static std::deque<int> g_keys;
static SDL_GameController* g_pad = nullptr;          // the one used last
static std::vector<SDL_GameController*> g_pads;      // every one connected
static InputDevice g_device = InputDevice::KeyboardMouse;
static PadBrand g_testBrand = PadBrand::Xbox;
static bool g_brandTesting = false;
static int g_mouseTravel = 0;                        // since another device was last used
static std::vector<HostTouch> g_touches;
static const std::vector<HostTouch>* g_touchesTest = nullptr;
static HostPad g_padState, g_padTest;
static bool g_padTesting = false;
const HostPad& Host_Pad() { return g_padTesting ? g_padTest : g_padState; }
void Host_TestPad(const HostPad* pad) { g_padTesting = pad != nullptr; if (pad) g_padTest = *pad; }
static SDL_JoystickID padId(SDL_GameController* pad) { return SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)); }
static SDL_GameController* padOf(SDL_JoystickID id) {
    for (SDL_GameController* pad : g_pads) if (padId(pad) == id) return pad;
    return nullptr;
}
static void padOpen() {   // every one there is; the first until another is used
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (!SDL_IsGameController(i) || padOf(SDL_JoystickGetDeviceInstanceID(i))) continue;
        if (SDL_GameController* pad = SDL_GameControllerOpen(i)) g_pads.push_back(pad);
    }
    if (!g_pad && !g_pads.empty()) g_pad = g_pads.front();
}
static void use(InputDevice device) {
    if (g_device != device) g_mouseTravel = 0;
    g_device = device;
    if (g_win) SDL_ShowCursor(device == InputDevice::KeyboardMouse ? SDL_ENABLE : SDL_DISABLE);
}
static void padClose(SDL_JoystickID id) {
    SDL_GameController* const gone = padOf(id);
    if (!gone) return;
    g_pads.erase(std::find(g_pads.begin(), g_pads.end(), gone));
    SDL_GameControllerClose(gone);
    if (g_pad != gone) return;
    g_pad = g_pads.empty() ? nullptr : g_pads.front();
    if (g_device == InputDevice::Gamepad) use(InputDevice::KeyboardMouse);   // (until something is used again)
}
InputDevice Host_ActiveDevice() { return g_device; }
void Host_TestDevice(InputDevice device, PadBrand brand) { use(device); g_testBrand = brand; g_brandTesting = true; }
PadBrand Host_PadBrand() {
    if (g_brandTesting || !g_pad) return g_testBrand;
    switch (SDL_GameControllerGetType(g_pad)) {
    case SDL_CONTROLLER_TYPE_PS3: case SDL_CONTROLLER_TYPE_PS4: case SDL_CONTROLLER_TYPE_PS5: return PadBrand::PlayStation;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return PadBrand::Nintendo;
    default: return PadBrand::Xbox;
    }
}
const std::vector<HostTouch>& Host_Touches() { return g_touchesTest ? *g_touchesTest : g_touches; }
void Host_TestTouches(const std::vector<HostTouch>* touches) { g_touchesTest = touches; }
static void touchEvent(const SDL_TouchFingerEvent& e, unsigned type) {
    const int x = (int)std::lround(std::clamp(e.x, 0.f, 1.f) * (float)g_w), y = (int)std::lround(std::clamp(e.y, 0.f, 1.f) * (float)g_h);
    if (type == SDL_FINGERDOWN) { g_touches.push_back({(long long)e.fingerId, x, y, true, false}); return; }
    for (HostTouch& t : g_touches) {
        if (t.id != (long long)e.fingerId || t.released) continue;
        t.x = x; t.y = y;
        t.released = type == SDL_FINGERUP;
    }
}
static float padStick(Sint16 v) { return v < 0 ? v / 32768.f : v / 32767.f; }
static void padRead() {
    HostPad p;
    if (g_pad && SDL_GameControllerGetAttached(g_pad)) {
        p.connected = true;
        auto stick = [](float& x, float& y, SDL_GameControllerAxis ax, SDL_GameControllerAxis ay) {
            x = padStick(SDL_GameControllerGetAxis(g_pad, ax));
            y = -padStick(SDL_GameControllerGetAxis(g_pad, ay));
            // the original takes the axes as they are and has its own 0.15
            if (g_controllerLayout == 2 && ax == SDL_CONTROLLER_AXIS_LEFTX) {
                if (std::fabs(x) <= 0.15f && std::fabs(y) <= 0.15f) x = y = 0;
                return;
            }
            const float m = std::sqrt(x * x + y * y), dead = std::clamp(g_stickDeadzone, 0.05f, 0.50f);
            if (m <= dead) { x = y = 0; return; }
            const float k = std::min(1.f, (m - dead) / (1.f - dead)) / m;
            x *= k; y *= k;
        };
        stick(p.lx, p.ly, SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY);
        stick(p.rx, p.ry, SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY);
        auto trigger = [](SDL_GameControllerAxis a) {
            const float t = SDL_GameControllerGetAxis(g_pad, a) / 32767.f;
            if (g_controllerLayout == 2) return t < 0.1f ? 0.f : t;
            return t < 0.1f ? 0.f : std::min(1.f, (t - 0.1f) / 0.9f);
        };
        p.lt = trigger(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
        p.rt = trigger(SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        auto held = [](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(g_pad, b) != 0; };
        p.a = held(SDL_CONTROLLER_BUTTON_A); p.b = held(SDL_CONTROLLER_BUTTON_B);
        p.x = held(SDL_CONTROLLER_BUTTON_X); p.y = held(SDL_CONTROLLER_BUTTON_Y);
        p.lb = held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER); p.rb = held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
        p.rsClick = held(SDL_CONTROLLER_BUTTON_RIGHTSTICK); p.up = held(SDL_CONTROLLER_BUTTON_DPAD_UP);
        p.down = held(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        p.left = held(SDL_CONTROLLER_BUTTON_DPAD_LEFT); p.right = held(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        p.lsClick = held(SDL_CONTROLLER_BUTTON_LEFTSTICK);
        p.start = held(SDL_CONTROLLER_BUTTON_START); p.back = held(SDL_CONTROLLER_BUTTON_BACK);
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b) p.any = p.any || held((SDL_GameControllerButton)b);
    }
    g_padState = p;
}
static int padKey(int button) {   // the keyboard key a controller button stands for
    // (the original's layout: A confirms as in PSP Classic, and the right stick has no button)
    if (g_controllerLayout == 2 && button == SDL_CONTROLLER_BUTTON_A) return SDL_SCANCODE_KP_ENTER;
    if (g_controllerLayout == 2 && button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) return 0;
    if (g_controllerLayout == 1) {   // PSP Classic (Cross/A = sprint/gas/menu confirm, Circle/B = back/fire, Square/X = throw/brake)
        switch (button) {
        case SDL_CONTROLLER_BUTTON_A: return SDL_SCANCODE_KP_ENTER;   // menu/PDA confirm without triggering enter-car
        case SDL_CONTROLLER_BUTTON_Y: return SDL_SCANCODE_F;
        case SDL_CONTROLLER_BUTTON_B: return SDL_SCANCODE_BACKSPACE;
        case SDL_CONTROLLER_BUTTON_X: return 0;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return SDL_SCANCODE_Q;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return SDL_SCANCODE_E;
        case SDL_CONTROLLER_BUTTON_BACK: return SDL_SCANCODE_M;
        case SDL_CONTROLLER_BUTTON_START: return SDL_SCANCODE_ESCAPE;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return SDL_SCANCODE_LEFT;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return SDL_SCANCODE_RIGHT;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return SDL_SCANCODE_UP;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return SDL_SCANCODE_DOWN;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return SDL_SCANCODE_Z;
        default: return 0;
        }
    }
    switch (button) {
    case SDL_CONTROLLER_BUTTON_Y: return SDL_SCANCODE_F;
    case SDL_CONTROLLER_BUTTON_B: return SDL_SCANCODE_BACKSPACE;
    case SDL_CONTROLLER_BUTTON_X: return SDL_SCANCODE_SPACE;   // (the mod menu: switch a mod on or off)
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return SDL_SCANCODE_Q;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return SDL_SCANCODE_E;
    case SDL_CONTROLLER_BUTTON_BACK: return SDL_SCANCODE_TAB;
    case SDL_CONTROLLER_BUTTON_START: return SDL_SCANCODE_ESCAPE;   // the pause menu (it opens the mod menu too)
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return SDL_SCANCODE_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return SDL_SCANCODE_RIGHT;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return SDL_SCANCODE_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return SDL_SCANCODE_DOWN;
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return SDL_SCANCODE_Z;
    default: return 0;
    }
}
static std::deque<int> g_wheel;
static int g_clicks = 0;
static std::string g_text;
static float g_dx = 0, g_dy = 0;
static int g_testX = -1, g_testY = -1;
void Host_TestMouse(int x, int y, int clicks, int wheel) {
    g_testX = x; g_testY = y;
    g_clicks |= clicks;
    for (; wheel > 0; --wheel) g_wheel.push_back(1);
    for (; wheel < 0; ++wheel) g_wheel.push_back(-1);
}
int Host_PopClicks() { int c = g_clicks; g_clicks = 0; return c; }
std::string Host_PopText() { std::string t; t.swap(g_text); return t; }
void Host_SetRelativeMouse(bool on) {
    g_relativeRequested = on;
    const bool capture = on && g_inputFocused;
    if ((SDL_GetRelativeMouseMode() == SDL_TRUE) == capture) return;
    SDL_SetRelativeMouseMode(capture ? SDL_TRUE : SDL_FALSE);
    g_dx = g_dy = 0;
}
void Host_PopMouseDelta(float* dx, float* dy) { *dx = g_dx; *dy = g_dy; g_dx = g_dy = 0; }
int Host_PopWheel() { if (g_wheel.empty()) return 0; int w = g_wheel.front(); g_wheel.pop_front(); return w; }
static int g_testHeld = -1;
void Host_TestMouseHeld(int buttons) { g_testHeld = buttons; }
bool Host_MouseDown(int b) {
    if (b == 0 && g_touchEnabled && (g_testTouchDown == 1 || (g_testTouchDown < 0 && g_touchDown))) return true;
    if (g_testHeld >= 0) return (g_testHeld >> b & 1) != 0;
    return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON(b + 1)) != 0;
}
int Host_PopKey() {
    if (g_keys.empty()) return 0;
    int k = g_keys.front();
    g_keys.pop_front();
    return k;
}
void Host_SetTitle(const char* t) { SDL_SetWindowTitle(g_win, t); }
bool Host_IsFullscreen() {
    if (!g_win || g_headless) return g_fullscreen;
    return (SDL_GetWindowFlags(g_win) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;
}
void Host_SetFullscreen(bool fullscreen) {
    if (!g_win || g_headless) { g_fullscreen = fullscreen; return; }
    SDL_SetWindowFullscreen(g_win, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    g_fullscreen = Host_IsFullscreen();
    SDL_GL_GetDrawableSize(g_win, &g_w, &g_h);
    Host_SetRelativeMouse(g_relativeRequested);
    g_dx = g_dy = 0;
}
void Host_ToggleFullscreen() { Host_SetFullscreen(!Host_IsFullscreen()); }
bool Host_IsVSync() { return g_vsync; }
void Host_SetVSync(bool vsync) {
    g_vsync = vsync;
    if (g_gl) SDL_GL_SetSwapInterval(vsync ? 1 : 0);
}
void Host_SetControllerLayout(int layout) { g_controllerLayout = layout == 1 || layout == 2 ? layout : 0; }
int Host_PadKey(int button) { return padKey(button); }
int Host_GetControllerLayout() { return g_controllerLayout; }
void Host_SetStickDeadzone(float deadzone) { g_stickDeadzone = std::clamp(deadzone, 0.05f, 0.50f); }
float Host_GetStickDeadzone() { return g_stickDeadzone; }
void Host_SetTouchEnabled(bool on) {
    g_touchEnabled = on;
    if (!on) { g_touchDown = false; g_testTouchDown = -1; g_touches.clear(); }
}
bool Host_IsTouchEnabled() { return g_touchEnabled; }
bool Host_TouchActive() {
    if (!g_touchEnabled) return false;
    return g_testTouchDown == 1 || (g_testTouchDown < 0 && g_touchDown);
}
void Host_TestTouch(int x, int y, bool down) {
    if (x < 0 || y < 0) { g_testTouchX = g_testTouchY = -1; g_testTouchDown = -1; return; }
    g_testTouchX = x; g_testTouchY = y;
    if (down && g_testTouchDown != 1) g_clicks |= 1;
    g_testTouchDown = down ? 1 : 0;
}
void Host_GetMouse(int* x, int* y) {
    if (g_touchEnabled && g_testTouchX >= 0) { *x = g_testTouchX; *y = g_testTouchY; return; }
    if (g_testX >= 0) { *x = g_testX; *y = g_testY; return; }
    if (g_touchEnabled && g_touchDown) { *x = g_touchX; *y = g_touchY; return; }
    int wx, wy, ww, wh, dw, dh;
    SDL_GetMouseState(&wx, &wy);
    SDL_GetWindowSize(g_win, &ww, &wh);
    SDL_GL_GetDrawableSize(g_win, &dw, &dh);
    *x = ww ? wx * dw / ww : wx;
    *y = wh ? wy * dh / wh : wy;
}
bool Host_PumpEvents() {
    g_touches.erase(std::remove_if(g_touches.begin(), g_touches.end(), [](const HostTouch& t) { return t.released; }), g_touches.end());
    for (HostTouch& t : g_touches) t.pressed = false;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) return false;
        // which device this is: SDL also sends a finger's events as a mouse's, which do not count; a mouse has to be moved,
        // not nudged; a stick or trigger has to be pushed half way, past any drift
        if (e.type == SDL_KEYDOWN) use(InputDevice::KeyboardMouse);
        if ((e.type == SDL_MOUSEBUTTONDOWN && e.button.which != SDL_TOUCH_MOUSEID) ||
            (e.type == SDL_MOUSEWHEEL && e.wheel.which != SDL_TOUCH_MOUSEID)) use(InputDevice::KeyboardMouse);
        if (e.type == SDL_MOUSEMOTION && e.motion.which != SDL_TOUCH_MOUSEID && g_device != InputDevice::KeyboardMouse &&
            (g_mouseTravel += std::abs(e.motion.xrel) + std::abs(e.motion.yrel)) > 24) use(InputDevice::KeyboardMouse);
        if (g_touchEnabled && e.type == SDL_FINGERDOWN) use(InputDevice::Touch);
        if (e.type == SDL_CONTROLLERBUTTONDOWN || (e.type == SDL_CONTROLLERAXISMOTION && std::abs((int)e.caxis.value) > 0x4000)) {
            if (SDL_GameController* const pad = padOf(e.type == SDL_CONTROLLERBUTTONDOWN ? e.cbutton.which : e.caxis.which)) {
                g_pad = pad;
                use(InputDevice::Gamepad);
            }
        }
        if (e.type == SDL_MOUSEWHEEL) {
            const int direction = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
            for (int i = 0; i < std::abs(e.wheel.y); ++i) g_wheel.push_back((e.wheel.y > 0 ? 1 : -1) * direction);
        }
        if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            if (e.key.keysym.scancode == SDL_SCANCODE_F11 ||
                ((e.key.keysym.scancode == SDL_SCANCODE_RETURN || e.key.keysym.scancode == SDL_SCANCODE_KP_ENTER) &&
                 (e.key.keysym.mod & KMOD_ALT) != 0)) {
                Host_ToggleFullscreen();
                continue;
            }
            g_keys.push_back((int)e.key.keysym.scancode);
        }
        if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_BACKSPACE) g_text += '\b';
        if (e.type == SDL_TEXTINPUT) g_text += e.text.text;
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button >= 1 && e.button.button <= 3) g_clicks |= 1 << (e.button.button - 1);
        if (g_touchEnabled && (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION || e.type == SDL_FINGERUP)) {
            touchEvent(e.tfinger, e.type);
            const float fx = std::clamp(e.tfinger.x, 0.f, 1.f);
            const float fy = std::clamp(e.tfinger.y, 0.f, 1.f);
            g_touchX = (int)std::lround(fx * (float)g_w);
            g_touchY = (int)std::lround(fy * (float)g_h);
            if (e.type == SDL_FINGERDOWN) { g_touchDown = true; g_clicks |= 1; }
            else if (e.type == SDL_FINGERUP) { g_touchDown = false; }
        }
        if (e.type == SDL_MOUSEMOTION && SDL_GetRelativeMouseMode()) {
            int ww, wh, dw, dh;
            SDL_GetWindowSize(g_win, &ww, &wh);
            SDL_GL_GetDrawableSize(g_win, &dw, &dh);
            g_dx += ww ? (float)e.motion.xrel * dw / ww : (float)e.motion.xrel;
            g_dy += wh ? (float)e.motion.yrel * dh / wh : (float)e.motion.yrel;
        }
        if (e.type == SDL_WINDOWEVENT &&
            (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED ||
             e.window.event == SDL_WINDOWEVENT_MAXIMIZED || e.window.event == SDL_WINDOWEVENT_RESTORED))
            SDL_GL_GetDrawableSize(g_win, &g_w, &g_h);
        if (e.type == SDL_WINDOWEVENT && e.window.windowID == SDL_GetWindowID(g_win) &&
            (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST || e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)) {
            g_inputFocused = e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED;
            Host_SetRelativeMouse(g_relativeRequested);
            g_dx = g_dy = 0;   // never turn the camera with movement from outside the focused game
        }
        if (e.type == SDL_CONTROLLERDEVICEADDED) padOpen();
        if (e.type == SDL_CONTROLLERDEVICEREMOVED) padClose(e.cdevice.which);
        if (e.type == SDL_CONTROLLERBUTTONDOWN && g_pad && e.cbutton.which == padId(g_pad))
            if (const int k = padKey(e.cbutton.button)) g_keys.push_back(k);
    }
    padRead();
    return true;
}
void Host_Shutdown() {
    Host_SetRelativeMouse(false);
    g_inputFocused = false;
    g_fullscreen = false;
    g_headless = false;
    g_touchDown = false;
    g_testTouchX = g_testTouchY = -1;
    g_testTouchDown = -1;
    for (SDL_GameController* pad : g_pads) SDL_GameControllerClose(pad);
    g_pads.clear();
    g_pad = nullptr;
    g_device = InputDevice::KeyboardMouse;
    g_brandTesting = false;
    g_touches.clear();
    g_touchesTest = nullptr;
    g_padState = HostPad{};
    if (g_gl) SDL_GL_DeleteContext(g_gl);
    if (g_win) SDL_DestroyWindow(g_win);
    g_gl = nullptr; g_win = nullptr;
    SDL_Quit();
}
